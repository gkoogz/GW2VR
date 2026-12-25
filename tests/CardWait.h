#pragma once
// Test rig only. "flag card-wait 1": the simulated runtime takes a pair only
// when the card has finished the pair BEFORE it, as the owner's does. His own
// frame lists of 25 December (28704 pictures) show it: a pair counts as
// submitted 0.1 ms (median) after the card finished the last one, and his
// xrEndFrame blocks for about 12 ms until then. The simulated one blocks for
// none. A model, not a copy: compare the rates with the owner's log before use.
#ifdef GW2VR_RIG
#include "../src/LiveSwitch.h"
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <utility>

namespace vr {
namespace switches {
inline LiveSwitch cardWait{"card-wait"};
inline const bool cardWaitStartsOff=LiveSwitch::set("card-wait",false);
}
class CardWait {
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11Query> done_[2];
    unsigned next_{};
    bool asked_{};
public:
    static constexpr ULONGLONG most=250; // a lost device must not hold the headset thread
    void pair(ID3D11Device* device) noexcept {
        if(!device || !switches::cardWait.on()) {asked_=false;return;}
        if(device_.Get()!=device) {
            asked_=false;device_=device;
            const D3D11_QUERY_DESC d{D3D11_QUERY_EVENT,0};
            for(auto& q:done_) {q.Reset();if(FAILED(device->CreateQuery(&d,&q))) q.Reset();}
        }
        if(!done_[0] || !done_[1]) return;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> c;
        device->GetImmediateContext(&c);
        auto* const before=done_[next_^1].Get();
        c->End(done_[next_].Get());c->Flush();
        next_^=1;
        if(!std::exchange(asked_,true)) return;
        const auto until=GetTickCount64()+most;
        BOOL ready=FALSE;
        while(c->GetData(before,&ready,sizeof ready,D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_FALSE && GetTickCount64()<until) Sleep(0);
    }
};
} // namespace vr
#endif
