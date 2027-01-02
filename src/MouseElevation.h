#pragma once
#include "PlayMode.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace vr {
// Only True Depth without Orbit has an unassisted GW2 camera. With
// automatic free look, a physical Y count must NOT also move the native
// camera. Its new direction is part of the next head steering request.
enum class ElevationRoute { Theater, Locked, Native, Steered };
constexpr ElevationRoute elevationRoute(Mode mode,bool locked) noexcept {
    return theaterMode(mode) ? ElevationRoute::Theater : locked ? ElevationRoute::Locked :
        depthDrive(mode)==DepthDrive::Mouse ? ElevationRoute::Native : ElevationRoute::Steered;
}
constexpr bool interceptVertical(ElevationRoute route) noexcept {
    return route==ElevationRoute::Locked || route==ElevationRoute::Steered;
}

// A single mailbox for relative physical camera counts. The input thread
// never writes a pose. A menu, focus change or route transition atomically
// revokes the stroke. The game thread drains once before steering, including
// frames that retry an orbit request after finding clear UI pixels.
class PitchMailbox {
    struct Batch { uint32_t when; int32_t y; };
    static_assert(sizeof(Batch)==8);
    static constexpr int32_t closed=INT32_MIN;
    static constexpr uint32_t lifetime=88;
    std::atomic<Batch> pending_{{0,closed}};
public:
    void enable(bool on) noexcept {
        if(!on) {pending_.store({0,closed});return;}
        Batch empty{0,closed};
        pending_.compare_exchange_strong(empty,{0,0});
    }
    void put(int y,uint64_t now) noexcept {
        if(!y || y>4096 || y< -4096) return;
        const uint32_t stamp=uint32_t(now);
        auto prior=pending_.load();
        while(prior.y!=closed) {
            const int counts=stamp-prior.when<=lifetime ? prior.y : 0;
            const Batch next{stamp,std::clamp(counts+y,-4096,4096)};
            if(pending_.compare_exchange_weak(prior,next))return;
        }
    }
    int take(uint64_t now) noexcept {
        auto prior=pending_.load();
        while(prior.y!=closed && prior.y) {
            if(pending_.compare_exchange_weak(prior,{0,0}))
                return uint32_t(now)-prior.when<=lifetime ? prior.y : 0;
        }
        return 0;
    }
};

// Packet-local basis. Unlike the saved angle offset this is transient.
// Capture the actual native camera on the same post as depth and color.
struct MouseElevation {
    bool native{};
    float degrees{};
    float at(const float* front) const noexcept {
        if(!native)return degrees;
        if(!front || !std::isfinite(front[1]))return 0;
        const float h=std::hypot(front[0],front[2]);
        if(!(h>.01f && h<=1.025f))return 0;
        return std::atan2(front[1],h)*57.295779513f;
    }
};
class MousePitch {
    Mode mode_=Mode::Depth;
    uint32_t map_{};
    float angle_{};
public:
    void reset(PitchMailbox& counts) noexcept {
        counts.enable(false);
        mode_=Mode::Depth;map_=0;angle_=0;
    }
    MouseElevation update(PitchMailbox& counts,Mode mode,uint32_t map,ElevationRoute route,
                          bool allow,uint64_t now,float scale,float trim) noexcept {
        if(mode!=mode_ || (map && map!=map_) || route!=ElevationRoute::Steered) {
            reset(counts);mode_=mode;map_=map;
        }
        if(route!=ElevationRoute::Steered)return {route==ElevationRoute::Native,0};
        // A paused menu cannot grant motion or erase the player's last angle.
        counts.enable(allow && map);
        const int dy=counts.take(now);
        if(dy && std::isfinite(scale) && std::isfinite(trim)) {
            const float step=std::clamp(scale,25.f,200.f)*.0015f;
            angle_=std::clamp(angle_-dy*step,-60.f-trim,55.f-trim);
        }
        return {false,angle_};
    }
};
} // namespace vr
