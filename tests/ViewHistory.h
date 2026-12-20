#pragma once
#include "WalkAnchor.h"
#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstdint>

namespace vr {
// Common thresholds for native draw and matched lighting history.
// CameraDelta comes from relativeCamera, positions are metres and
// timestamps use the monotonic capture clock in milliseconds.
struct ViewHistory {
    static float distance(const CameraDelta& d) {
        return std::hypot(d.translation[0],d.translation[1],d.translation[2]);
    }
    // For a character-locked pair, an orbit can swing a 16 m camera boom
    // by 32 m without moving the character. Use the synchronized avatars
    // only for expiry/jump tests. Keep the real camera delta for rendering
    // and deciding whether the source saw a new part of the scene.
    static float travel(const CameraDelta& d,const WalkAvatar& a,const WalkAvatar& b) {
        if(!a.valid || !b.valid) return distance(d);
        return std::hypot(a.position[0]-b.position[0],a.position[1]-b.position[1],a.position[2]-b.position[2]);
    }
    static bool valid(const CameraDelta& d,uint64_t then,uint64_t now,
                      const WalkAvatar& a={},const WalkAvatar& b={}) {
        if(now<then || now-then>12000 || !std::isfinite(d.rotation[8])) return false;
        const float moved=travel(d,a,b);
        // Both captured avatars are within 42 m of their own cameras.
        return moved<=25.f && (!(a.valid && b.valid) || distance(d)<=84.01f+moved);
    }
    static bool step(const CameraDelta& d,uint64_t then,uint64_t now,
                     const WalkAvatar& a={},const WalkAvatar& b={}) {
        if(!valid(d,then,now,a,b)) return false;
        // Turning a third-person boom can move the observer several
        // metres in one tick. A measured avatar jump still breaks a turn.
        return (!(a.valid && b.valid) && d.rotation[8]<=.96f) ||
               travel(d,a,b)<=std::max(6.f,1.f+.04f*float(now-then));
    }
    // A wide headset can still see both sides of a narrower source.
    // Score the extra directions a packet could cover, independent of
    // how far a third-person camera moved on its boom. Distant scenery
    // depends on rotation alone. Only use this to choose which real
    // geometry to retain, never to authorize or suppress a draw.
    using Fringe=std::bitset<28>;
    static Fringe fringe(const good_render::Camera& current,const good_render::Camera& old,
                         const CameraDelta& toCurrent,const StereoFraming& eyes={}) noexcept {
        if(!(current.aspect>0 && current.fov>0 && current.fov<3.14f &&
             old.aspect>0 && old.fov>0 && old.fov<3.14f)) return {};
        const float v=std::tan(.5f*current.fov),h=v*current.aspect;
        const float oldV=std::tan(.5f*old.fov),oldH=oldV*old.aspect;
        if(!(std::isfinite(h) && std::isfinite(oldH))) return {};
        // Sample half way into the exposed strip. Without headset data
        // test the boundary itself. Require an actual interior witness.
        auto edge=[](float limit,float outer) {
            return outer>0 && outer<1.56f ? std::max(limit,.5f*(limit+std::tan(outer))) : limit;
        };
        const float l=-edge(h,eyes.left),r=edge(h,eyes.right);
        const float b=-edge(v,-eyes.bottom),t=edge(v,eyes.top);
        const auto& m=toCurrent.rotation;
        Fringe rays;
        auto test=[&](unsigned k,float x,float y) {
            // The rows are the saved camera axes in the current basis.
            const float z=m[6]*x+m[7]*y+m[8];
            rays[k]=z>0 && std::abs(m[0]*x+m[1]*y+m[2])<oldH*z &&
                           std::abs(m[3]*x+m[4]*y+m[5])<oldV*z;
        };
        for(unsigned k=0;k<7;++k) {
            const float a=(float(k)-3.f)/3.5f;
            test(k,l,v*a);test(k+7,r,v*a);
            test(k+14,h*a,b);test(k+21,h*a,t);
        }
        return rays;
    }
    static bool turned(const CameraDelta& d) { return d.rotation[8]<=.819153f; } // 35 degrees
    static bool distinct(const CameraDelta& d) { return turned(d) || distance(d)>=7.f; }
    static bool visible(const CameraDelta& d) { return turned(d) || distance(d)>=1.f; }
};
} // namespace vr
