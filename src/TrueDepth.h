#pragma once
#include "Bridge.h"
#include "EyeWarp.h"
#include <cmath>

namespace vr {
// Short-lived offer of one complete GW2 camera image to BOTH display
// eyes. The Reader retains both resources until the next pair boundary.
// Never mix a packet's colour or Z with Bridge::latest's newer position.
struct TrueDepth {
    EyeWarp::Center image{};
    good_render::Camera camera{};
    uint64_t sequence{},captured{};

    static TrueDepth acquire(const Sample& post,uint64_t generation,uint64_t now) noexcept {
        const auto& f=post.info;
        if(!f.trueDepth || !f.cameraOnly || !post.world || !post.depth || !f.generation ||
           f.generation!=generation || !f.sequence || f.panel!=GamePanel::Ordinary ||
           !f.lens.valid() || !(f.zFar>.08f) || !std::isfinite(f.zFar) ||
           !f.capturedMs || f.capturedMs>now)return {};
        // Keep one opaque pair while waiting for the next game post.
        // A temporal crossfade shows two poses of every moving object.
        // Withdraw both eyes together on expiry, travel or a mode change.
        const auto age=now-f.capturedMs;
        if(age>=NativeSweep::lifetime)return {};
        return {{post.world.Get(),post.depth.Get(),{},f.lens,f.zFar,1.f},
                f.camera,f.sequence,f.capturedMs};
    }
    // Both eyes, labels and pointer have already been placed relative to
    // this replay camera. Only the rays querying the new picture change basis.
    EyeWarp::Center from(const good_render::Camera& replay) const noexcept {
        auto result=image;
        if(!result || !relativeCamera(replay,camera,result.toGame))return {};
        return result;
    }
};
} // namespace vr
