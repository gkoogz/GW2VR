#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace vr {
// The headset hand is driven by raw mouse counts, which bypass the pointer
// speed and acceleration Windows applies to every other cursor. One count
// per pixel feels slow on a HUD that surrounds the player. Keep precise
// aim at one to one and let a quick stroke travel further, with one plain
// setting on top. Message thread only, apart from the setting.
class PointerPace {
    uint64_t tick_{};
    float sum_{},rate_{},restX_{},restY_{};
public:
    static constexpr float slow=.35f,quick=3.2f,reach=2.4f;
    std::atomic<float> speed{0}; // 1 is the standard pace, 0 leaves counts alone
    static float curve(float countsPerMs) noexcept {
        const float t=std::clamp((countsPerMs-slow)/(quick-slow),0.f,1.f);
        return 1.f+(reach-1.f)*t*(2.f-t);
    }
    void reset() noexcept {tick_=0;sum_=rate_=restX_=restY_=0;}
    void scale(uint64_t now,long& x,long& y) noexcept {
        const float s=speed.load(std::memory_order_relaxed);
        if(!(s>0))return;
        // Many packets share one coarse tick and one slow game frame.
        // Measure whole intervals, and forget the speed after a rest.
        if(tick_ && (now<tick_ || now-tick_>120)) {sum_=rate_=restX_=restY_=0;tick_=now;}
        else if(!tick_)tick_=now;
        else if(now>tick_) {
            const float dt=float(now-tick_),r=sum_/dt;
            rate_+=std::min(1.f,dt/(r>rate_ ? 12.f:28.f))*(r-rate_);
            sum_=0;tick_=now;
        }
        sum_+=std::hypot(float(x),float(y));
        // The first burst of a stroke has no history. Its own size says
        // enough once it exceeds what one frame of slow aiming delivers.
        const float gain=s*curve(std::max(rate_,sum_/40.f));
        const float fx=x*gain+restX_,fy=y*gain+restY_;
        x=std::lround(fx);y=std::lround(fy);
        restX_=fx-x;restY_=fy-y;
    }
};

// Supplied by the input side, called by the headset thread for each pair.
// Returns the present position of the physical hand in the game's client
// area, 0 to 1, or false to keep the position from the game's own frame.
struct PointerGrid;
using LivePointer=bool(*)(uint64_t generation,float& u,float& v,PointerGrid* grid) noexcept;
inline std::atomic<LivePointer> livePointer{};
// Update the pair's private copy, never the source packet or the input queue.
template<class Frame> bool refreshPointerHand(Frame& f) noexcept {
    const auto read=livePointer.load();
    float u,v;
    if(!read || !f.mapped || !f.grid || !read(f.generation,u,v,&f.grid))return false;
    f.grid.x=u;f.grid.y=v;
    return true;
}
} // namespace vr
