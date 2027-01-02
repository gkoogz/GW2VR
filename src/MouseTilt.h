#pragma once
#include "MouseElevation.h"

namespace vr {
// Count displacement, not messages or rendered frames. Each sideways count
// cancels two counts of evidence for tilt. A long pan never incurs a debt
// that would have to be repaid before a player could look up.
class TiltGesture {
    int intent_{},side_{},direction_{},reverse_{},fraction_{};
    uint64_t last_{};
public:
    static constexpr int threshold=12;
    static constexpr uint64_t pause=150;
    static constexpr bool valid(int dx,int dy) noexcept {
        return dx>=-4096 && dx<=4096 && dy>=-4096 && dy<=4096;
    }
    int move(int dx,int dy,uint64_t now) noexcept {
        if(!valid(dx,dy)) { *this={};return 0; }
        if(!dx && !dy)return 0;
        if(now-last_>pause)*this={};
        last_=now;
        const int x=std::abs(dx),y=std::abs(dy);
        if(!direction_) {
            const int net=intent_+dy;
            intent_=net-std::clamp(net,-2*x,2*x);
            if(std::abs(intent_)<=threshold)return 0;
            direction_=intent_>0?1:-1;
            // Discard the qualification distance. Never dump it in a
            // single jump when unlocking, even at a low mouse poll rate.
            // For a sloping stroke only the fraction beyond the crossing
            // counts. Here y-2*x is strictly positive and all factors are
            // <=4096. A packed diagonal and a sequence of short steps
            // describe the same distance after crossing the threshold.
            dy=dy*(std::abs(intent_)-threshold)/(y-2*x);
            intent_=0;
        } else {
            // A change back to sideways motion takes effect on this
            // packet. Tolerate an isolated off-axis tick during a tilt.
            side_=std::max(0,side_+2*x-y);
            if(side_>=6) { *this={};return 0; }
            if(side_>0)return 0;
            if(dy*direction_<0) {
                reverse_+=y;
                if(reverse_<=3)return 0;
                direction_=-direction_;
                dy=direction_*(reverse_-3);
                fraction_=0;
            } else {
                const int cancel=std::min(reverse_,y);
                reverse_-=cancel;
                dy-=direction_*cancel;
                if(!dy)return 0;
            }
            reverse_=0;
        }
        // Preserve fractional counts at walking speed. No timer, smoothing
        // queue or post-release tail. A stationary hand cannot emit motion.
        const int scaled=3*dy+fraction_;
        fraction_=scaled%4;
        return scaled/4;
    }
};

// The renderer publishes a small route identifier. The input thread owns
// the gesture. Switching away and back must still invalidate a held tilt.
class TiltRoute {
    static_assert(unsigned(ElevationRoute::Steered)<4);
    std::atomic<uint32_t> serial_{};
    Mode mode_=Mode::Depth;
    uint32_t map_{};
public:
    void invalidate() noexcept {serial_.fetch_add(4);}
    void set(Mode mode,uint32_t map,ElevationRoute route) noexcept {
        auto old=serial_.load();
        if(mode_==mode && map_==map && kind(old)==route)return;
        mode_=mode;map_=map;
        while(!serial_.compare_exchange_weak(old,((old+4u)&~3u)|uint32_t(route))) {}
    }
    static ElevationRoute kind(uint32_t word) noexcept {return ElevationRoute(word&3u);}
    uint32_t read() const noexcept {return serial_.load();}
};

// GW2 can read both relative packets and a coalesced recentered client
// move. Only raw movement may authorize pitch. A cursor warp, a repeated
// move or a different grip must never unlock it by itself.
class TiltStroke {
    TiltGesture gesture_{};
    uint32_t route_{},stroke_{};
    int pending_{};
    uint64_t stamp_{};
public:
    int physical(uint32_t route,uint32_t stroke,int x,int y,uint64_t now) noexcept {
        if(route_!=route || stroke_!=stroke || !TiltGesture::valid(x,y)) {
            *this={};route_=route;stroke_=stroke;
        }
        const int result=gesture_.move(x,y,now);
        if(TiltRoute::kind(route)==ElevationRoute::Native) {
            // One zero on a slow stroke can simply be fractional carry.
            // Preserve coalesced approved motion until a change of direction.
            if(now-stamp_>48 || (x && std::abs(int64_t(x))>=std::abs(int64_t(y))) ||
               (y<0 && pending_>0) || (y>0 && pending_<0))pending_=0;
            if(result) {
                pending_=std::clamp(pending_+result,-4096,4096);
                stamp_=now;
            }
        }
        return result;
    }
    int client(uint32_t route,uint32_t stroke,int actual,uint64_t now) noexcept {
        const int approved=pending_;
        pending_=0;
        if(route!=route_ || stroke!=stroke_ || now-stamp_>48)return 0;
        return std::clamp(approved,std::min(0,actual),std::max(0,actual));
    }
};
} // namespace vr
