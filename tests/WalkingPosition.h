#pragma once
#include "Bridge.h"
#include "ViewHistory.h"

namespace vr {
// A newer pre-HUD frame can arrive before the next geometry packet. Move
// the observer to that measured point, expressed in the packet's own basis.
// No velocity estimate, game camera edits or integration across frames.
struct WalkingPosition {
    float x{},y{},z{};
    bool valid{};
    static WalkingPosition measure(const good_render::Camera& anchor,uint64_t captured,
                                   const FrameInfo& fresh,uint64_t now) noexcept {
        const auto t=fresh.capturedMs;
        if(!captured || t<=captured || t>now || now-t>100 || t-captured>200 ||
           !fresh.lens.valid() || !std::isfinite(fresh.lens.tanX) || !std::isfinite(fresh.lens.tanY))
            return {};
        CameraDelta d;
        // The offset is translation only. Ignore turns beyond three
        // degrees, discontinuous movement and large changes of zoom.
        if(!relativeCamera(fresh.camera,anchor,d) || d.rotation[8]<.99863f ||
           d.rotation[4]<.99863f || !(std::abs(fresh.camera.fov-anchor.fov)<.002f) ||
           !(std::abs(fresh.camera.aspect-anchor.aspect)<.002f) ||
           ViewHistory::distance(d)>std::min(1.5f,.12f+.012f*float(t-captured))) return {};
        return {d.translation[0],d.translation[1],-d.translation[2],true};
    }
    void apply(Eye& eye) const noexcept {
        eye.position[0]+=x;
        eye.position[1]+=y;
        eye.position[2]+=z;
    }
};
} // namespace vr
