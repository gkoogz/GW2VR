#pragma once
#include "Bridge.h"
#include "Observer.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vr::scenery {
// Draws which can change between the two eye pictures of a scene cannot
// lend their light, even if there are too many of them for a pose label.
// In particular, a rigid object carried by a player is not scenery.
struct SurfaceLife {
    bool opaque{},sampled{},skinned{},transient{},moving{},effect{};
    constexpr bool stable() const noexcept {
        return opaque && !sampled && !skinned && !transient && !moving && !effect;
    }
};

// The eye material is cleared with A=1. GW2's shaders can put any value
// in alpha (often zero even on opaque terrain). Scenery preserves the
// clear value. Surviving live fragments set A=0. A later static fragment
// in front of one of these also gets fresh lighting, conservatively.
struct SurfaceMask {
    ID3D11BlendState* preserve{};
    ID3D11BlendState* exclude{};
    explicit operator bool() const noexcept {return preserve && exclude;}
    ID3D11BlendState* opaque(bool stable) const noexcept {return stable?preserve:exclude;}
};

enum class LightingRate : unsigned { EveryFrame, Scene, Adaptive };
constexpr LightingRate lightingRate(unsigned value) noexcept {
    return value<=unsigned(LightingRate::Adaptive)?LightingRate(value):LightingRate::EveryFrame;
}

// A key is never made from a reprojected picture. Ages refer to the last
// *fully* shaded eye, including when the game has stopped sending scenes.
struct LightKey {
    good_render::Camera camera{};
    Eye eye{};
    uint64_t clock{},capture{},sequence{},generation{};
    unsigned map{},width{},height{},path{};
    Lens lens{};
    float farZ{};
    static LightKey at(const FrameInfo& f,const Eye& eye,uint64_t now,unsigned path,
                       uint64_t presentationGeneration=0) noexcept {
        // Matched colour/depth packets have a map and capture clock, but
        // no generation. Their matching bridge packet owns that counter.
        return {f.camera,eye,now,f.capturedMs,f.sequence,f.generation?f.generation:presentationGeneration,
                f.map,f.width,f.height,path,f.lens,f.zFar};
    }
};

struct LightPlan {
    enum class Action { Direct, Record, Read } action=Action::Direct;
    float nearest{},age{};
    // Maps (current tangent x, current tangent y, 1, inverse metres)
    // to the previous eye with positive z forward. Divide xy by z.
    float axes[3][4]{};
    bool identical{};
    bool read() const noexcept {return action==Action::Read;}
};

struct LightSchedule {
    static constexpr size_t maxBytes=320ull*1024*1024;
    static constexpr size_t bytes(unsigned w,unsigned h) noexcept {
        // Lit colour, plain material and approved depth in both eyes.
        return w && h && w<=16384 && h<=16384 ? size_t(24)*w*h : 0;
    }
    static constexpr bool fits(unsigned w,unsigned h) noexcept {
        return bytes(w,h)>0 && bytes(w,h)<=maxBytes;
    }
    static bool valid(const LightKey& k) noexcept {
        const auto& e=k.eye;
        float norm=0;
        for(float x:e.orientation) norm+=x*x;
        for(float x:e.position) if(!std::isfinite(x)) return false;
        CameraDelta check;
        return k.width && k.height && k.sequence && k.clock && k.lens.valid() &&
            std::isfinite(k.lens.tanX+k.lens.tanY) && std::isfinite(k.farZ) && k.farZ>.08f &&
            e.left<e.right && e.down<e.up && std::isfinite(e.right-e.left+e.up-e.down) &&
            std::abs(norm-1)<.001f && relativeCamera(k.camera,k.camera,check);
    }

    // Axes of a right-handed XR eye expressed in the left-handed camera.
    // Both the third basis vector and the z coordinate change sign.
    static void basis(const Eye& e,float (&m)[3][3]) noexcept {
        const auto* q=e.orientation;
        const float x=q[0],y=q[1],z=q[2],w=q[3];
        m[0][0]=1-2*(y*y+z*z);m[0][1]=2*(x*y+z*w);m[0][2]=-2*(x*z-y*w);
        m[1][0]=2*(x*y-z*w);m[1][1]=1-2*(x*x+z*z);m[1][2]=-2*(y*z+x*w);
        m[2][0]=-2*(x*z+y*w);m[2][1]=-2*(y*z-x*w);m[2][2]=1-2*(x*x+y*y);
    }
    static LightPlan plan(LightingRate rate,const LightKey& old,const LightKey& now) noexcept {
        using A=LightPlan::Action;
        if(rate==LightingRate::EveryFrame || !valid(now)) return {};
        const LightPlan record{A::Record};
        const auto& a=old.eye;
        const auto& b=now.eye;
        // A new source can change illumination without changing depth, a
        // material, or the camera. Always refresh it. A long-lived cache
        // that tried to validate each pixel against a newer capture cost
        // more than fresh shading in both live trials.
        if(!old.clock || now.clock<old.clock || now.capture!=old.capture || now.sequence!=old.sequence ||
           old.width!=now.width || old.height!=now.height || old.map!=now.map ||
           old.generation!=now.generation || old.path!=now.path || old.farZ!=now.farZ ||
           old.lens.tanX!=now.lens.tanX || old.lens.tanY!=now.lens.tanY ||
           a.left!=b.left || a.right!=b.right || a.up!=b.up || a.down!=b.down) return record;
        LightPlan p{A::Read};
        const uint64_t age=now.clock-old.clock;
        if(age>=125) return record;
        p.age=float(age);

        CameraDelta d;
        if(!relativeCamera(now.camera,old.camera,d)) return record;
        float from[3][3],to[3][3];
        basis(b,from);basis(a,to);
        float offset[3]{};
        for(unsigned j=0;j<3;++j) {
            offset[j]=d.translation[j]-(j==2?-a.position[j]:a.position[j]);
            for(unsigned k=0;k<3;++k)
                offset[j]+=(k==2?-b.position[k]:b.position[k])*d.rotation[3*k+j];
        }
        float shift=0,trace=0;
        for(unsigned i=0;i<3;++i) {
            for(unsigned j=0;j<3;++j) {
                p.axes[i][3]+=offset[j]*to[i][j];
                for(unsigned k=0;k<3;++k) for(unsigned r=0;r<3;++r)
                    p.axes[i][k]+=from[k][r]*d.rotation[3*r+j]*to[i][j];
            }
            shift+=p.axes[i][3]*p.axes[i][3];
            trace+=p.axes[i][i];
        }
        // Combined camera motion, including the character's walk and the
        // game's orbit, matters more than the headset quaternion alone.
        if(!(shift<1.0f && trace>2.9563f)) return record; // 1 m or 12 degrees
        p.identical=shift<1.e-12f;
        for(unsigned i=0;i<3;++i) for(unsigned j=0;j<3;++j)
            p.identical&=std::abs(p.axes[i][j]-(i==j?1.f:0.f))<1.e-6f;
        // If the source is slow, close surfaces get progressively
        // shorter lifetimes even while the very same scene repeats.
        p.nearest=age<42?0.f:age<84?3.f:9.f;
        // A short step exposes an entirely different side of a nearby
        // surface even when its depth and diffuse material still match.
        // Limit parallax to about 1/20 of the distance to the surface.
        // Rotation about the eye does not consume this allowance.
        if(!p.identical) p.nearest=std::max(p.nearest,20.f*std::sqrt(shift));
        return p;
    }
};
} // namespace vr::scenery
