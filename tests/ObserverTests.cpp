#include "Observer.h"
#include "good_render.h"
#include <DirectXMath.h>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace {
using namespace vr;
using namespace DirectX;

void expect(bool ok, const char* name) {
    if (!ok) throw std::runtime_error(name);
}
void nearValue(float value, float target, const char* name, float tolerance = .00002f) {
    if (!(std::abs(value - target) <= tolerance * (1 + std::abs(target)))) {
        std::fprintf(stderr, "%s: got %.9g, expected %.9g\n", name, value, target);
        throw std::runtime_error(name);
    }
}

struct Matrix {
    float m[16]{};
    Matrix(ClipSource s, const Eye& eye, const CameraDelta* change = nullptr) {
        expect(eyeClipMatrix(s, eye, m, change), "build matrix");
    }
    XMFLOAT4 operator()(float x, float y, float z, float w) const {
        float out[4];
        for (int j = 0; j < 4; ++j) out[j] = x*m[j] + y*m[j+4] + z*m[j+8] + w*m[j+12];
        return {out[0], out[1], out[2], out[3]};
    }
};
const ClipSource standard = ClipSource::perspective({1,1}, 1, .1f, 1000);
XMFLOAT4 point(const Matrix& m, float x, float y, float d) {
    return m(x, y, standard.zScale*d + standard.zBias, d);
}

void reflectedProjection() {
    // Project physical points and their reflected images independently.
    // In world space a reflection changes the sign of height only.
    for(float pitch:{-.63f,-.2f,0.f,.24f}) for(float height:{1.5f,20.f}) {
        const float c=std::cos(pitch),s=std::sin(pitch);
        good_render::Camera camera{};
        camera.position[1]=height;
        camera.front[1]=s;camera.front[2]=c;
        camera.up[1]=c;camera.up[2]=-s;
        const auto plane=ReflectionPlane::water(camera,{1.24f,.7f});
        expect(plane.valid(),"reflection plane rejected");
        for(float units:{1.f,39.3614f}) for(bool reversed:{false,true}) {
            const auto src=ClipSource::perspective({1.24f,.7f},units,.365f*units,858*units,reversed);
            Matrix m(src,{});
            expect(reflectionClipMatrix(src,plane,m.m),"build reflected view");
            for(float y:{-1.f,0.f,3.f,12.f}) {
                const float z=70, x=3.2f;
                const float top=(y-height)*c-z*s, axial=(y-height)*s+z*c;
                const auto clip=m(units*x/src.lens.tanX,units*top/src.lens.tanY,
                                  units*src.zScale*axial+src.zBias,units*axial);
                const float mirrored=(-y-height)*s+z*c;
                nearValue(clip.w/units,mirrored,"axial position in reflection",.0001f);
                nearValue(clip.x/clip.w,x/(plane.lens.tanX*mirrored),"reflected x",.0001f);
                nearValue(clip.y/clip.w,-((-y-height)*c-z*s)/(plane.lens.tanY*mirrored),"reflected y",.0001f);
                if(y<0) expect(clip.z>clip.w,"underwater surface passed the clip plane");
                if(y>0) expect(clip.z>0 && clip.z<clip.w,"dry surface lost at clip plane");
                const float along=s-c*clip.y*plane.lens.tanY/clip.w;
                const float distance=height/((clip.z/clip.w-1)/plane.scale-along);
                nearValue(distance,mirrored,"reflected metric depth",.001f);
            }
        }
        camera.position[1]=-.05f;
        expect(!ReflectionPlane::water(camera,{1,.6f}).valid(),"underwater guide enabled");
    }
    float m[16]{1};
    expect(!reflectionClipMatrix(standard,{},m) && m[0]==0,"invalid reflection reused transform");
}

void rotations() {
    Matrix neutral(standard, {});
    for (int i = 0; i < 16; ++i) nearValue(neutral.m[i], i%5 == 0 ? 1.f : 0.f, "identity");
    Eye eye;
    eye.orientation[1] = 1;
    eye.orientation[3] = 0;
    Matrix back(standard, eye);
    const auto rear = point(back, .5f, -.2f, -2);
    nearValue(rear.x, -.5f, "rear right becomes left");
    nearValue(rear.y, -.2f, "up remains up");
    nearValue(rear.w, 2, "rear point visible after 180");
    nearValue(rear.z, 2*standard.zScale + standard.zBias, "rear depth");
    expect(point(back, 0, 0, 2).w < 0, "old front behind observer");
    const auto centre = point(back, 0, 0, 0);
    nearValue(centre.w, 0, "observer remains fixed, no orbit");
    nearValue(centre.x, 0, "observer has no sideways shift");

    constexpr float half = .70710678f;
    eye.orientation[3] = half;
    eye.orientation[1] = -half;
    const auto right = point(Matrix(standard, eye), 4, 0, 0);
    nearValue(right.x, 0, "90 right centres +X");
    nearValue(right.w, 4, "rotation at zero input w");
    eye.orientation[1] = 0;
    eye.orientation[0] = half;
    nearValue(point(Matrix(standard, eye), 0, 3, 0).w, 3, "positive pitch looks up");
    eye.orientation[0] = 0;
    eye.orientation[2] = half;
    nearValue(point(Matrix(standard, eye), 0, 1, 4).x, 1, "positive roll");
}

