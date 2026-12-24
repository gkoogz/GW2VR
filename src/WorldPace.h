#pragma once
#include <algorithm>

namespace vr {
// When the world thread may start its next pair. The time between the first
// and the last GPU stamp of a pair also holds whatever the game and the
// headset thread drew in between, so that span says how long the pair took,
// not what it cost. Counting the whole span against the world's share of the
// GPU halved its rate again while the game was busy: 25 ms measured, 11 ms
// of its own, one pair every 50 ms. The cheapest run of each stage over the
// same timed pairs is close to the pair's own work.
class WorldPace {
    float own_=1; // the pair's own work as a part of its measured span
public:
    static constexpr float share=.5f; // of the GPU at most, for a steady picture and the game
    static constexpr float least=.4f; // never trust the cheapest runs further than this
    // Mean and cheapest ms per stage of one window of timed pairs.
    template<class Parts>
    void window(const Parts& parts) noexcept {
        float mean=0,quiet=0;
        for(unsigned i=0;i<Parts::limit;++i) {mean+=parts.ms[i];quiet+=parts.quiet[i];}
        // A stage that ran in few pairs counts fully as cheapest and little
        // in the mean, which only makes this more careful.
        if(parts.pairs<8 || !(mean>0) || !(quiet>0))return;
        own_=.5f*own_+.5f*std::clamp(quiet/mean,least,1.f);
    }
    void reset() noexcept {own_=1;}
    float own() const noexcept {return own_;}
    // From the start of one pair to the start of the next, in ms. Never
    // sooner than every second refresh, later while the headset thread
    // misses refreshes. While it misses, the room is given back: at full
    // easing the whole span counts again, as it did before this class, so
    // the world never takes more of the GPU than it did where the headset
    // is already short.
    float interval(float spanMs,float refreshMs,unsigned ease) const noexcept {
        const float own=own_+(1-own_)*float(std::min(ease,2u))*.5f;
        return std::max(float(2+ease)*refreshMs-1.5f,std::min(spanMs*own/share,100.f));
    }
};
} // namespace vr
