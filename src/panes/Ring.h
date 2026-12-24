#pragma once
#include "Types.h"

// Where the free pointer points. Headset thread. Package D.
namespace vr::pane {
class Ring{
public:
    void tick(const Hand&,const View&,const Pane& /*sheet*/,bool /*dragging*/,float /*dt*/) noexcept {}
    Sight sight() const noexcept {return {};}
    float red() const noexcept {return 0;}                   // 0..1, eased
    bool seen() const noexcept {return false;}
    void fill(Scene&) const noexcept {}                      // handSerial, ring*
};
} // namespace vr::pane
