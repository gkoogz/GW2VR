#include "Observer.h"
#include "good_render.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace vr {
namespace {
constexpr double tolerance = 0.001;
struct V {
    double x, y, z;
    V operator+(V b) const { return {x + b.x, y + b.y, z + b.z}; }
    V operator-(V b) const { return {x - b.x, y - b.y, z - b.z}; }
    V operator*(double s) const { return {x * s, y * s, z * s}; }
};
V load(const float* p) { return {p[0], p[1], p[2]}; }
double dot(V a, V b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
V cross(V a, V b) {
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}
bool finite(V a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }
bool fits(double v) { return std::abs(v) <= (std::numeric_limits<float>::max)(); }
bool unit(V a) { return std::abs(dot(a, a) - 1) <= tolerance; }
V normalized(V a) { return a * (1 / std::sqrt(dot(a, a))); }

bool axes(const good_render::Camera& c, V (&basis)[3]) {
    const auto front = load(c.front), up = load(c.up);
    if (!finite(load(c.position)) || !unit(front) || !unit(up) ||
        std::abs(dot(front, up)) > tolerance) return false;
    basis[2] = normalized(front);
    basis[0] = normalized(cross(up, front));
    basis[1] = cross(basis[2], basis[0]);
    return true;
}

bool rigid(const CameraDelta& d) {
    const V a = load(d.rotation), b = load(d.rotation + 3), c = load(d.rotation + 6);
    return finite(load(d.translation)) && unit(a) && unit(b) && unit(c) &&
        std::abs(dot(a,b)) <= tolerance && std::abs(dot(b,c)) <= tolerance &&
        std::abs(dot(c,a)) <= tolerance && dot(cross(a,b),c) > 0;
}
} // namespace

bool relativeCamera(const good_render::Camera& from, const good_render::Camera& to,
                    CameraDelta& out) noexcept {
    out = {};
    V a[3], b[3];
    if (!axes(from, a) || !axes(to, b)) return false;
    const V offset = load(from.position) - load(to.position);
    CameraDelta next;
    for (int j = 0; j < 3; ++j) {
        const double t = dot(offset, b[j]);
        if (!fits(t)) return false;
        next.translation[j] = float(t);
        for (int i = 0; i < 3; ++i)
            next.rotation[3*i + j] = float(dot(a[i], b[j]));
    }
    out = next;
    return true;
}

bool ClipSource::valid() const noexcept {
    if (!lens.valid() || !std::isfinite(lens.tanX) || !std::isfinite(lens.tanY) ||
        !std::isfinite(unitsPerMeter) || unitsPerMeter <= 0 ||
        !std::isfinite(zScale) || !std::isfinite(zBias)) return false;
    // D3D [0,1] depth with positive near plane. Includes forward and
    // reversed depth, with an infinite far plane at scale 1 or 0.
    return (zScale >= 1 && zBias < 0) || (zScale <= 0 && zBias > 0);
}

ClipSource ClipSource::perspective(Lens lens, float unitsPerMeter,
                                   float nearZ, float farZ, bool reverseZ) noexcept {
    if (!(nearZ > 0 && farZ > nearZ) || !std::isfinite(farZ)) return {};
    const double n = nearZ, f = farZ;
    const double a = reverseZ ? -n/(f - n) : f/(f - n);
    const double b = (reverseZ ? n : -n)*f/(f - n);
    if (!fits(a) || !fits(b)) return {};
    const ClipSource source{lens, unitsPerMeter, float(a), float(b)};
    return source.valid() ? source : ClipSource{};
}

ReflectionPlane ReflectionPlane::water(const good_render::Camera& camera, Lens lens) noexcept {
    V basis[3];
    if(!axes(camera,basis) || !lens.valid()) return {};
    ReflectionPlane p{};
    p.lens=lens;
    for(int i=0;i<3;++i) p.up[i]=float(basis[i].y);
    p.height=camera.position[1];
    // Bound the height change over all four corners of a unit-depth
    // slice. Leave room between valid geometry and the clear value.
    p.scale=.9f/std::sqrt(1+lens.tanX*lens.tanX+lens.tanY*lens.tanY);
    return p.valid()?p:ReflectionPlane{};
}

bool ReflectionPlane::valid() const noexcept {
    return unit(load(up)) && height>.15f && std::isfinite(height) &&
           scale>0 && scale<=1 && lens.valid() &&
           std::isfinite(lens.tanX) && std::isfinite(lens.tanY);
}

bool reflectionClipMatrix(const ClipSource& s,const ReflectionPlane& plane,float out[16]) noexcept {
    if(!out) return false;
    std::fill_n(out,16,0.f);
    if(!s.valid() || !plane.valid()) return false;
    const auto normal=load(plane.up);
    float result[16];
    for(int i=0;i<4;++i) {
        const double cw=i==3, cz=i==2;
        const double metres=s.unitsPerMeter*(cz-s.zScale*cw)/s.zBias;
        const V v{i==0?s.lens.tanX:0., i==1?s.lens.tanY:0., cw};
        const double above=dot(v,normal)+plane.height*metres;
        const V m=v-normal*(2*above);
        const double row[]{m.x/plane.lens.tanX,-m.y/plane.lens.tanY,
                           m.z-plane.scale*above,m.z};
        for(int j=0;j<4;++j) {
            if(!fits(row[j])) return false;
            result[4*i+j]=float(row[j]);
        }
    }
    std::copy_n(result,16,out);
    return true;
}

static bool eyeMatrix(const ClipSource& s, const Eye& eye, float out[16],
                      const CameraDelta* delta,bool points) noexcept {
    if (!out) return false;
    std::fill_n(out, 16, 0.f);
    const V pos = load(eye.position), q = load(eye.orientation);
    const double w = eye.orientation[3], norm2 = dot(q,q) + w*w;
    const double l = eye.left, r = eye.right, d = eye.down, u = eye.up;
    if (!s.valid() || !finite(pos) || !(std::abs(norm2 - 1) <= tolerance) ||
        !(l < r && d < u) || !std::isfinite(r - l) || !std::isfinite(u - d) ||
        (delta && !rigid(*delta))) return false;

    // Evaluate this linear transform on each homogeneous basis vector.
    // The four transformed vectors are the rows of the GPU matrix.
    float result[16];
    for (int i = 0; i < 4; ++i) {
        const double cz = i == 2, cw = i == 3;
        // Undo projection without a perspective divide. h=1 for standard
        // points, h=0 for directions. Input w may be negative on a turn.
        // Avoid multiplying a small difference of two large clip
        // coordinates by the entire displacement of a third-person boom.
        // For a finite point slot Z supplies the constant one directly.
        const double h = points ? cz : (cz - s.zScale*cw) / s.zBias;
        V v{i == 0 ? s.lens.tanX : 0.f, i == 1 ? s.lens.tanY : 0.f, cw};
        if (delta) {
            const auto* m = delta->rotation;
            v = load(m)*v.x + load(m+3)*v.y + load(m+6)*v.z +
                load(delta->translation)*(h*s.unitsPerMeter);
        }

        // LH view -> XR. Subtract the eye centre in the observer frame,
        // then rotate by the inverse unit quaternion (xyzw).
        v.z = -v.z;
        v = v - pos*(h*s.unitsPerMeter);
        const V t = cross(q,v);
        v = v + (cross(q,t) - t*w)*(2/norm2);
        const double depth = -v.z;
        // Keep the source depth convention: A*depth + B*h, regrouped
        // to preserve the input clip z exactly for an unchanged pose.
        const double row[4]{
            (2*v.x - (r+l)*depth)/(r-l),
            (2*v.y - (u+d)*depth)/(u-d),
            points ? .08*s.unitsPerMeter*h : cz + s.zScale*(depth-cw),
            depth
        };
        for (int j = 0; j < 4; ++j) {
            if (!fits(row[j])) return false;
            result[4*i + j] = float(row[j]);
        }
    }
    std::copy_n(result, 16, out);
    return true;
}

bool eyeClipMatrix(const ClipSource& s,const Eye& eye,float out[16],const CameraDelta* delta) noexcept {
    return eyeMatrix(s,eye,out,delta,false);
}

bool eyePointMatrix(const ClipSource& s,const Eye& eye,float out[16],const CameraDelta* delta) noexcept {
    return eyeMatrix(s,eye,out,delta,true);
}

} // namespace vr
