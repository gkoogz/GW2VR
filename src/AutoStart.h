#pragma once
#include "SessionEnd.h"
#include <algorithm>
#include <cstdint>

namespace vr {
// What can be known about a headset without talking to OpenXR.
enum class HeadsetSign : unsigned { Checking, Absent, Present, Unknown };

// Starts VR once when a headset appears, and keeps out of the way after the
// player stopped it. No calls to anything, only decisions.
class AutoStart {
public:
    static constexpr uint64_t settleMs=5000,countdownMs=3000,absentMs=10000,healthyMs=60000;
    static constexpr unsigned maxTries=5;
    struct Input {
        uint64_t now{};
        bool enabled{};
        HeadsetSign sign{};
        bool ready{};      // character select or a world
        bool foreground{}; // GW2 is the active window
        bool active{};     // a session runs or is being started
        SessionEnd end{};  // of the last session
    };
private:
    enum class State { Watching, Countdown, Running, Held, Blocked };
    State state_{State::Watching};
    uint64_t loaded_{},until_{},retry_{},absentSince_{},since_{};
    unsigned failures_{};
    bool tried_{},mine_{},enabled_{};
    void ended(const Input& in) noexcept {
        if(state_!=State::Running) return; // the player stopped it
        state_=State::Watching;
        switch(in.end) {
        case SessionEnd::NoHeadset: {
            constexpr uint64_t waits[]={10000,20000,40000,60000};
            if(++failures_>=maxTries) state_=State::Held;
            else retry_=in.now+waits[std::min(failures_-1,3u)];
            break;
        }
        case SessionEnd::Lost:
            // Losses far apart are separate accidents, not a broken link.
            if(in.now-since_>=healthyMs) failures_=0;
            if(++failures_>=maxTries) state_=State::Held;
            else retry_=in.now+10000;
            break;
        // Closed from the headset, or another VR program took over.
        case SessionEnd::None: case SessionEnd::Stopped: case SessionEnd::Closed: state_=State::Held; break;
        default: state_=State::Blocked; break; // a retry cannot help
        }
    }
public:
    // True exactly once per automatic start.
    bool update(const Input& in) noexcept {
        if(!loaded_) loaded_=in.now;
        if(in.sign==HeadsetSign::Absent) {
            if(!absentSince_) absentSince_=in.now;
            if(in.now-absentSince_>=absentMs) {
                failures_=0;
                tried_=false;
                retry_=0;
                if(state_==State::Held) state_=State::Watching;
            }
        } else absentSince_=0;
        if(!in.enabled) {
            enabled_=false;
            if(state_!=State::Running) {state_=State::Watching;failures_=0;tried_=false;retry_=0;}
            if(!in.active && state_==State::Running) state_=State::Watching;
            return false;
        }
        if(!enabled_) {
            // Switching the option on is a fresh wish.
            enabled_=true;
            if(state_!=State::Running) state_=State::Watching;
        }
        if(in.active) {
            if(state_!=State::Held && state_!=State::Blocked) {
                if(state_!=State::Running || !since_) since_=in.now;
                state_=State::Running;
            }
            return false;
        }
        if(state_==State::Running) ended(in);
        if(state_==State::Held || state_==State::Blocked) return false;
        const bool found=in.sign==HeadsetSign::Present || (in.sign==HeadsetSign::Unknown && !tried_);
        const bool may=found && in.ready && in.foreground && in.now-loaded_>=settleMs && in.now>=retry_;
        if(!may) {state_=State::Watching;return false;}
        if(state_==State::Watching) {state_=State::Countdown;until_=in.now+countdownMs;return false;}
        if(in.now<until_) return false;
        state_=State::Running;
        since_=in.now;
        mine_=true;
        tried_|=in.sign==HeadsetSign::Unknown;
        return true;
    }
    // The player pressed Stop or Cancel. Holds until the headset was away.
    void stopped() noexcept {state_=State::Held;}
    // The player started VR. Forgets every earlier refusal.
    void started() noexcept {state_=State::Running;mine_=false;failures_=0;retry_=since_=0;}
    bool mine() const noexcept {return mine_;} // the last start was automatic
    bool wantsWatch(bool active) const noexcept {return !active && state_!=State::Blocked;}
    float countdown(uint64_t now) const noexcept {
        return state_==State::Countdown && now<until_ ? float(until_-now)*.001f : 0.f;
    }
};
} // namespace vr
