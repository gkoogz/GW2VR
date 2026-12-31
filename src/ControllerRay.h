#pragma once
#include <windows.h>
#include "HandRay.h"
#include <atomic>
#include <mutex>

namespace vr {
// The XR worker produces one observation per submitted pair. The game
// thread consumes on its own window, in order with physical input. The
// wake contains only a serial. A window message can never supply a point
// or invent a press. Coalesce motion, never an edge or the hand it used.
class ControllerRay {
    static constexpr unsigned capacity=12;
    mutable std::mutex mutex_;
    HWND window_{};
    UINT message_{};
    HandContact queue_[capacity]{};
    unsigned count_{};
    uint64_t serial_{},posted_{};
    bool cancel_{},pressed_{},blocked_{},defer_{};
    std::atomic<uint64_t> mouse_{};
    std::atomic<bool> active_{};
    void signal() noexcept {
        if(!window_ || !message_ || defer_ || posted_ || !(count_ || cancel_))return;
        const auto id=++serial_;
        if(PostMessageW(window_,message_,wake,LPARAM(id)))posted_=id;
    }
    void clear() noexcept {
        cancel_|=active_.exchange(false);
        count_=0;pressed_=false;blocked_=defer_=false;
    }
public:
    static constexpr WPARAM wake=~WPARAM(5);
    struct Item {HandContact at{};bool release{};};
    // Position accepted on the game thread. Read-only on the XR worker.
    std::atomic<HandContact> displayed{};
    std::atomic<bool> available{},gameButton{};
    std::atomic<HWND> sheetHand{}; // keep a relative hand through a mouse takeover
    uint64_t mouse() const noexcept {return mouse_.load();}
    bool active() const noexcept {return active_.load();}
    void connect(HWND w,UINT message,bool reset=false) noexcept {
        std::lock_guard lock(mutex_);
        if(reset || window_!=w || message_!=message) {
            clear();cancel_=false;posted_=0;
            displayed=HandContact{};sheetHand=nullptr;
            ++mouse_;window_=w;message_=message;
        }
        defer_=false;
        signal(); // also retries a full Windows queue on the next game frame
    }
    void physical() noexcept {
        ++mouse_;
        if(!active())return;
        std::lock_guard lock(mutex_);
        clear();signal();
    }
    void send(HandContact next) noexcept {
        if(!next && !active())return;
        std::lock_guard lock(mutex_);
        if(!window_ || !message_)return;
        if(!next || next.mouse!=mouse()) {clear();signal();return;}
        if(blocked_ && next.down)return;
        blocked_=false;
        if(count_==capacity) {
            clear();blocked_=true;++mouse_;signal();return;
        }
        const bool edge=next.down!=pressed_;
        if(count_ && !edge && queue_[count_-1].side==next.side &&
           (!next.down || (count_>=2 && queue_[count_-2].down))) {
            queue_[count_-1]=next;
        } else queue_[count_++]=next;
        active_=true;pressed_=next.down;
        signal();
    }
    void resume() noexcept {
        std::lock_guard lock(mutex_);
        signal();
    }
    // A changed hover, an outgoing camera drag or the first ImGui frame
    // may precede a click. Hold its original coordinate, bounded by age.
    void retry(const HandContact& at,bool nextFrame) noexcept {
        std::lock_guard lock(mutex_);
        if(!active() || at.mouse!=mouse())return;
        if(count_==capacity){clear();++mouse_;signal();return;}
        for(unsigned i=count_;i>0;--i)queue_[i]=queue_[i-1];
        ++count_;queue_[0]=at;defer_=nextFrame;
        signal();
    }
    bool take(HWND w,LPARAM id,Item& out) noexcept {
        std::lock_guard lock(mutex_);
        if(!w || w!=window_ || !posted_ || posted_!=uint64_t(id))return false;
        posted_=0;
        if(cancel_) {cancel_=false;out={{},true};signal();return true;}
        if(!count_)return false;
        out={queue_[0],false};
        for(unsigned i=1;i<count_;++i)queue_[i-1]=queue_[i];
        --count_;
        return true;
    }
};
inline ControllerRay controllers;
}
