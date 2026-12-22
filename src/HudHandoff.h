#pragma once

namespace vr::detail {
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
