#pragma once
// The interruptions test runs the fake display callback on the same thread
// as the draw. Keep just the ages of the current and previous inputs there.
#ifdef GW2VR_TEST_DELAY
#include <cstdint>
namespace vr::test {
struct HudProbe {
    uint64_t at{},gap{},layout{},layoutAge{},decodeAge{},packetAge{},previousAge{},generation{};
    bool inspecting{},visible{},displayOnly{};
    template<class Frame,class Pair>
    void observe(uint64_t now,bool live,const Frame& f,const Pair& overlay) noexcept {
        const auto age=[now](uint64_t t){return t && t<=now?now-t:UINT64_MAX;};
        gap=age(at);
        previousAge=at && now>=at && layoutAge<=at?layoutAge+gap:UINT64_MAX;
        at=now;
        inspecting=live;visible=overlay.image && overlay.names;displayOnly=overlay.displayOnly;
        layout=f.hud?f.hud->sequence:0;
        generation=f.info.generation;
        layoutAge=age(f.hud?f.hud->time:0);
        decodeAge=age(f.hud?f.hud->decodedMs:0);
        packetAge=age(f.info.capturedMs);
    }
};
inline thread_local HudProbe hudProbe;
}
#endif
