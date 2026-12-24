#pragma once
#include <algorithm>
#include <cstdint>

namespace vr {
// A scene whose own draws disagree with the reported camera would appear in
// the wrong place for one update. Keep the previous scene instead, but only
// briefly. One that is still disputed after that is what the game is drawing,
// so show it, and do not hold another until the two agree again.
class SceneGate {
    unsigned held_{};
    uint64_t since_{};
    bool spent_{};
public:
    static constexpr unsigned most=2;
    static constexpr uint64_t longest=250;
    void reset() noexcept {held_=0;since_=0;spent_=false;}
    // shown is the capture time of the scene on display, 0 without one.
    // stale is the age at which that scene would be hidden.
    bool withhold(bool disputed,uint64_t now,uint64_t shown,unsigned stale) noexcept {
        if(!disputed) {reset();return false;}
        const bool usable=shown && now>=shown && now-shown<=stale/2;
        const bool open=!held_ || (held_<most && now>=since_ && now-since_<longest);
        if(spent_ || !usable || !open) {
            spent_=true;
            return false;
        }
        if(!held_++) since_=now;
        return true;
    }
};
}