void stereo() {
    Eye l, r;
    l.position[0] = -.032f;
    r.position[0] = .032f;
    for (float d : {2.f, 8.f}) {
        const auto a = point(Matrix(standard, l), 0, 0, d);
        const auto b = point(Matrix(standard, r), 0, 0, d);
        nearValue(a.x/a.w - b.x/b.w, .064f/d, "correct disparity and eye order");
    }
    r.position[1] = .3f;
    r.position[2] = -.5f;
    const auto moved = point(Matrix(standard, r), .032f, .3f, 2);
    nearValue(moved.x, 0, "right shift");
    nearValue(moved.y, 0, "up shift");
    nearValue(moved.w, 1.5f, "forward shift");
    const auto ray = Matrix(standard, r)(.2f, .5f, standard.zScale, 1);
    nearValue(ray.x, .2f, "direction unaffected by position");
    nearValue(ray.y, .5f, "direction invariant Y");
    nearValue(ray.w, 1, "direction invariant depth");
}

// Compare with DirectXMath in view space, without inverting any clip data.
void reference() {
    Eye eye;
    eye.left = -.86f; eye.right = 1.05f; eye.down = -1.17f; eye.up = .9f;
    eye.position[0] = -.031f; eye.position[1] = .025f; eye.position[2] = -.113f;
    const auto rotation = XMQuaternionRotationRollPitchYaw(.3f, -1.4f, .45f);
    XMFLOAT4 q;
    XMStoreFloat4(&q, rotation);
    eye.orientation[0] = q.x; eye.orientation[1] = q.y;
    eye.orientation[2] = q.z; eye.orientation[3] = q.w;
    for (float scale : {1.f, 39.37008f}) for (bool reversed : {false, true}) {
        const float n = scale*.1f, f = scale*1000;
        const auto src = ClipSource::perspective({1.7f, .81f}, scale, n, f, reversed);
        const Matrix m(src, eye);
        const float zn = reversed ? f : n, zf = reversed ? n : f;
        const auto projection = XMMatrixPerspectiveOffCenterLH(
            eye.left*zn, eye.right*zn, eye.down*zn, eye.up*zn, zn, zf);
        const auto origin = XMVectorSet(eye.position[0], eye.position[1], eye.position[2], 0);
        for (float depth : {2.f, -5.f, 0.f, 9.f}) {
            const auto input = XMVectorSet(2.3f, -.47f, -depth, 0);
            auto p = XMVector3InverseRotate(XMVectorSubtract(input, origin), rotation);
            p = XMVectorMultiply(p, XMVectorSet(scale, scale, -scale, 0));
            XMFLOAT4 expected;
            XMStoreFloat4(&expected, XMVector3Transform(p, projection));
            const auto actual = m(2.3f*scale/src.lens.tanX, -.47f*scale/src.lens.tanY,
                                  src.zScale*depth*scale + src.zBias, depth*scale);
            nearValue(actual.x, expected.x, "asymmetric horizontal FOV");
            nearValue(actual.y, expected.y, "asymmetric vertical FOV");
            nearValue(actual.z, expected.z, "D3D depth");
            nearValue(actual.w, expected.w, "axial depth");
        }
    }
    expect(ClipSource{{1,1}, 1, 1, -.1f}.valid(), "infinite projection");
    expect(ClipSource{{1,1}, 1, 0, .1f}.valid(), "reversed infinite projection");
}

void cameraMotion() {
    good_render::Camera a{};
    a.front[2] = a.up[1] = 1;
    a.position[0] = 4000;
    auto b = a;
    b.front[0] = 1; b.front[2] = 0;
    b.position[0] += 2;
    b.position[2] = 1;
    CameraDelta delta;
    expect(relativeCamera(a, b, delta), "valid camera pair");
    nearValue(delta.translation[0], 1, "translation in target basis");
    nearValue(delta.translation[2], -2, "translation Z");
    nearValue(delta.rotation[2], 1, "old right becomes new front");
    nearValue(delta.rotation[6], -1, "old front becomes left");
    Eye eye;
    eye.position[0] = -.032f;
    const auto v = point(Matrix(standard, eye, &delta), 5, .5f, 1);
    nearValue(v.x, .032f, "camera before eye transform");
    nearValue(v.y, .5f, "camera motion vertical");
    nearValue(v.w, 3, "camera motion depth");
    b.up[0] = 1;
    expect(!relativeCamera(a, b, delta), "reject non-orthogonal camera");
    nearValue(delta.rotation[2], 0, "clear stale delta");
}

void invalid() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    auto reject = [](ClipSource s, Eye e = {}, const CameraDelta* delta = nullptr) {
        float m[16]{1};
        expect(!eyeClipMatrix(s, e, m, delta), "invalid transform must fail");
        for (float v : m) expect(v == 0, "failed output cleared");
    };
    reject({});
    reject({{1,1}, 1, 0, 0});
    reject({{1,1}, 0, 1, -1});
    reject({{1,1}, 1, 1, 1});
    reject({{inf,1}, 1, 1, -1});
    reject({{1,1}, 1, nan, -1});
    reject(ClipSource::perspective({1,1}, 1, 2, 1));
    reject(ClipSource::perspective({1,1}, 1, 0, 100));
    Eye e;
    e.left = e.right; reject(standard, e);
    e = {}; e.down = nan; reject(standard, e);
    e = {}; e.up = inf; reject(standard, e);
    e = {}; e.orientation[3] = 0; reject(standard, e);
    e = {}; e.orientation[2] = nan; reject(standard, e);
    e = {}; e.position[0] = inf; reject(standard, e);
    CameraDelta d;
    d.rotation[0] = d.rotation[4] = 1;
    d.rotation[8] = -1;
    reject(standard, {}, &d);
    expect(!eyeClipMatrix(standard, {}, nullptr), "null output");
}
} // namespace

int main() try {
    reflectedProjection();
    rotations();
    stereo();
    reference();
    cameraMotion();
    invalid();
    std::puts("PASS: observer turns, stereo, asymmetric projection, depth, camera motion, invalid inputs.");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL: %s\n", e.what());
    return 1;
}
