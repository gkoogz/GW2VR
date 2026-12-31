#pragma once
#include "HudFrame.h"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <mutex>

namespace vr {
// The game closes a context menu on a press anywhere outside it, and the
// headset starts a camera drag with exactly such a press. Compare how much
// of the area around the hand the interface covers before and after a
// right click. The shortcut's actual action rows can also prove it open
// above an already opaque window. No text or colour is inspected.
struct PopupChange {
    // Smallest menu worth protecting, in 4 x 4 pixel cells. A highlighted
    // name or a pressed button stays below it.
    static constexpr unsigned menu=160;
    unsigned before{},added{},changed{};
    bool valid{};
    static bool window(uint8_t c) noexcept {return (c&0x40)!=0;}
    static bool ink(uint8_t c) noexcept {return window(c) || (c&31)>=8;}
    static bool shortcut(const HudFrame& f,float u,float v) noexcept {
        if(f.modal || !f.width || !f.height || !(u>=0 && u<1 && v>=0 && v<1) ||
           f.relief.count>HudRelief::limit)return false;
        const float x=f.width*u,y=f.height*v;
        // The game can flip either corner near an edge. The caller keeps
        // the game-facing press location rather than the moving ray.
        const float margin=std::clamp(.012f*std::min(f.width,f.height),8.f,32.f);
        for(unsigned i=0;i<f.relief.count;++i){
            const auto& a=f.relief.regions[i];
            if(a.shortcut && a.rise>0 && a.l<a.r && a.t<a.b && a.r<=f.width && a.b<=f.height &&
               x>=a.l-margin && x<a.r+margin && y>=a.t-margin && y<a.b+margin)return true;
        }
        return false;
    }
    static PopupChange compare(const HudFrame& a,const HudFrame& b,float u,float v) noexcept {
        PopupChange out{};
        const unsigned w=(a.width+3)/4,h=(a.height+3)/4;
        if(!w || !h || a.width!=b.width || a.height!=b.height || a.generation!=b.generation ||
           a.coverage.size()!=size_t(w)*h || b.coverage.size()!=a.coverage.size() ||
           !(u>=0 && u<1 && v>=0 && v<1))return out;
        const int x=int(u*w),y=int(v*h),rx=int(w)/8,ry=int(h)*7/40;
        for(int j=std::max(0,y-ry);j<std::min(int(h),y+ry+1);++j)
            for(int i=std::max(0,x-rx);i<std::min(int(w),x+rx+1);++i) {
                const auto p=a.coverage[size_t(j)*w+i],q=b.coverage[size_t(j)*w+i];
                out.before+=window(p);
                out.added+=window(q) && !window(p);
                out.changed+=ink(p)!=ink(q);
            }
        out.valid=true;
        return out;
    }
    // A click between two letters of a name is still a click on the chat.
    static bool nearInterface(const HudFrame& f,float u,float v) noexcept {
        const int w=int((f.width+3)/4),h=int((f.height+3)/4);
        if(w<=0 || h<=0 || f.coverage.size()!=size_t(w)*h || !(u>=0 && u<1 && v>=0 && v<1))return false;
        const int x=int(u*w),y=int(v*h);
        for(int j=std::max(0,y-3);j<std::min(h,y+4);++j)
            for(int i=std::max(0,x-3);i<std::min(w,x+4);++i)
                if(ink(f.coverage[size_t(j)*w+i]))return true;
        return false;
    }
};

// Armed by a delivered right click, asked by the head camera before it
// presses. The mutex is held for microseconds on the game's own threads.
class PopupGuard {
    mutable std::mutex lock_;
    std::shared_ptr<const HudFrame> before_;
    float u_{},v_{};
    uint64_t since_{},end_{},sequence_{},visibleAt_{};
    unsigned absent_{};
    bool pressed_{};
    unsigned peak_{};
    bool open_{},unsure_{},looked_{};
    uint64_t unconfirmedMs_{};
    std::atomic<bool> live_{};
    double capture_{}; // Steady clock. HudExtract can reset its sequence without a new map.
    std::atomic<bool> revisit_{true};
    // Only the render thread consumes the first two usable pictures after
    // entry. A missing transform in either one must not decide the other.
    uint64_t visited_{},first_{};
    double firstTime_{};
    unsigned seen_{};
    static bool newer(const HudFrame& f,uint64_t seq,double time) noexcept {
        return f.capturedSeconds>0 && time>0 ? f.capturedSeconds>time : f.sequence>seq;
    }
    void finish() noexcept {live_=false;before_.reset();}
public:
    static constexpr uint64_t opening=450; // click, menu and its picture
    static constexpr uint64_t unknown=4000;
    static constexpr uint64_t longest=15000;
    std::atomic<unsigned> armed{},opened{},closed{},paused{},inherited{};
    void clear() noexcept {
        if(!live_)return;
        std::lock_guard hold(lock_);finish();
    }
    void leave() noexcept {
        clear();
        revisit_=true;
    }
    void arm(std::shared_ptr<const HudFrame> before,float u,float v,uint64_t now,bool theater=false) noexcept {
        std::lock_guard hold(lock_);
        // On an orbiting screen a blocked camera also stops the view.
        // Allow the popup time to paint plus one stale capture interval.
        // Positive row or new-area evidence still keeps the full guard.
        unconfirmedMs_=theater?opening+250:unknown;
        before_=std::move(before);u_=u;v_=v;since_=now;end_=now+longest;peak_=0;
        sequence_=before_?before_->sequence:0;
        capture_=before_?before_->capturedSeconds:0.;
        visibleAt_=0;absent_=0;pressed_=false;
        // Over a bag, missing row proof leaves coverage undecidable.
        const auto still=before_?PopupChange::compare(*before_,*before_,u,v):PopupChange{};
        unsure_=!still.valid || still.before>=PopupChange::menu;
        open_=looked_=false;
        live_=true;++armed;
    }
    void update(const std::shared_ptr<const HudFrame>& hud,uint64_t now) noexcept {
        if(!live_ || !hud)return;
        std::lock_guard hold(lock_);
        if(!live_)return;
        if(!before_){
            // The tap arrived before the first HUD. Only a fresh anchored
            // row can bridge that gap. There is no coverage baseline.
            if(pressed_ || !hud->time || hud->time<since_ || hud->time>now ||
               now-hud->time>=opening || !PopupChange::shortcut(*hud,u_,v_))return;
            before_=hud;
        }
        if(hud->generation!=before_->generation) {finish();return;}
        if(!newer(*hud,sequence_,capture_))return;
        sequence_=hud->sequence;capture_=hud->capturedSeconds;
        // Repeated presentation is not a new sighting. A physical press
        // must always win, even if a delayed picture still shows the menu.
        if(hud->time>=since_ && hud->time<=now && now-hud->time<opening &&
           hud->time>=visibleAt_ && PopupChange::shortcut(*hud,u_,v_)) {
            if(!open_)++opened;
            open_=true;visibleAt_=hud->time;absent_=0;
            if(!pressed_)end_=visibleAt_+opening;
            return;
        }
        if(visibleAt_){
            // One missing matrix or a fast highlight transition is weak
            // evidence. Stop promptly on two absent pictures at least
            // 120 ms after the last positive sample, or stale input.
            if(hud->time>visibleAt_ && hud->time<=now && ++absent_>=2 &&
               hud->time-visibleAt_>=120){++closed;finish();}
            return;
        }
        const auto change=PopupChange::compare(*before_,*hud,u_,v_);
        if(!change.valid) {unsure_=true;return;}
        if(change.added>=PopupChange::menu) {
            if(!open_)++opened;
            open_=true;
            peak_=std::max(peak_,change.added);
        } else if(open_) {
            if(change.added*4<peak_) {++closed;finish();}
            return;
        } else if(change.changed>=PopupChange::menu)unsure_=true;
        // Captured late enough to have shown a menu.
        if(hud->time>=since_+150 && hud->time<=now)looked_=true;
    }
    void observe(const std::shared_ptr<const HudFrame>& hud,uint64_t now) noexcept {
        // The first available HUD after entering the game can already contain
        // a native action menu. No click necessarily passed through us.
        // Adopt only positive row evidence. Do not delay a clear picture
        // to wait for the next, or let a renderer polling twice count twice.
        if(!hud || !hud->generation || !hud->sequence || !hud->time ||
           hud->time>now || now-hud->time>=opening)return;
        if((revisit_.load() && revisit_.exchange(false)) || visited_!=hud->generation){
            visited_=hud->generation;seen_=0;
        }
        update(hud,now);
        if(seen_>=2 || (seen_ && !newer(*hud,first_,firstTime_)))return;
        ++seen_;first_=hud->sequence;firstTime_=hud->capturedSeconds;
        if(live_){seen_=2;return;}
        if(hud->modal || !hud->width || !hud->height ||
           hud->relief.count>HudRelief::limit)return;
        for(unsigned i=0;i<hud->relief.count;++i){
            const auto& a=hud->relief.regions[i];
            if(!a.shortcut || !(a.rise>0) || a.l>=a.r || a.t>=a.b ||
               a.r>hud->width || a.b>hud->height)continue;
            std::lock_guard hold(lock_);
            if(live_)return; // A physical tap got here first.
            before_=hud;
            u_=.5f*(float(a.l)+float(a.r))/float(hud->width);
            v_=.5f*(float(a.t)+float(a.b))/float(hud->height);
            since_=visibleAt_=hud->time;
            end_=visibleAt_+opening;sequence_=hud->sequence;
            peak_=absent_=0;pressed_=unsure_=looked_=false;
            capture_=hud->capturedSeconds;seen_=2;
            open_=true;live_=true;++inherited;++opened;
            return;
        }
    }
    // The player's own press reaches the menu first, then the game.
    void press(uint64_t now) noexcept {
        if(!live_)return;
        std::lock_guard hold(lock_);
        if(!live_)return;
        pressed_=true;
        end_=std::min(end_,now+250);
    }
    bool blocks(uint64_t now,bool countFrame=true) noexcept {
        if(!live_)return false;
        std::lock_guard hold(lock_);
        if(!live_)return false;
        const auto age=now>=since_?now-since_:0;
        const bool on=now<end_ && (open_ || age<opening || (age<unconfirmedMs_ && (unsure_ || !looked_)));
        if(!on)finish();
        else if(countFrame)++paused;
        return on;
    }
};
} // namespace vr
