#pragma once
#include "CardTime.h"

namespace vr {
// How long the card works on a picture of the game, one total, also outside the
// test rig: for telling whether the game or a hold-up fills the time that is not
// ours. From the first shadow map to the end of the game's interface. What the
// game draws before its shadows and what overlays draw after its interface is
// not in it, our own copies for a new world are.
// It only looks at what is bound, for the first few draws of a picture, and
// stamps twice. Never between interface draws. Never waits.
class GamePicture {
    CardStamps stamps_{false};
    unsigned looked_{};
    bool wanted_{};
public:
    static constexpr unsigned most=64; // the shadows came second in the pictures that were written down
    // After the last draw of a picture. wanted: the next one is part of play.
    void next(bool wanted) noexcept {
        stamps_.end(); // nothing, if none was begun
#ifdef GW2VR_TEST_COPY_TIME
        audit::copyFrame={};
        audit::copyFrame.twice=wanted && audit::copyTimeline.twice();
#endif
        if(wanted_ && looked_>=most) cardLedger.miss();
        looked_=0;
        wanted_=wanted && switches::cardTime.on();
    }
    // Before each draw of the game on its own context.
    void draw(ID3D11DeviceContext* c) noexcept {
#ifdef GW2VR_TEST_COPY_TIME
        audit::copyTimeline.release.admit(audit::copyFrame,[]{return CardStamps::now();},[&]{c->Flush();});
#endif
        if(!wanted_ || looked_>=most) return;
        ++looked_;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rt;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView> z;
        c->OMGetRenderTargets(1,&rt,&z);
        if(rt || !z) return;
        stamps_.begin(c);
        wanted_=false;
    }
    void reset() noexcept {stamps_.reset();looked_=0;wanted_=false;}
};
} // namespace vr
