// The exact "GPU has finished" signal on its own. Software by default. The
// hardware run only copies a few small textures on this PC's own adapter.
#include "CompletionSignal.h"
#include "TestDevice.h"
#include <cmath>

namespace {
using Microsoft::WRL::ComPtr;
void expect(bool ok,const char* what) {if(!ok) throw std::runtime_error(what);}
struct Work {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> source,staging;
    ComPtr<ID3D11Query> query;
    explicit Work(bool warp) {
        if(!vr::test::create(warp,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,&device,&ctx)) return;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=256;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.BindFlags=D3D11_BIND_RENDER_TARGET;
        expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&source)),"source");
        d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&staging)),"staging");
        D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        expect(SUCCEEDED(device->CreateQuery(&q,&query)),"query");
    }
    void submit(vr::CompletionSignal& signal,bool expected=true) {
        ctx->CopyResource(staging.Get(),source.Get());
        ctx->End(query.Get());
        expect(signal.arm(ctx.Get())==expected,"Signal could not be armed");
        ctx->Flush();
    }
    static bool wait(vr::CompletionSignal& signal,double ms=2000) {
        const auto start=GetTickCount64();
        while(!signal.ready()) {
            if(double(GetTickCount64()-start)>ms) return false;
            SwitchToThread();
        }
        return true;
    }
};
double now() {return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();}
}
int main(int argc,char** argv) try {
    const bool hardware=argc==2 && !std::strcmp(argv[1],"--hardware");
    Work w(!hardware);
    if(!w.device || (hardware && !vr::test::hardware(w.device.Get()))) return 77;
    vr::CompletionSignal signal;
    expect(!signal.ready() && !signal.armed() && signal.doneAt()==0,"Ready before anything was sent");
    unsigned queries=0,maps=0;
    for(unsigned i=0;i<40;++i) {
        const auto sent=now();
        w.submit(signal);
        expect(w.wait(signal),"Signal never arrived");
        const auto at=signal.doneAt();
        expect(at>=sent && at<=now(),"Completion time outside the submission");
        // The signal follows the query and the copies, so both must be done.
        queries+=w.ctx->GetData(w.query.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK;
        D3D11_MAPPED_SUBRESOURCE m{};
        const auto hr=w.ctx->Map(w.staging.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
        if(hr==S_OK) {++maps;w.ctx->Unmap(w.staging.Get(),0);}
        signal.forget();
        expect(!signal.ready(),"A retired capture stayed ready");
    }
    std::printf("Query ready %u of 40, staging memory ready %u of 40.\n",queries,maps);
    expect(queries==40,"The signal ran ahead of the query");
    expect(maps>=38,"Copies were still busy after the signal");
    // Cancel and start again quickly. An old completion may never announce
    // the newer capture. Slots can run out, which only means polling instead.
    unsigned skipped=0;
    for(unsigned i=0;i<200;++i) {
        w.ctx->CopyResource(w.staging.Get(),w.source.Get());
        if(!signal.arm(w.ctx.Get())) ++skipped;
        if(i%3) w.ctx->Flush();
        signal.forget();
        expect(!signal.ready(),"Cancelled capture announced");
    }
    w.ctx->Flush();
    Sleep(30);
    // Everything older has fired by now. A capture that was not submitted
    // yet cannot be complete, whatever happened before it.
    w.submit(signal);
    expect(w.wait(signal),"No signal after 200 cancelled captures");
    signal.forget();
    std::printf("200 quick cancels, %u without a free event.\n",skipped);
    // Tear down with a signal still in flight, then use it again.
    DWORD before{},after{};
    signal.close();
    GetProcessHandleCount(GetCurrentProcess(),&before);
    for(unsigned i=0;i<20;++i) {
        w.submit(signal);
        signal.reset();
        expect(!signal.ready() && !signal.armed(),"Closed signal still answers");
    }
    GetProcessHandleCount(GetCurrentProcess(),&after);
    std::printf("Handles before %lu, after 20 restarts %lu.\n",before,after);
    expect(after<=before+6,"Restarting the signal leaks handles");
    // A second device replaces the first without mixing their fences.
    Work other(true);
    w.submit(signal);
    other.submit(signal);
    expect(other.wait(signal),"No signal on a new device");
    signal.reset();
    // No fence support. The caller keeps its ordinary query.
    vr::CompletionSignal::refuse=true;
    w.submit(signal,false);
    expect(!signal.ready() && !signal.armed(),"Refused signal claims to work");
    vr::CompletionSignal::refuse=false;
    w.submit(signal,false);          // one failure is final for this device session
    signal.reset();
    w.submit(signal);
    expect(w.wait(signal),"No recovery after a reset");
    std::puts("PASS: exact completion, stale signals, restarts, a second device and no driver support.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
