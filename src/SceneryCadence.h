#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace vr::scenery {
// This controls admission to the expensive, complete scene capture only.
// It never sleeps or changes when a game frame, eye or pose is submitted.
class SceneryCadence {
public:
    enum class Rate : unsigned { Unrestricted, Balanced, Quiet };
    static constexpr Rate rate(unsigned n) noexcept {return n<=2?Rate(n):Rate::Unrestricted;}
    static constexpr unsigned maxPosts=6; // leave a slot for a short-lived effect on every game frame
    static constexpr float maxSpeed=.24f; // rad/s
    // The head passes through zero velocity when a turn reverses. Stay
    // at full cadence long enough to distinguish that from a quiet view.
    static constexpr unsigned quietMs=500;
    struct View {
        uint64_t now{},pose{},epoch{},world{};
        unsigned map{},events{};
        std::array<float,3> player{},camera{},forward{};
        float fov{},aspect{},yaw{},pitch{},speed{};
        bool ready{},busy{};
    };
    struct Counts {unsigned observed{},settled{},deferred{},interrupts{},longestMs{};};
private:
    View anchor_{},latest_{};
    Counts counts_{};
    Rate lastRate_{};
    uint64_t lastPost_{},lastStart_{};
    unsigned gap_{},posts_{};
    bool settled_{},counted_{};
    static float square(const std::array<float,3>& a,const std::array<float,3>& b) noexcept {
        float d{};
        for(unsigned i=0;i<3;++i) d+=(a[i]-b[i])*(a[i]-b[i]);
        return d;
    }
    static bool current(uint64_t now,uint64_t sample,uint64_t maxAge) noexcept {
        return sample && now>=sample && now-sample<=maxAge;
    }
    static bool still(const View& a,const View& b) noexcept {
        // Compare the player to the start of the quiet interval, the
        // angles to the last full scene. A slow look can continue if
        // each new observation stays within the captured field.
        return a.epoch==b.epoch && a.events==b.events && a.map==b.map &&
            a.fov==b.fov && a.aspect==b.aspect && square(a.player,b.player)<.0001f &&
            square(a.camera,b.camera)<.04f && square(a.forward,b.forward)<.000225f &&
            std::abs(a.yaw-b.yaw)<.015f && std::abs(a.pitch-b.pitch)<.015f;
    }
public:
    void clear() noexcept {
        if(settled_) ++counts_.interrupts;
        anchor_={};lastStart_=lastPost_=0;gap_=posts_=0;settled_=counted_=false;
    }
    void observe(Rate mode,const View& v,unsigned settleMs=quietMs) noexcept {
        if(mode==Rate::Unrestricted) {clear();lastRate_=mode;return;}
        ++counts_.observed;
        const auto elapsed=v.now-lastPost_;
        if(mode!=lastRate_ || !current(v.now,lastPost_,90)) clear();
        lastRate_=mode;
        if(!v.ready || v.busy || !v.map || !v.epoch || !current(v.now,v.pose,75) ||
           !current(v.now,v.world,75) || !(v.speed>=0 && v.speed<maxSpeed) ||
           !(v.fov>0 && v.aspect>0) || !std::isfinite(v.yaw+v.pitch+v.fov+v.aspect)) {
            clear();return;
        }
        if(!anchor_.now || !still(anchor_,v)) {
            clear();anchor_=v;
        } else {
            if(elapsed) gap_=unsigned(std::min<uint64_t>(elapsed,90));
            settled_=v.now-anchor_.now>=settleMs;
            if(settled_) ++counts_.settled;
        }
        lastPost_=v.now; latest_=v; counted_=false;
        if(posts_<maxPosts) ++posts_;
    }
    void started(uint64_t now) noexcept {
        lastStart_=now;posts_=0;
        if(lastPost_) {
            anchor_.yaw=latest_.yaw;anchor_.pitch=latest_.pitch;
            anchor_.camera=latest_.camera;anchor_.forward=latest_.forward;
        }
    }
    bool settled() const noexcept {return settled_;}
    bool late(uint64_t now,unsigned events,uint64_t pose,uint64_t epoch,float yaw,float pitch,float speed) noexcept {
        // The second admission point runs inside the next game frame,
        // before its camera becomes available. A new input or tracking
        // discontinuity since PostRender must win there too.
        if(!settled_) return false;
        return defer(now,events!=anchor_.events || epoch!=anchor_.epoch || !current(now,pose,75) ||
                     !(std::abs(yaw-anchor_.yaw)<.015f && std::abs(pitch-anchor_.pitch)<.015f &&
                       speed>=0 && speed<maxSpeed));
    }
    bool defer(uint64_t now,bool urgent=false) noexcept {
        if(urgent) {clear();return false;}
        if(!settled_ || posts_>=maxPosts || !current(now,lastPost_,45) || !current(now,lastStart_,72)) return false;
        const unsigned age=unsigned(now-lastStart_);
        const unsigned budget=lastRate_==Rate::Balanced ? 54 : 72;
        // Let the next game frame arrive near the requested interval.
        // A producer already missing that budget is never slowed further.
        if(age+std::max(5u,gap_/2)>=budget) return false;
        counts_.longestMs=std::max(counts_.longestMs,age);
        // PostRender and the late depth marker can both ask in one frame.
        if(!counted_) {++counts_.deferred;counted_=true;}
        return true;
    }
    Counts take() noexcept {const Counts c=counts_;counts_={};return c;}
};
}
