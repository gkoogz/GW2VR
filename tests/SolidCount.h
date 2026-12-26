#pragma once
// Test rig only: how often is a pixel of the eye painted over by the solid
// world, and how much geometry goes in? One left eye in about two seconds gets
// a count around its solid pass. The answer is asked for later, never waited
// for. Decides whether drawing near things first can save anything.
#ifdef GW2VR_RIG
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdio>
#include <mutex>
#include <string>

namespace vr {
class SolidCount {
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11Query> work_,samples_;
    ULONGLONG last_{};
    double pixels_{},asked_{};
    bool open_{},pending_{};
    // The logger and renderer are on different threads. Only the totals
    // can outlive the eye renderer. Releasing a D3D query during CRT
    // process detach can call the display driver after it has shut down.
    struct Sum {unsigned n;double shaded,written,vertices,primitives,made;};
    inline static std::mutex lock_;
    inline static Sum sum_{};
    void collect(ID3D11DeviceContext* c) noexcept {
        D3D11_QUERY_DATA_PIPELINE_STATISTICS s{};UINT64 passed{};
        if(c->GetData(work_.Get(),&s,sizeof s,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK ||
           c->GetData(samples_.Get(),&passed,sizeof passed,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK) return;
        pending_=false;
        if(!(asked_>0)) return;
        std::lock_guard guard(lock_);
        ++sum_.n;sum_.shaded+=double(s.PSInvocations)/asked_;sum_.written+=double(passed)/asked_;
        sum_.vertices+=double(s.VSInvocations);sum_.primitives+=double(s.IAPrimitives);sum_.made+=double(s.CPrimitives);
    }
public:
    static constexpr ULONGLONG everyMs=2000;
    void begin(ID3D11DeviceContext* c,unsigned eye,unsigned w,unsigned h,ULONGLONG now=GetTickCount64()) noexcept {
        if(!c || eye || open_ || !w || !h) return;
        Microsoft::WRL::ComPtr<ID3D11Device> device;c->GetDevice(&device);
        if(device_!=device) {
            work_.Reset();samples_.Reset();pending_=false;last_=0;device_=device;
            const D3D11_QUERY_DESC a{D3D11_QUERY_PIPELINE_STATISTICS,0},b{D3D11_QUERY_OCCLUSION,0};
            if(FAILED(device->CreateQuery(&a,&work_)) || FAILED(device->CreateQuery(&b,&samples_))) {work_.Reset();samples_.Reset();}
        }
        if(!work_ || !samples_) return;
        if(pending_) {collect(c);if(pending_) return;}
        if(last_ && now-last_<everyMs) return;
        last_=now;pixels_=double(w)*h;open_=true;
        c->Begin(work_.Get());c->Begin(samples_.Get());
    }
    void end(ID3D11DeviceContext* c) noexcept {
        if(!open_) return;
        c->End(samples_.Get());c->End(work_.Get());
        asked_=pixels_;open_=false;pending_=true;
    }
    // For the log, on any thread. Empty if nothing was counted.
    static std::string report() {
        Sum s;
        {std::lock_guard guard(lock_);s=sum_;sum_={};}
        if(!s.n) return {};
        char line[320];
        std::snprintf(line,sizeof line,"Solid count. Left eyes %u. Pixel programs run per pixel of the eye %.2f, samples that passed the depth test %.2f. "
            "Thousand vertices %.0f, triangles sent %.0f, triangles left after clipping %.0f.",
            s.n,s.shaded/s.n,s.written/s.n,s.vertices/s.n/1000,s.primitives/s.n/1000,s.made/s.n/1000);
        return line;
    }
};
} // namespace vr
#endif
