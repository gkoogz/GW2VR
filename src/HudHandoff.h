#pragma once

namespace vr::detail {
// [first,last) names the shared textures the caller will actually touch.
// Compare the layout against the *destination* on each device. A standby
// handoff can leave the two devices with different previous layouts.
struct TransferPlanes {
    unsigned first,last;
    constexpr bool empty() const {return first==last;}
};
constexpr TransferPlanes transferPlanes(bool camera,bool stereo,bool pointer,bool changeHud) {
    // The theater keeps the original composite for a gap in the
    // measurements. Plane 3 carries the split HUD only when it changed.
    if(!camera)return {0,stereo?(changeHud?4u:3u):1u};
    if(changeHud)return {pointer?0u:1u,2};
    return {0,pointer?1u:0u};
}

// The consumer takes one coherent packet. No waits or second copy after
// success. If the newest keyed texture isn't ready, it stays first in line.
enum class Pickup { Busy, Single, Advanced, Fallback };

template<class Packet,class Read>
Pickup pickup(const Packet& latest,const Packet& older,Read&& read) {
    const bool both=older && older->ready;
    if(read(latest,older)) {
        latest->ready=false;
        if(!both)return Pickup::Single;
        older->ready=false;
        return Pickup::Advanced;
    }
    if(!both || !read(older,latest))return Pickup::Busy;
    older->ready=false;
    return Pickup::Fallback;
}
}
