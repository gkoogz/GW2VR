#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <utility>

namespace vr {
// One headset producer, one scene consumer. New poses replace pending
// poses. A recenter or loss of projection invalidates earlier poses, but
// an in-progress stereo pair keeps its own request until the next take().
// Only the slot indices and commands move under the packet publisher's
// lock, so there is no per-refresh shared_ptr allocation or destruction
// of settings under that lock.
template<class Request>
class WorldInbox {
    std::mutex& lock_;
    std::condition_variable& wake_;
    Request slots_[3]{};
    unsigned writing_=0,pending_=1,reading_=2;
    bool posted_{};
    std::atomic<bool> stopping_{};
    uint64_t serial_{};
public:
    struct Commands {bool recenter{},missing{},screen{},lock{};uint64_t serial{};};
    WorldInbox(std::mutex& lock,std::condition_variable& wake):lock_(lock),wake_(wake) {}

    void post(Request&& request) {
        slots_[writing_]=std::move(request);
        {
            std::lock_guard guard(lock_);
            std::swap(writing_,pending_);
            posted_=true;
        }
        wake_.notify_all();
    }
    void recenter() {
        {
            std::lock_guard guard(lock_);
            posted_=false;
            commands_.recenter=true;
        }
        wake_.notify_all();
    }
    uint64_t missingProjection(bool screen,bool heading) {
        uint64_t serial;
        {
            std::lock_guard guard(lock_);
            posted_=false;
            commands_.missing=true;commands_.screen=screen;commands_.lock=heading;
            serial=++serial_;
        }
        wake_.notify_all();
        return serial;
    }
    void stop() {
        {
            std::lock_guard guard(lock_);
            stopping_=true;
        }
        wake_.notify_all();
    }
    bool stopping() const noexcept {return stopping_;}
    const Request& take(Commands& commands) {
        bool clear=false;
        {
            std::lock_guard guard(lock_);
            // A post after the last command belongs to the new room. In
            // its absence, even the reader's previous pose is obsolete.
            // Never issue it under the new projection serial on a retry.
            if(std::exchange(posted_,false))std::swap(reading_,pending_);
            else clear=commands_.recenter || commands_.missing;
            commands=std::exchange(commands_,{});
            commands.serial=serial_;
        }
        if(clear)slots_[reading_]=Request{};
        return slots_[reading_];
    }
    // Consumer only, while holding lock_ immediately before waiting.
    bool pendingLocked() const noexcept {
        return posted_ || commands_.recenter || commands_.missing || stopping_;
    }
    // A new pose, packet or command will wake an idle worker directly.
    // Keep a watchdog for device loss and state outside this inbox.
    static double napMs(bool gpu,bool retiring,bool needPair,double untilPair) noexcept {
        if(gpu || retiring)return 1.;
        return needPair?std::clamp(untilPair,1.,4.):50.;
    }
private:
    Commands commands_{};
};
}
