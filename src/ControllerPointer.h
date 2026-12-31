#pragma once
#include "ControllerRay.h"
#include "PointerRig.h"

namespace vr {
// Never share a mutable, hand-shifted rig. A mouse event on the game
// thread must not wait for another XR pair to recover the normal pick.
inline PointerRig forPointer(PointerRig rig,uint64_t now) noexcept {
    if(const auto a=controllers.accepted(now,rig.handSurface))
        rig.fromHand(a.ray.from);
    return rig;
}

inline PointerRig currentPointerRig(uint64_t now) noexcept {
    return forPointer(pointerRig.load(),now);
}
} // namespace vr
