// A private runtime for the standalone child process. No registration,
// hardware, or game. The player DLL links the real OpenXR loader.
#include "FakeXR.h"
#include <openxr/openxr.h>
#include <openxr/openxr_loader_negotiation.h>
#include <cstring>

namespace {
XrResult XRAPI_CALL lookup(XrInstance instance,const char* name,PFN_xrVoidFunction* out) {
    if(!name || !out)return XR_ERROR_VALIDATION_FAILURE;
    *out=nullptr;
#define ENTRY(f) if(!std::strcmp(name,#f)) {const auto address=&f; \
    static_assert(sizeof(address)==sizeof(*out));std::memcpy(out,&address,sizeof(address));return XR_SUCCESS;}
    ENTRY(xrEnumerateInstanceExtensionProperties)
    ENTRY(xrCreateInstance)
    if(!std::strcmp(name,"xrGetInstanceProcAddr")) {*out=reinterpret_cast<PFN_xrVoidFunction>(lookup);return XR_SUCCESS;}
    if(!instance)return XR_ERROR_FUNCTION_UNSUPPORTED;
    ENTRY(xrDestroyInstance)
    ENTRY(xrGetInstanceProperties)
    ENTRY(xrGetSystem)
    ENTRY(xrGetSystemProperties)
    ENTRY(xrEnumerateEnvironmentBlendModes)
    ENTRY(xrEnumerateViewConfigurationViews)
    ENTRY(xrCreateSession)
    ENTRY(xrDestroySession)
    ENTRY(xrBeginSession)
    ENTRY(xrRequestExitSession)
    ENTRY(xrEndSession)
    ENTRY(xrPollEvent)
    ENTRY(xrCreateReferenceSpace)
    ENTRY(xrDestroySpace)
    ENTRY(xrLocateSpace)
    ENTRY(xrLocateViews)
    ENTRY(xrEnumerateSwapchainFormats)
    ENTRY(xrCreateSwapchain)
    ENTRY(xrDestroySwapchain)
    ENTRY(xrEnumerateSwapchainImages)
    ENTRY(xrAcquireSwapchainImage)
    ENTRY(xrWaitSwapchainImage)
    ENTRY(xrReleaseSwapchainImage)
    ENTRY(xrWaitFrame)
    ENTRY(xrBeginFrame)
    ENTRY(xrEndFrame)
    ENTRY(xrResultToString)
#undef ENTRY
    return xrGetInstanceProcAddr(instance,name,out);
}
}
extern "C" __declspec(dllexport) XrResult XRAPI_CALL xrNegotiateLoaderRuntimeInterface(
        const XrNegotiateLoaderInfo* loader,XrNegotiateRuntimeRequest* request) {
    if(!loader || !request || loader->structType!=XR_LOADER_INTERFACE_STRUCT_LOADER_INFO ||
       request->structType!=XR_LOADER_INTERFACE_STRUCT_RUNTIME_REQUEST ||
       loader->structSize<sizeof(*loader) || request->structSize<sizeof(*request) ||
       loader->minInterfaceVersion>1 || loader->maxInterfaceVersion<1)return XR_ERROR_INITIALIZATION_FAILED;
    request->runtimeInterfaceVersion=1;
    request->runtimeApiVersion=XR_MAKE_VERSION(1,0,0);
    request->getInstanceProcAddr=lookup;
    return XR_SUCCESS;
}
extern "C" __declspec(dllexport) void prepareRuntime(LUID adapter) {
    fake::reset(adapter);
    fake::refreshEvery(12);
}
extern "C" __declspec(dllexport) int submittedPairs() {
    return fake::valid()?fake::projectionFrames():-1;
}
extern "C" __declspec(dllexport) bool runtimeReleased() {return fake::clean();}
