// Exercise the diagnostic OpenXR path as linked, without the loader, a hardware
// adapter, a swapchain, a single draw or a running game.
#include "AuditRun.h"
#include "FakeXR.h"
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <d3d11.h>
#include "AuditPresent.h"
#include <wrl/client.h>
#include <openxr/openxr_platform.h>
#include <stdexcept>
#include <cstring>

using Microsoft::WRL::ComPtr;
using vr::audit::Run;
#define NEED(condition) do { if(!(condition)) throw std::runtime_error(#condition); } while (false)
#define XR_OK(call) NEED((call)==XR_SUCCESS)

int main() try {
    ComPtr<ID3D11Device> device;
    NEED(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,
        D3D11_CREATE_DEVICE_SINGLETHREADED,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,nullptr)));
    ComPtr<IDXGIDevice> dx;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc{};
    NEED(SUCCEEDED(device.As(&dx)) && SUCCEEDED(dx->GetAdapter(&adapter)) &&
         SUCCEEDED(adapter->GetDesc(&desc)));
    vr::audit::DisplayQueue queue;
    NEED(queue.init(device.Get()) && queue.available());
    for(unsigned i=0;i<12;++i) NEED(queue.available() && queue.released());
    NEED(queue.available(true) && queue.retired()==12 && queue.peak()<=2);
    queue.reset();
    NEED(!queue.released() && !queue.retired());
    fake::reset(desc.AdapterLuid);
    XrInstance instance{};
    const char* extension=XR_KHR_D3D11_ENABLE_EXTENSION_NAME;
    XrInstanceCreateInfo create{XR_TYPE_INSTANCE_CREATE_INFO};
    create.enabledExtensionCount=1;
    create.enabledExtensionNames=&extension;
    XR_OK(xrCreateInstance(&create,&instance));
    XrSystemGetInfo get{XR_TYPE_SYSTEM_GET_INFO};
    get.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XrSystemId id{};
    XR_OK(xrGetSystem(instance,&get,&id));
    PFN_xrVoidFunction raw{};
    XR_OK(xrGetInstanceProcAddr(instance,"xrGetD3D11GraphicsRequirementsKHR",&raw));
    PFN_xrGetD3D11GraphicsRequirementsKHR requirements{};
    std::memcpy(&requirements,&raw,sizeof requirements);
    XrGraphicsRequirementsD3D11KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
    XR_OK(requirements(instance,id,&req));
    XrGraphicsBindingD3D11KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};
    binding.device=device.Get();
    XrSessionCreateInfo info{XR_TYPE_SESSION_CREATE_INFO,&binding,0,id};
    XrSession session{};
    XR_OK(xrCreateSession(instance,&info,&session));
    auto event=[&](XrSessionState expected) {
        XrEventDataBuffer buffer{XR_TYPE_EVENT_DATA_BUFFER};
        XR_OK(xrPollEvent(instance,&buffer));
        NEED(buffer.type==XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED);
        NEED(reinterpret_cast<XrEventDataSessionStateChanged*>(&buffer)->state==expected);
    };
    event(XR_SESSION_STATE_READY);
    XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
    begin.primaryViewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    XR_OK(xrBeginSession(session,&begin));
    event(XR_SESSION_STATE_SYNCHRONIZED);
    event(XR_SESSION_STATE_VISIBLE);
    event(XR_SESSION_STATE_FOCUSED);
    const auto start=Run::Clock::now();
    constexpr int count=16;
    for(int i=0;i<count;++i) {
        XrFrameState frame{XR_TYPE_FRAME_STATE};
        XR_OK(xrWaitFrame(session,nullptr,&frame));
        NEED(frame.predictedDisplayPeriod==Run::interval.count());
        XR_OK(xrBeginFrame(session,nullptr));
        if(i==count-1) fake::finishAudit();
        XrEventDataBuffer buffer{XR_TYPE_EVENT_DATA_BUFFER};
        NEED(xrPollEvent(instance,&buffer)==XR_EVENT_UNAVAILABLE);
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
        end.displayTime=frame.predictedDisplayTime;
        end.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        XR_OK(xrEndFrame(session,&end));
    }
    NEED(Run::Clock::now()-start>=Run::interval*(count-1));
    NEED(fake::frames()==count && fake::emptyFrames()==count);
    event(XR_SESSION_STATE_STOPPING);
    XR_OK(xrEndSession(session));
    event(XR_SESSION_STATE_EXITING);
    XR_OK(xrDestroySession(session));
    XR_OK(xrDestroyInstance(instance));
    NEED(fake::valid() && fake::clean());
    std::puts("PASS: 16 empty frames paced at <=30 Hz. Last frame retired, then STOPPING and EXITING.");
    return 0;
} catch(const std::exception& error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
