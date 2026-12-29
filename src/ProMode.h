#pragma once
#include <algorithm>
#include <cstdint>

namespace vr::pro {
// A snapshot from the host, and one possible user request back to it.
// Never pass a license, path, identity, server reply or URL to the menu.
enum class Access { Unknown, Free, ProForever, Existing };
enum class Activation { Idle, Checking, Invalid, Unsigned, Unavailable, ReadError };
enum class Update { Manual, Checking, Current, Available, Scheduled, Failed, Unverified, Unconfirmed };
enum class Action { None, CheckUpdate, InstallOnExit, Activate, Purchase, Dismiss, Details };

struct Version {
    unsigned major{},minor{},patch{},build{};
    constexpr bool valid() const noexcept {
        const unsigned bits=major|minor|patch|build;
        return bits && bits<=65535;
    }
    constexpr bool newerThan(Version old) const noexcept {
        if(!valid() || !old.valid())return false;
        if(major!=old.major)return major>old.major;
        if(minor!=old.minor)return minor>old.minor;
        if(patch!=old.patch)return patch>old.patch;
        return build>old.build;
    }
};

struct View {
    bool preview{},platformApproved{},signedLicensing{};
    bool canActivate{},canPurchase{},canCheck{},canInstall{},reminder{};
    bool working{},purchaseFailed{};
    Access access{Access::Unknown};
    Activation activation{Activation::Idle};
    Update update{Update::Manual};
    Version installed{},latest{};

    // These are trusted build/service capabilities, never preferences.
    // A preview may exercise a local file picker, never a sales prompt.
    constexpr bool enabled() const noexcept {return platformApproved && signedLicensing && !preview;}
    constexpr bool visible() const noexcept {return preview || enabled() || canCheck;}
    constexpr bool owned() const noexcept {return access==Access::Existing || access==Access::ProForever;}
    constexpr bool windowsAllowed() const noexcept {return !enabled() || owned();}
    constexpr bool offer() const noexcept {
        return enabled() && canPurchase && access==Access::Free && activation==Activation::Idle;
    }
    // The host rechecks the current state before handling every request.
    // Only a verified key from the host, or existing access, grants Pro.
    constexpr bool allows(Action action) const noexcept {
        if(working && action!=Action::Dismiss && action!=Action::Details)return false;
        switch(action) {
        case Action::CheckUpdate:
            return canCheck && update!=Update::Checking && update!=Update::Scheduled && update!=Update::Unconfirmed;
        case Action::InstallOnExit:
            return visible() && canInstall && update==Update::Available && latest.newerThan(installed);
        case Action::Activate:
            return (preview || enabled()) && canActivate && !owned() && activation!=Activation::Checking;
        case Action::Purchase:return offer();
        case Action::Dismiss:case Action::Details:return offer() && reminder;
        default:return false;
        }
    }
};

// Producer thread only. Store just elapsed(), in milliseconds. Never save
// a wall-clock timestamp, a per-session history or the user's input.
class PlayClock {
    uint64_t elapsed_{},last_{},shownAt_{};
    bool counting_{},showing_{};
public:
    static constexpr uint64_t interval=10ull*60*60*1000;
    static constexpr uint64_t timeout=15000;
    static constexpr uint64_t maxGap=1000;
    void restore(uint64_t ms) noexcept {
        *this={};
        if(ms<=interval)elapsed_=ms;
    }
    uint64_t elapsed() const noexcept {return elapsed_;}
    // Both ends of an interval must be live gameplay. A sleep, long hitch,
    // lost headset or backwards clock cannot advance the counter.
    // Combat counts as play, but the offer waits for a quiet moment.
    bool sample(uint64_t now,const View& v,bool activePlay,bool safeToShow) noexcept {
        const bool count=activePlay && v.offer();
        const bool continuous=count && counting_ && now>=last_ && now-last_<=maxGap;
        if(continuous)elapsed_=std::min(interval,elapsed_+(now-last_));
        last_=now;
        counting_=count;
        if(v.owned())elapsed_=0;
        if(!count || !safeToShow || !continuous || now-shownAt_>=timeout)showing_=false;
        if(count && safeToShow && elapsed_==interval) {
            // Consume once on presentation, even if the player ignores it
            // or combat interrupts it. Never queue a backlog of prompts.
            elapsed_=0;
            shownAt_=now;
            showing_=true;
        }
        return showing_;
    }
    void handle(Action action) noexcept {
        if(showing_ && (action==Action::Dismiss || action==Action::Details))showing_=false;
    }
};
} // namespace vr::pro
