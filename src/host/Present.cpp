// Draws on the finished picture just before the game shows it. Only Present
// and Present1 are hooked. The host keeps no reference to a back buffer
// between frames, so ResizeBuffers needs no hook of its own.
#include "Host.h"
#include "Hooks.h"
#include "Log.h"
#ifdef GW2VR_TEST_POST_COST
#include "../../tests/PostCost.h"
#endif
#include <dxgi1_2.h>
#include <wrl/client.h>
namespace gw2vr::host {
namespace {
using Present=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*,UINT,UINT);
using Present1=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*,UINT,UINT,const DXGI_PRESENT_PARAMETERS*);
Present original{};
Present1 original1{};
thread_local bool inside=false; // Windows may call one from within the other
struct Inside { Inside(){inside=true;} ~Inside(){inside=false;} };

HRESULT STDMETHODCALLTYPE present(IDXGISwapChain* swap,UINT sync,UINT flags) {
    if(inside) return original(swap,sync,flags);
    const Inside scope;
    beforePresent(swap,flags);
#ifdef GW2VR_TEST_POST_COST
    vr::PostCost::Scope presentCost(vr::PostCost::Present);
#endif
    const HRESULT hr=original(swap,sync,flags);
#ifdef GW2VR_TEST_POST_COST
    presentCost.finish();
#endif
    afterPresent(swap,hr);
    return hr;
}
HRESULT STDMETHODCALLTYPE present1(IDXGISwapChain1* swap,UINT sync,UINT flags,const DXGI_PRESENT_PARAMETERS* p) {
    if(inside) return original1(swap,sync,flags,p);
    const Inside scope;
    beforePresent(swap,flags);
#ifdef GW2VR_TEST_POST_COST
    vr::PostCost::Scope presentCost(vr::PostCost::Present);
#endif
    const HRESULT hr=original1(swap,sync,flags,p);
#ifdef GW2VR_TEST_POST_COST
    presentCost.finish();
#endif
    afterPresent(swap,hr);
    return hr;
}
bool attach(void* method,void* ours,void** before) {
    if(hooks::create(method,ours,before)!=MH_OK) return false;
    if(hooks::enable(method)==MH_OK) return true;
    hooks::remove(method);
    *before=nullptr;
    return false;
}
}
// These hooks stay for the life of the process. Taking them out could undo a
// hook that someone else placed on top.
bool hookPresent(IDXGISwapChain* swap) noexcept {
    if(original) return true;
    if(!attach((*reinterpret_cast<void***>(swap))[8],reinterpret_cast<void*>(&present),reinterpret_cast<void**>(&original))) return false;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> one;
    if(SUCCEEDED(swap->QueryInterface(IID_PPV_ARGS(&one))) &&
       !attach((*reinterpret_cast<void***>(one.Get()))[22],reinterpret_cast<void*>(&present1),reinterpret_cast<void**>(&original1)))
        log::line(LOGL_WARNING,"Present1 could not be hooked.");
    return true;
}
}
