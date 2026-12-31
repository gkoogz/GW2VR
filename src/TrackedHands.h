#pragma once
#include "ControllerActions.h"
#include "ControllerPointer.h"

namespace vr {
// One local input sample at the predicted display time. Construct in the
// same recentered frame as the displayed panel, after choosing the actual
// map, loading, Depth or True VR surface. Never use the adjusted game pose.
class TrackedHands {
    HandRay hands_[2]{};
    HandChoice choice_;
    HandContact next_{},seen_{},worldHand_{};
    uint64_t surface_{};
    bool sampled_{};
public:
    void begin() noexcept {sampled_=false;next_=seen_=worldHand_={};surface_=0;}
    PointerRig world(PointerRig rig,uint64_t now) noexcept {
        surface_=rig.handSurface;
        worldHand_=controllers.accepted(now,surface_);
        if(worldHand_ && !rig.fromHand(worldHand_.ray.from))worldHand_={};
        return rig;
    }
    uint64_t worldSurface(unsigned mode) const noexcept {
        return surface_?surface_:handSurface(mode,1);
    }
    template<class Anchor>
    void sample(const HandAims& poses,const Anchor& anchor,const Settings& settings) noexcept {
        for(int i=0;i<2;++i) {
            const auto& hand=poses.hands[i];
            hands_[i]={};
            if(!hand.tracked)continue;
            XrView v{XR_TYPE_VIEW};v.pose=hand.pose;
            const auto relative=anchor.relative(v,settings);
            const float m=settings.worldScale;
            const auto* p=relative.position;
            hands_[i]=HandRay::from(relative.orientation,{p[0]*m,p[1]*m,-p[2]*m},hand.button,hand.down);
        }
        sampled_=true;
    }
    void meet(const HudPlacement& display,uint64_t surface,uint64_t now) noexcept {
        if(!sampled_)return;
        const auto mouse=controllers.mouse();
        next_=choice_.choose(hands_,pane::Pane::hud(display),surface,now,mouse);
        const auto owner=surface==surface_?worldHand_:controllers.accepted(now,surface);
        // Use the pose matching the accepted game pixel. The pending
        // hand can move while a trigger is still over its pressed target.
        if(next_ && owner.side==next_.side && owner.mouse==mouse)seen_=owner;
    }
    void skip() noexcept {next_=seen_={};choice_.reset();}
    void finish(bool submitted) noexcept {
        if(!sampled_ || !submitted)skip();
        const bool live=sampled_ && submitted;
        controllers.available=live && (hands_[0].tracked || hands_[1].tracked);
        controllers.triggerHands=live ? unsigned(hands_[0].button)+2u*unsigned(hands_[1].button):0u;
        controllers.send(next_);
    }
    void close() noexcept {begin();finish(false);}
    const HandContact& aimed() const noexcept {return next_;}
    const HandContact& visible() const noexcept {return seen_;}
    void paint(HudPlacement::Point& emitter,const Eye& left,const Eye& right,float scale) const noexcept {
        if(!seen_)return;
        const auto head=pane::View::from(left,right,scale,1000);
        if(head.valid())emitter=seen_.emitter(head);
    }
};
}
