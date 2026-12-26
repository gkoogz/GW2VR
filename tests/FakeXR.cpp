// Link with Session.cpp in diagnostic targets only. No runtime registration,
// loader or headset is involved. Swapchain images are real D3D11 resources.
#include "FakeXR.h"
#include "Pacing.h"
#include "CardWait.h"
#ifdef GW2VR_EYE_AUDIT
#include "AuditRun.h"
#include "MotionAudit.h"
#endif
#include <chrono>

#ifndef XR_USE_PLATFORM_WIN32
#define XR_USE_PLATFORM_WIN32
#endif
#ifndef XR_USE_GRAPHICS_API_D3D11
#define XR_USE_GRAPHICS_API_D3D11
#endif
#include <d3d11.h>
#include <wrl/client.h>
#ifdef GW2VR_FRAME_AUDIT
#include "AuditPresent.h"
#include "FrameLens.h"
#endif
#include <openxr/openxr_platform.h>
#ifdef GW2VR_RIG
#include "rig/Rig.h"
#endif

#include <atomic>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>

using Microsoft::WRL::ComPtr;

struct XrInstance_T {};
struct XrSession_T {};
struct XrSpace_T {
    bool live = false;
    XrReferenceSpaceType type{};
};
struct XrSwapchain_T {
    enum Phase { Free, Acquired, Waited } phase = Free;
    uint32_t width = 0, height = 0, nextImage = 0;
    bool released = false;
    ComPtr<ID3D11Texture2D> images[2];
};

namespace {
constexpr XrSystemId systemId = 1;
#ifdef GW2VR_SIM
constexpr XrDuration period = 11'111'111; // nominal 90 Hz, without busy waiting
#elif defined(GW2VR_EYE_AUDIT)
constexpr XrDuration period = vr::audit::Run::interval.count();
vr::audit::Run auditRun;
#ifdef GW2VR_FRAME_AUDIT
vr::audit::DisplayQueue displayQueue;
#endif
#else
constexpr XrDuration period = 3'000'000;
#endif
constexpr int64_t formats[]{DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB};
#ifdef GW2VR_FRAME_AUDIT
const XrFovf fovs[2]{vr::audit::frameLenses[0].angles<XrFovf>(), vr::audit::frameLenses[1].angles<XrFovf>()};
#elif defined(GW2VR_RIG)
// The lens of the real headset, read from rig::Config for each session.
XrFovf fovs[2]{};
rig::Config rigConfig;
rig::Pose rigHead;
#elif defined(GW2VR_SIM_EYE_PAIRS)
// Symmetric lens centers for direct alternation, square pixel pitch.
constexpr XrFovf fovs[2]{{-.7328151f,.7328151f,.6769149f,-.6769149f},{-.7328151f,.7328151f,.6769149f,-.6769149f}};
#else
constexpr XrFovf fovs[2]{{-.89f, .74f, .80f, -.76f}, {-.74f, .89f, .80f, -.76f}};
#endif
double nowMs() {
    return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
#if defined(GW2VR_SIM)
vr::PosePacer pacing;
void waitDisplay(XrDuration spacing) {
    // The previous render cost consumes part of the period. Wait for the
    // next absolute deadline, rather than sleeping another full period.
    struct Timer {
        HANDLE handle=CreateWaitableTimerExW(nullptr,nullptr,0x2,TIMER_ALL_ACCESS);
        ~Timer(){if(handle) CloseHandle(handle);}
    };
    thread_local Timer timer;
    double remaining=pacing.next(nowMs(),double(spacing)/1000000.)-nowMs();
    if(remaining<=0) return;
    LARGE_INTEGER ticks{};
    ticks.QuadPart=-std::max(1LL,static_cast<long long>(remaining*10000.));
    if(timer.handle && SetWaitableTimer(timer.handle,&ticks,0,nullptr,nullptr,FALSE)) {
        WaitForSingleObject(timer.handle,30);
    } else Sleep(DWORD(std::ceil(remaining)));
}
#endif
struct Tracking {
    double start{};
    fake::Head head;
    int token = 0;
} pending;
fake::Frame submitted;
std::array<fake::PoseStats, 128> history{}; // bounded, numeric observations only
std::mutex trackingLock;
std::atomic<fake::Display> requestedDisplay{fake::Display::Focused};

std::atomic<bool> imageRepeats{},imageRefused{};
// Deliberately model the subset used by GW2VR: one instance, one session,
// one frame in flight and at most one outstanding image per swapchain.
struct Runtime {
    LUID adapter{};
    XrInstance_T instance;
    XrSession_T session;
    bool created = false, requirements = false, running = false;
    XrSessionState state = XR_SESSION_STATE_UNKNOWN;
    std::deque<XrSessionState> events;
    ComPtr<ID3D11Device> device;
    XrSpace_T spaces[4];
    XrSwapchain_T chains[4]; // Permit replacing a pair on resize.
    enum Phase { Idle, Waiting, Drawing } phase = Idle;
    XrTime predicted = 0;
    Tracking current;
    bool locatedViews = false;
    XrView expected[2]{};
    fake::Frame samples[4]{};
} runtime;

std::atomic<int> completed{}, mono{}, stereo{}, projected{}, emptyFramesCount{}, live{};
std::atomic<uint64_t> submittedPixels{};
std::atomic<bool> ok{true};
std::atomic<unsigned> refreshMs{};
#ifdef GW2VR_TEST_RESIZE
std::atomic<unsigned> failWidth{},createCount{};
#endif

bool active(XrInstance instance) { return runtime.created && instance == &runtime.instance; }
bool active(XrSession session) { return runtime.device && session == &runtime.session; }
bool active(XrSpace space) {
    for (auto& candidate : runtime.spaces)
        if (&candidate == space) return candidate.live;
    return false;
}
bool active(XrSwapchain chain) {
    for (auto& candidate : runtime.chains)
        if (&candidate == chain) return candidate.images[0] != nullptr;
    return false;
}

bool poseValid(const XrPosef& pose) {
    const auto& q = pose.orientation;
    const auto& p = pose.position;
    return std::abs(q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w - 1.f) < 0.001f &&
           std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

// Start at the head centre, then rotate the IPD baseline with the head.
XrPosef trackedPose(float eyeOffset = 0) {
#ifdef GW2VR_RIG
    // Any yaw, pitch and roll. The eye sits on the turned head's own right.
    const auto& q=rigHead.q;
    const auto& p=rigHead.p;
    return {{q[0],q[1],q[2],q[3]},
            {p[0]+(1-2*(q[1]*q[1]+q[2]*q[2]))*eyeOffset,p[1]+2*(q[0]*q[1]+q[2]*q[3])*eyeOffset,
             p[2]+2*(q[0]*q[2]-q[1]*q[3])*eyeOffset}};
#else
    const auto& h = runtime.current.head;
    const float sy = std::sin(h.yaw * .5f), cy = std::cos(h.yaw * .5f);
    const float sp = std::sin(h.pitch * .5f), cp = std::cos(h.pitch * .5f);
    return {{cy * sp, sy * cp, -sy * sp, cy * cp},
            {h.x + std::cos(h.yaw) * eyeOffset, h.y, h.z - std::sin(h.yaw) * eyeOffset}};
#endif
}

bool matches(const XrCompositionLayerProjectionView& view, const XrView& expected) {
    auto nearEqual = [](float a, float b) { return std::abs(a - b) < 1.e-5f; };
    const auto& a = view.pose;
    const auto& b = expected.pose;
    const auto& p = a.orientation;
    const auto& q = b.orientation;
    return poseValid(a) && nearEqual(a.position.x, b.position.x) && nearEqual(a.position.y, b.position.y) &&
           nearEqual(a.position.z, b.position.z) &&
           nearEqual(std::abs(p.x*q.x + p.y*q.y + p.z*q.z + p.w*q.w), 1.f) &&
           nearEqual(view.fov.angleLeft, expected.fov.angleLeft) &&
           nearEqual(view.fov.angleRight, expected.fov.angleRight) &&
           nearEqual(view.fov.angleUp, expected.fov.angleUp) && nearEqual(view.fov.angleDown, expected.fov.angleDown);
}

bool validImage(const XrSwapchainSubImage& image) {
    const auto chain = image.swapchain;
    const auto& r = image.imageRect;
    return active(chain) && chain->phase == XrSwapchain_T::Free && chain->released &&
           image.imageArrayIndex == 0 && r.offset.x >= 0 && r.offset.y >= 0 &&
           r.extent.width > 0 && r.extent.height > 0 &&
           int64_t(r.offset.x) + r.extent.width <= chain->width &&
           int64_t(r.offset.y) + r.extent.height <= chain->height;
}

// Read back the fake headset's private swapchain once per pose and mode.
// Both grids are local to the worker and never leave this sampling call.
constexpr UINT cols = 48, rows = 32;
using Grid = std::array<float, cols * rows * 3>;
std::atomic<fake::ProjectionProbe> probeProjection{};
std::atomic<fake::PixelProbe> probePixels{};
uint64_t readEye(XrSwapchain chain, const XrFovf* lens, float& lit, Grid& grid, fake::PixelProbe probe,unsigned eye) {
    auto* texture = chain->images[(chain->nextImage - 1) % 2].Get();
    D3D11_TEXTURE2D_DESC d{};
    texture->GetDesc(&d);
    d.BindFlags = 0;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(runtime.device->CreateTexture2D(&d, nullptr, &staging))) return 0;
    ComPtr<ID3D11DeviceContext> ctx;
    runtime.device->GetImmediateContext(&ctx);
    ctx->CopyResource(staging.Get(), texture);
    D3D11_MAPPED_SUBRESOURCE data{};
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &data))) return 0;
    if(probe) probe(eye,static_cast<const uint8_t*>(data.pData),d.Width,d.Height,data.RowPitch);
    uint64_t hash = 14695981039346656037ull;
    // The fake views share vertical limits but differ horizontally. Match
    // rays over the common tangent interval before comparing corresponding
    // colours, so lens asymmetry itself doesn't count as stereo disparity.
    const float lo = lens ? std::tan(lens->angleLeft) : 0.f;
    const float hi = lens ? std::tan(lens->angleRight) : 1.f;
    const float start = lens ? std::tan(fovs[1].angleLeft) : 0.f;
    const float end = lens ? std::tan(fovs[0].angleRight) : 1.f;
    uint32_t bright = 0;
    for (UINT j = 0; j < rows; ++j) {
        const UINT y = (2*j+1) * d.Height / (2*rows);
        const auto* row = static_cast<const uint8_t*>(data.pData) + y * data.RowPitch;
        for (UINT i = 0; i < cols; ++i) {
            const UINT x = (2*i+1) * d.Width / (2*cols);
            if (row[x * 4 + 1] > 80) ++bright;
            const float slope = start + (end-start) * (i+.5f)/cols;
            const float sample = std::clamp((slope-lo)/(hi-lo)*d.Width-.5f, 0.f, float(d.Width-1));
            const auto a = UINT(sample), b = std::min(a+1, d.Width-1);
            for (UINT c = 0; c < 3; ++c) {
                hash = (hash ^ row[x * 4 + c]) * 1099511628211ull;
                grid[3*(j*cols+i)+c] = row[4*a+c] + (sample-a) * (row[4*b+c]-row[4*a+c]);
            }
        }
    }
    ctx->Unmap(staging.Get(), 0);
    lit = float(bright) / (cols*rows);
    return hash;
}

bool measure(fake::Frame& result, XrSwapchain left, XrSwapchain right) {
    auto& cached = runtime.samples[int(result.layer)];
    const bool projection = result.layer == fake::Layer::Projection;
    const auto observer=projection ? probeProjection.load() : nullptr;
    const auto pixels=projection ? probePixels.load() : nullptr;
    if (!observer && !pixels && cached.left && cached.token == result.token) {
        result = cached;
        return true;
    }
    float a = 0, b = 0;
    Grid l{}, r{};
    result.left = readEye(left, projection ? &fovs[0] : nullptr, a, l,pixels,0);
    if (!result.left) return false;
    result.lit = a;
    if (right) {
        result.right = readEye(right, projection ? &fovs[1] : nullptr, b, r,pixels,1);
        if (!result.right) return false;
        if(observer) observer({l.data(),left->width,left->height},
                              {r.data(),right->width,right->height},cols*rows);
        result.lit = (a+b) * .5f;
        float sum = 0;
        int changed = 0;
        for (size_t i = 0; i < r.size(); i += 3) {
            float largest = 0;
            for (size_t c = 0; c < 3; ++c) {
                const float delta = std::abs(l[i+c] - r[i+c]);
                sum += delta;
                largest = std::max(largest, delta);
            }
            changed += largest > 8.f;
        }
        result.meanDifference = sum / (255.f * r.size());
        result.changed = float(changed)/(cols*rows);
    }
    cached = result;
    return true;
}

// Errors are sticky so the test also catches failures hidden by recovery code.
#ifdef GW2VR_SIM
#define REQUIRE(expr) do { if (!(expr)) { ok = false; return XR_ERROR_VALIDATION_FAILURE; } } while (false)
#elif defined(GW2VR_RIG)
#define REQUIRE(expr) do { if (!(expr)) { rig::fault(__func__, __LINE__, #expr); \
    ok = false; return XR_ERROR_VALIDATION_FAILURE; } } while (false)
#else
#define REQUIRE(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "FakeXR %s:%d failed %s\n", __func__, __LINE__, #expr); \
    ok = false; return XR_ERROR_VALIDATION_FAILURE; \
} } while (false)
#endif

XrResult XRAPI_CALL requirements(XrInstance instance, XrSystemId id, XrGraphicsRequirementsD3D11KHR* out) {
    REQUIRE(active(instance) && id == systemId && out && out->type == XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR);
    out->adapterLuid = runtime.adapter;
    out->minFeatureLevel = D3D_FEATURE_LEVEL_11_0;
    runtime.requirements = true;
    return XR_SUCCESS;
}
} // namespace

namespace fake {
#ifdef GW2VR_TEST_HANDOFF
static std::atomic<void(*)()> delivery{},onWait{},onBegin{};
static std::atomic<bool> endPaced{};
void paceOnEnd(bool enabled) {endPaced=enabled;}
void onNextBegin(void (*deliver)()) {onBegin=deliver;}
void onNextWait(void (*deliver)()) {onWait=deliver;}
void onNextPair(void (*deliver)()) {delivery=deliver;}
#endif
float currentYaw() {return runtime.current.head.yaw;}
float currentPitch() {return runtime.current.head.pitch;}
int currentToken() { return runtime.current.token; }
void display(Display state) {requestedDisplay=state;}
int setHead(Head head) {
    std::lock_guard guard(trackingLock);
    if(!head.turnSeconds || pending.head.turnSeconds!=head.turnSeconds)
        pending.start=nowMs();
    pending.head = head;
    return ++pending.token;
}
void observeProjection(ProjectionProbe observer) noexcept {probeProjection.store(observer);}
void observePixels(PixelProbe observer) noexcept {probePixels.store(observer);}
Frame lastFrame() {
    std::lock_guard guard(trackingLock);
    return submitted;
}
PoseStats stats(int token) {
    std::lock_guard guard(trackingLock);
    const auto& item = history[unsigned(token) % history.size()];
    return item.token == token ? item : PoseStats{};
}
#ifdef GW2VR_EYE_AUDIT
void finishAudit() {auditRun.done=true;}
#endif
#ifdef GW2VR_TEST_RESIZE
void rejectSecondEye(unsigned width) {createCount=0;failWidth=width;}
unsigned matchingCreations() {return createCount;}
#endif
void reset(LUID adapter) {
#ifdef GW2VR_TEST_RESIZE
    rejectSecondEye(0);
#endif
    std::lock_guard guard(trackingLock);
#ifdef GW2VR_TEST_HANDOFF
    delivery=nullptr;onWait=nullptr;onBegin=nullptr;endPaced=false;
#endif
    runtime = Runtime{};
    requestedDisplay=Display::Focused;
#if defined(GW2VR_SIM)
    pacing={};
#endif
#ifdef GW2VR_EYE_AUDIT
    auditRun.begin(vr::audit::Run::Clock::now());
    if(GetFileAttributesA(GW2VR_AUDIT_DIR "motion-check")!=INVALID_FILE_ATTRIBUTES)
        auditRun.deadline=vr::audit::Run::Clock::now()+std::chrono::seconds(vr::audit::MotionCheck::deadline);
#endif
    runtime.adapter = adapter;
    pending = {};
    submitted = {};
    history = {};
    ok = true;
    completed = mono = stereo = projected = emptyFramesCount = live = 0;
    submittedPixels = 0;
}
int frames() { return completed; }
void refreshEvery(unsigned ms) { refreshMs = ms; }
int monoFrames() { return mono; }
int stereoFrames() { return stereo; }
int projectionFrames() { return projected; }
uint64_t projectionPixels() { return submittedPixels; }
int emptyFrames() { return emptyFramesCount; }
bool valid() { return ok; }
bool clean() { return live == 0; }
}

namespace {std::atomic<unsigned> imageHold{},imagesUntilRefusal{},imagesHandedOut{};}
void fake::holdImages(unsigned ms) {imageHold=ms;}
void fake::refuseImageAfter(unsigned count) {imagesUntilRefusal=count;}
unsigned fake::imagesTaken() {return imagesHandedOut;}
void fake::repeatImage(bool on) {imageRepeats=on;}
namespace {std::atomic<fake::Clock> clockKind{fake::Clock::Absent};}
void fake::displayClock(Clock kind) {clockKind=kind;}
extern "C" {
static XrResult XRAPI_CALL convertCounter(XrInstance instance, const LARGE_INTEGER* counted, XrTime* out) {
    REQUIRE(active(instance) && counted && counted->QuadPart > 0 && out);
    switch(clockKind.load()) {
    case fake::Clock::Error: return XR_ERROR_RUNTIME_FAILURE;
    case fake::Clock::Zero: *out = 0; return XR_SUCCESS;
    case fake::Clock::Over: *out = runtime.predicted + 5'000'000; return XR_SUCCESS;
    default: *out = runtime.predicted - 7 * period; return XR_SUCCESS;
    }
}
XrResult XRAPI_CALL xrEnumerateInstanceExtensionProperties(const char* layer, uint32_t capacity,
                                                         uint32_t* count, XrExtensionProperties* out) {
    REQUIRE(!layer && count);
    *count = clockKind == fake::Clock::Absent ? 1 : 2;
    if (capacity) {
        REQUIRE(out && out->type == XR_TYPE_EXTENSION_PROPERTIES);
        if (*count == 2) {
            if (capacity < 2) return XR_ERROR_SIZE_INSUFFICIENT;
            REQUIRE(out[1].type == XR_TYPE_EXTENSION_PROPERTIES);
            strcpy_s(out[1].extensionName, XR_KHR_WIN32_CONVERT_PERFORMANCE_COUNTER_TIME_EXTENSION_NAME);
            out[1].extensionVersion = 1;
        }
        strcpy_s(out->extensionName, XR_KHR_D3D11_ENABLE_EXTENSION_NAME);
        out->extensionVersion = XR_KHR_D3D11_enable_SPEC_VERSION;
    }
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrCreateInstance(const XrInstanceCreateInfo* info, XrInstance* out) {
    REQUIRE(!runtime.created && info && info->type == XR_TYPE_INSTANCE_CREATE_INFO && out);
    REQUIRE(info->enabledExtensionCount >= 1 && info->enabledExtensionNames &&
            std::strcmp(info->enabledExtensionNames[0], XR_KHR_D3D11_ENABLE_EXTENSION_NAME) == 0);
    REQUIRE(info->enabledExtensionCount == 1 || (info->enabledExtensionCount == 2 && clockKind != fake::Clock::Absent &&
            std::strcmp(info->enabledExtensionNames[1], XR_KHR_WIN32_CONVERT_PERFORMANCE_COUNTER_TIME_EXTENSION_NAME) == 0));
    runtime.created = true;
    runtime.requirements = false;
#ifdef GW2VR_RIG
    rigConfig=rig::config();
    for(int i=0;i<2;++i) fovs[i]={rigConfig.fov[i][0],rigConfig.fov[i][1],rigConfig.fov[i][2],rigConfig.fov[i][3]};
#endif
    *out = &runtime.instance;
    ++live;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrDestroyInstance(XrInstance instance) {
    REQUIRE(active(instance) && !runtime.device && live == 1);
    runtime.created = false;
    --live;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrGetInstanceProperties(XrInstance instance, XrInstanceProperties* out) {
    REQUIRE(active(instance) && out && out->type == XR_TYPE_INSTANCE_PROPERTIES);
    strcpy_s(out->runtimeName, "FakeXR");
    out->runtimeVersion = XR_MAKE_VERSION(1, 1, 0);
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrGetSystem(XrInstance instance, const XrSystemGetInfo* info, XrSystemId* out) {
    REQUIRE(active(instance) && info && info->type == XR_TYPE_SYSTEM_GET_INFO && out);
    REQUIRE(info->formFactor == XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY);
    *out = systemId;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrGetSystemProperties(XrInstance instance, XrSystemId id, XrSystemProperties* out) {
    REQUIRE(active(instance) && id == systemId && out && out->type == XR_TYPE_SYSTEM_PROPERTIES);
    out->systemId = id;
#ifdef GW2VR_RIG
    strcpy_s(out->systemName, "Simulated headset (test rig)");
#else
    strcpy_s(out->systemName, "Test headset");
#endif
    out->graphicsProperties = {8192, 8192, 16};
    out->trackingProperties = {XR_TRUE, XR_TRUE};
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrEnumerateEnvironmentBlendModes(XrInstance instance, XrSystemId id,
        XrViewConfigurationType type, uint32_t capacity, uint32_t* count, XrEnvironmentBlendMode* modes) {
    REQUIRE(active(instance) && id == systemId && type == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO && count);
    *count = 2;
    if (!capacity) return XR_SUCCESS;
    if (capacity < *count) return XR_ERROR_SIZE_INSUFFICIENT;
    modes[0] = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    modes[1] = XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrEnumerateViewConfigurationViews(XrInstance instance, XrSystemId id,
        XrViewConfigurationType type, uint32_t capacity, uint32_t* count, XrViewConfigurationView* views) {
    REQUIRE(active(instance) && id == systemId && type == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO && count);
    *count = 2;
    if (!capacity) return XR_SUCCESS;
    if (capacity < *count) return XR_ERROR_SIZE_INSUFFICIENT;
    REQUIRE(views);
    for (uint32_t i = 0; i < *count; ++i) {
        REQUIRE(views[i].type == XR_TYPE_VIEW_CONFIGURATION_VIEW);
#ifdef GW2VR_RIG
        views[i].recommendedImageRectWidth=rigConfig.width;
        views[i].recommendedImageRectHeight=rigConfig.height;
        views[i].maxImageRectWidth=std::min(8192u,2*rigConfig.width);
        views[i].maxImageRectHeight=std::min(8192u,2*rigConfig.height);
        views[i].recommendedSwapchainSampleCount = views[i].maxSwapchainSampleCount = 1;
        continue;
#endif
#if defined(GW2VR_SIM_EYE_PAIRS) || defined(GW2VR_EYE_AUDIT)
        views[i].recommendedImageRectWidth = 1120;
        views[i].recommendedImageRectHeight = 1000;
#ifdef GW2VR_EYE_AUDIT
#ifdef GW2VR_BOUNDED_STUDY
        views[i].recommendedImageRectWidth=vr::audit::MotionCheck::sizeX;
        views[i].recommendedImageRectHeight=vr::audit::MotionCheck::sizeY;
#else
        if(GetFileAttributesA(GW2VR_AUDIT_DIR "motion-check")!=INVALID_FILE_ATTRIBUTES) {
            views[i].recommendedImageRectWidth=vr::audit::MotionCheck::sizeX;
            views[i].recommendedImageRectHeight=vr::audit::MotionCheck::sizeY;
        } else if(GetFileAttributesA(GW2VR_AUDIT_DIR "headset-size")!=INVALID_FILE_ATTRIBUTES) {
            views[i].recommendedImageRectWidth = 1352;
            views[i].recommendedImageRectHeight = 1362;
        }
#endif
#endif
#else
        views[i].recommendedImageRectWidth = 448;
        views[i].recommendedImageRectHeight = 400;
#endif
#ifdef GW2VR_FRAME_AUDIT
        const UINT edge=GetFileAttributesA(GW2VR_AUDIT_DIR "frame-recommended")!=INVALID_FILE_ATTRIBUTES ?
                        3036u:vr::audit::Run::extent;
        views[i].maxImageRectWidth=views[i].recommendedImageRectWidth=edge;
        views[i].maxImageRectHeight=views[i].recommendedImageRectHeight=edge;
#else
        views[i].maxImageRectWidth = views[i].maxImageRectHeight = 2048;
#endif
        views[i].recommendedSwapchainSampleCount = views[i].maxSwapchainSampleCount = 1;
    }
    return XR_SUCCESS;
}

#ifdef GW2VR_RIG
// Two controllers with a grip pose, enough for the keyboard's place.
namespace {
constexpr int controllerSpace=0x7000000;
XrResult XRAPI_CALL rigPath(XrInstance,const char* text,XrPath* out) {
    *out=std::strstr(text,"left")?1:std::strstr(text,"right")?2:std::strstr(text,"simple")?3:4;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL rigSet(XrInstance,const XrActionSetCreateInfo*,XrActionSet* out) {*out=reinterpret_cast<XrActionSet>(uintptr_t(0x51));return XR_SUCCESS;}
XrResult XRAPI_CALL rigDrop(XrActionSet) {return XR_SUCCESS;}
XrResult XRAPI_CALL rigMake(XrActionSet,const XrActionCreateInfo* info,XrAction* out) {
    REQUIRE(info->actionType==XR_ACTION_TYPE_POSE_INPUT && info->countSubactionPaths==2);
    *out=reinterpret_cast<XrAction>(uintptr_t(0x52));
    return XR_SUCCESS;
}
XrResult XRAPI_CALL rigSuggest(XrInstance,const XrInteractionProfileSuggestedBinding* b) {return b->interactionProfile==3?XR_SUCCESS:XR_ERROR_PATH_UNSUPPORTED;}
XrResult XRAPI_CALL rigAttach(XrSession,const XrSessionActionSetsAttachInfo*) {return XR_SUCCESS;}
XrResult XRAPI_CALL rigSpace(XrSession,const XrActionSpaceCreateInfo* info,XrSpace* out) {
    for(auto& space:runtime.spaces) {
        if(space.live)continue;
        space.live=true;space.type=XrReferenceSpaceType(controllerSpace+int(info->subactionPath)-1);
        *out=&space;
        ++live;
        return XR_SUCCESS;
    }
    return XR_ERROR_LIMIT_REACHED;
}
XrResult XRAPI_CALL rigSync(XrSession,const XrActionsSyncInfo*) {return runtime.state==XR_SESSION_STATE_FOCUSED?XR_SUCCESS:XR_SESSION_NOT_FOCUSED;}
PFN_xrVoidFunction rigAction(const char* name) {
    PFN_xrVoidFunction out{};
    const auto is=[&](const char* other,auto f) {if(!std::strcmp(name,other))std::memcpy(&out,&f,sizeof out);};
    is("xrStringToPath",&rigPath);is("xrCreateActionSet",&rigSet);is("xrDestroyActionSet",&rigDrop);is("xrCreateAction",&rigMake);
    is("xrSuggestInteractionProfileBindings",&rigSuggest);is("xrAttachSessionActionSets",&rigAttach);
    is("xrCreateActionSpace",&rigSpace);is("xrSyncActions",&rigSync);
    return out;
}
}
#endif
XrResult XRAPI_CALL xrGetInstanceProcAddr(XrInstance instance, const char* name, PFN_xrVoidFunction* fn) {
    REQUIRE(active(instance) && name && fn);
    *fn = nullptr;
#ifdef GW2VR_RIG
    if((*fn=rigAction(name)))return XR_SUCCESS;
#endif
    if (!std::strcmp(name, "xrConvertWin32PerformanceCounterToTimeKHR") && clockKind != fake::Clock::Absent &&
        clockKind != fake::Clock::NoFunction) {
        PFN_xrConvertWin32PerformanceCounterToTimeKHR convert = convertCounter;
        std::memcpy(fn, &convert, sizeof(convert));
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrGetD3D11GraphicsRequirementsKHR")) return XR_ERROR_FUNCTION_UNSUPPORTED;
    PFN_xrGetD3D11GraphicsRequirementsKHR typed = requirements;
    static_assert(sizeof(typed) == sizeof(*fn));
    std::memcpy(fn, &typed, sizeof(typed));
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrCreateSession(XrInstance instance, const XrSessionCreateInfo* info, XrSession* out) {
    REQUIRE(active(instance) && runtime.requirements && !runtime.device && out);
    REQUIRE(info && info->type == XR_TYPE_SESSION_CREATE_INFO && info->systemId == systemId);
    const auto* binding = static_cast<const XrGraphicsBindingD3D11KHR*>(info->next);
    REQUIRE(binding && binding->type == XR_TYPE_GRAPHICS_BINDING_D3D11_KHR && binding->device);
    ComPtr<IDXGIDevice> device;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc{};
    REQUIRE(SUCCEEDED(binding->device->QueryInterface(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&desc)));
    REQUIRE(desc.AdapterLuid.HighPart == runtime.adapter.HighPart &&
            desc.AdapterLuid.LowPart == runtime.adapter.LowPart);
#ifdef GW2VR_FRAME_AUDIT
    REQUIRE(displayQueue.init(binding->device));
#endif
    runtime.device = binding->device;
    runtime.state = XR_SESSION_STATE_IDLE;
    runtime.events = {XR_SESSION_STATE_READY};
    *out = &runtime.session;
    ++live;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrDestroySession(XrSession session) {
    // After a picture that never came VR ends in the middle of a frame.
    // OpenXR allows that at any time.
    REQUIRE(active(session) && live == 2 && ((!runtime.running && runtime.phase == Runtime::Idle) || imageRefused));
    if(imageRefused.exchange(false)) {runtime.running=false;runtime.phase=Runtime::Idle;}
#ifdef GW2VR_FRAME_AUDIT
    const bool drained=displayQueue.available(true);
    FILE* out=nullptr;
    if(!fopen_s(&out,GW2VR_AUDIT_DIR "display.tsv","a") && out) {
        displayQueue.report(out);
        std::fclose(out);
    }
    displayQueue.reset();
    if(!drained) ok=false;
#endif
#ifdef GW2VR_RIG
    rig::sessionClosed();
#endif
    runtime.device.Reset();
    runtime.events.clear();
    --live;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrBeginSession(XrSession session, const XrSessionBeginInfo* info) {
    REQUIRE(active(session) && !runtime.running && runtime.state == XR_SESSION_STATE_READY);
    REQUIRE(info && info->type == XR_TYPE_SESSION_BEGIN_INFO &&
            info->primaryViewConfigurationType == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO);
    runtime.running = true;
    runtime.events = {XR_SESSION_STATE_SYNCHRONIZED};
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrRequestExitSession(XrSession session) {
    REQUIRE(active(session) && runtime.running && runtime.state != XR_SESSION_STATE_STOPPING);
    runtime.events = {XR_SESSION_STATE_STOPPING};
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrEndSession(XrSession session) {
    REQUIRE(active(session) && runtime.running && runtime.state == XR_SESSION_STATE_STOPPING);
    REQUIRE(runtime.phase == Runtime::Idle);
    runtime.running = false;
    runtime.events = {XR_SESSION_STATE_EXITING};
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrPollEvent(XrInstance instance, XrEventDataBuffer* out) {
    REQUIRE(active(instance) && out && out->type == XR_TYPE_EVENT_DATA_BUFFER);
#ifdef GW2VR_EYE_AUDIT
    // This runs even if the game stops delivering world callbacks.
#ifdef GW2VR_BOUNDED_STUDY
    if(!vr::audit::StudyGuard::live()) auditRun.done=true;
#endif
    if(runtime.running && runtime.phase==Runtime::Idle &&
       GetFileAttributesA(GW2VR_AUDIT_DIR "stop")!=INVALID_FILE_ATTRIBUTES) auditRun.done=true;
    if(runtime.running && runtime.events.empty() && runtime.phase==Runtime::Idle &&
       runtime.state!=XR_SESSION_STATE_STOPPING && auditRun.finished(vr::audit::Run::Clock::now()))
        runtime.events.push_back(XR_SESSION_STATE_STOPPING);
#endif
    if(runtime.running && runtime.events.empty() && runtime.phase==Runtime::Idle) {
        const auto want=requestedDisplay.load();
        if(runtime.state==XR_SESSION_STATE_SYNCHRONIZED && want!=fake::Display::Hidden)
            runtime.events.push_back(XR_SESSION_STATE_VISIBLE);
        else if(runtime.state==XR_SESSION_STATE_VISIBLE && want!=fake::Display::Visible)
            runtime.events.push_back(want==fake::Display::Focused ?
                                     XR_SESSION_STATE_FOCUSED:XR_SESSION_STATE_SYNCHRONIZED);
        else if(runtime.state==XR_SESSION_STATE_FOCUSED && want!=fake::Display::Focused)
            runtime.events.push_back(XR_SESSION_STATE_VISIBLE);
    }
    if (runtime.events.empty()) return XR_EVENT_UNAVAILABLE;
    runtime.state = runtime.events.front();
    runtime.events.pop_front();
    XrEventDataSessionStateChanged event{XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED};
    event.session = &runtime.session;
    event.state = runtime.state;
    event.time = runtime.predicted + 1;
    std::memcpy(out, &event, sizeof(event));
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrCreateReferenceSpace(XrSession session, const XrReferenceSpaceCreateInfo* info, XrSpace* out) {
    REQUIRE(active(session) && info && info->type == XR_TYPE_REFERENCE_SPACE_CREATE_INFO && out);
    REQUIRE(poseValid(info->poseInReferenceSpace));
    for (auto& space : runtime.spaces) {
        if (space.live) continue;
        space.live = true;
        space.type = info->referenceSpaceType;
        *out = &space;
        ++live;
        return XR_SUCCESS;
    }
    return XR_ERROR_LIMIT_REACHED;
}

XrResult XRAPI_CALL xrDestroySpace(XrSpace space) {
    REQUIRE(active(space));
    space->live = false;
    --live;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrLocateSpace(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* out) {
    REQUIRE(active(space) && active(base) && time == runtime.predicted && out && out->type == XR_TYPE_SPACE_LOCATION);
#ifdef GW2VR_RIG
    if(int(space->type)>=controllerSpace) {
        float at[3]{};
        const bool seen=rig::controller(int(space->type)-controllerSpace,double(time)*1.e-9,at);
        out->locationFlags=seen?XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_POSITION_TRACKED_BIT:0;
        out->pose={{0,0,0,1},{at[0],at[1],at[2]}};
        return XR_SUCCESS;
    }
#endif
    REQUIRE(space->type == XR_REFERENCE_SPACE_TYPE_VIEW && base->type == XR_REFERENCE_SPACE_TYPE_LOCAL);
    out->locationFlags = runtime.current.head.valid ?
        XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
        XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT : 0;
    out->pose = trackedPose();
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrLocateViews(XrSession session, const XrViewLocateInfo* info, XrViewState* state,
                                 uint32_t capacity, uint32_t* count, XrView* views) {
    REQUIRE(active(session) && runtime.running && runtime.phase == Runtime::Drawing);
    REQUIRE(info && info->type == XR_TYPE_VIEW_LOCATE_INFO && info->displayTime >= runtime.predicted &&
            info->displayTime <= runtime.predicted + 1'000'000'000 &&
            info->viewConfigurationType == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO);
    REQUIRE(active(info->space) && info->space->type == XR_REFERENCE_SPACE_TYPE_LOCAL);
    REQUIRE(state && state->type == XR_TYPE_VIEW_STATE && count);
    *count = 2;
    state->viewStateFlags = runtime.current.head.valid ?
        XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT |
        XR_VIEW_STATE_POSITION_TRACKED_BIT | XR_VIEW_STATE_ORIENTATION_TRACKED_BIT : 0;
    if (!capacity) return XR_SUCCESS;
    if (capacity < *count) return XR_ERROR_SIZE_INSUFFICIENT;
    REQUIRE(views);
    for (uint32_t i = 0; i < *count; ++i) {
        REQUIRE(views[i].type == XR_TYPE_VIEW);
#ifdef GW2VR_FRAME_AUDIT
        views[i].pose = trackedPose(vr::audit::frameLenses[i].x);
#elif defined(GW2VR_RIG)
        {
            // A look ahead gets the head as the script will have it then.
            const auto shown=rigHead;
            if(info->displayTime!=runtime.predicted) rigHead=rig::headAt(info->displayTime);
            views[i].pose = trackedPose((i ? .5f : -.5f)*rigConfig.ipd);
            rigHead=shown;
        }
#else
        views[i].pose = trackedPose(i ? .032f : -.032f);
#endif
        views[i].fov = fovs[i];
        // A look ahead is allowed, but never counts as the pose of this frame.
        if (info->displayTime == runtime.predicted) runtime.expected[i] = views[i];
    }
    if (info->displayTime == runtime.predicted) runtime.locatedViews = true;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrEnumerateSwapchainFormats(XrSession session, uint32_t capacity, uint32_t* count, int64_t* out) {
    REQUIRE(active(session) && count);
    *count = 2;
    if (!capacity) return XR_SUCCESS;
    if (capacity < *count) return XR_ERROR_SIZE_INSUFFICIENT;
    REQUIRE(out);
    std::memcpy(out, formats, sizeof(formats));
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrCreateSwapchain(XrSession session, const XrSwapchainCreateInfo* info, XrSwapchain* out) {
    REQUIRE(active(session) && info && info->type == XR_TYPE_SWAPCHAIN_CREATE_INFO && out);
#ifdef GW2VR_TEST_RESIZE
    if(info->width==failWidth && ++createCount==2) return XR_ERROR_OUT_OF_MEMORY;
#endif
    REQUIRE(info->width && info->height && info->width <= 8192 && info->height <= 8192 &&
            info->arraySize == 1 && info->mipCount == 1 && info->sampleCount == 1 && info->faceCount == 1);
    REQUIRE((info->usageFlags & XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT) != 0);
    REQUIRE(info->format == formats[0] || info->format == formats[1]);
    for (auto& chain : runtime.chains) {
        if (active(&chain)) continue;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = info->width;
        desc.Height = info->height;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = static_cast<DXGI_FORMAT>(info->format);
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        for (auto& image : chain.images) {
            if (FAILED(runtime.device->CreateTexture2D(&desc, nullptr, &image))) {
                chain = {};
                return XR_ERROR_RUNTIME_FAILURE;
            }
        }
        chain.width = info->width;
        chain.height = info->height;
        *out = &chain;
        ++live;
        return XR_SUCCESS;
    }
    return XR_ERROR_LIMIT_REACHED;
}

XrResult XRAPI_CALL xrDestroySwapchain(XrSwapchain chain) {
    // A picture that never came stays taken. OpenXR lets the chain be destroyed
    // then too, and it is the only way out.
    REQUIRE(active(chain) && (chain->phase == XrSwapchain_T::Free || (imageRefused && chain->phase == XrSwapchain_T::Acquired)));
    // Recreating a swapchain can preserve the tracking token. No sample
    // of the retired images may satisfy a request on the replacement.
    for(auto& frame:runtime.samples)frame={};
    *chain = {};
    --live;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrEnumerateSwapchainImages(XrSwapchain chain, uint32_t capacity, uint32_t* count,
                                               XrSwapchainImageBaseHeader* images) {
    REQUIRE(active(chain) && count);
    *count = 2;
    if (!capacity) return XR_SUCCESS;
    if (capacity < *count) return XR_ERROR_SIZE_INSUFFICIENT;
    REQUIRE(images);
    auto* out = reinterpret_cast<XrSwapchainImageD3D11KHR*>(images);
    for (uint32_t i = 0; i < *count; ++i) {
        REQUIRE(out[i].type == XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR);
        out[i].texture = chain->images[i].Get();
    }
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrAcquireSwapchainImage(XrSwapchain chain, const XrSwapchainImageAcquireInfo* info, uint32_t* index) {
    REQUIRE(active(chain) && chain->phase == XrSwapchain_T::Free && index);
    REQUIRE(!info || info->type == XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO);
    chain->phase = XrSwapchain_T::Acquired;
    if(imageRepeats && chain->nextImage) --chain->nextImage;
    *index = chain->nextImage++ % 2;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrWaitSwapchainImage(XrSwapchain chain, const XrSwapchainImageWaitInfo* info) {
    REQUIRE(active(chain) && chain->phase == XrSwapchain_T::Acquired);
    REQUIRE(info && info->type == XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO);
    ++imagesHandedOut;
    if(const unsigned left=imagesUntilRefusal.load();left && imagesUntilRefusal.fetch_sub(1)==1) {imageRefused=true;return XR_TIMEOUT_EXPIRED;}
    if(const unsigned ms=imageHold.load()) Sleep(ms);
    chain->phase = XrSwapchain_T::Waited;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrReleaseSwapchainImage(XrSwapchain chain, const XrSwapchainImageReleaseInfo* info) {
    REQUIRE(active(chain) && chain->phase == XrSwapchain_T::Waited);
    REQUIRE(!info || info->type == XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO);
    chain->phase = XrSwapchain_T::Free;
    chain->released = true;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrWaitFrame(XrSession session, const XrFrameWaitInfo* info, XrFrameState* out) {
    REQUIRE(active(session) && runtime.running && runtime.phase == Runtime::Idle);
    REQUIRE((!info || info->type == XR_TYPE_FRAME_WAIT_INFO) && out && out->type == XR_TYPE_FRAME_STATE);
#ifdef GW2VR_TEST_HANDOFF
    if(auto deliver=fake::onWait.exchange(nullptr)) deliver();
#endif
#ifdef GW2VR_RIG
    const auto rigWake=rig::waitFrame();
#elif defined(GW2VR_SIM)
    waitDisplay(period);
#elif defined(GW2VR_EYE_AUDIT)
    auditRun.wait();
#ifdef GW2VR_FRAME_AUDIT
    REQUIRE(displayQueue.available());
#endif
#else
    const auto slower=refreshMs.load();
    Sleep(slower ? slower : DWORD(period / 1'000'000));
#endif
    {
        std::lock_guard guard(trackingLock);
        runtime.current = pending;
        auto& h=runtime.current.head;
        if(h.turnSeconds>0) h.yaw+=float(vr::PosePacer::yaw(pending.start,nowMs(),h.turnSeconds));
    }
    runtime.locatedViews = false;
    runtime.phase = Runtime::Waiting;
#ifdef GW2VR_RIG
    rigHead=rigWake.head;
    runtime.predicted=std::max<XrTime>(runtime.predicted+1,rigWake.predicted);
    out->predictedDisplayPeriod=rigWake.period;
#elif defined(GW2VR_EYE_AUDIT)
    runtime.predicted=std::max<XrTime>(runtime.predicted+1,XrTime(nowMs()*1000000.)+period);
    out->predictedDisplayPeriod=period;
#else
    out->predictedDisplayPeriod = period;
#ifdef GW2VR_TEST_HANDOFF
    if(fake::endPaced)out->predictedDisplayPeriod=20'000'000;
#endif
    if(const auto ms=refreshMs.load())out->predictedDisplayPeriod=XrDuration(ms)*1'000'000;
    runtime.predicted += out->predictedDisplayPeriod;
#endif
    out->predictedDisplayTime = runtime.predicted;
    out->shouldRender = runtime.state==XR_SESSION_STATE_SYNCHRONIZED ? XR_FALSE : XR_TRUE;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrBeginFrame(XrSession session, const XrFrameBeginInfo* info) {
    REQUIRE(active(session) && runtime.phase == Runtime::Waiting);
    REQUIRE(!info || info->type == XR_TYPE_FRAME_BEGIN_INFO);
    runtime.phase = Runtime::Drawing;
#ifdef GW2VR_TEST_HANDOFF
    if(auto deliver=fake::onBegin.exchange(nullptr)) deliver();
#endif
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrEndFrame(XrSession session, const XrFrameEndInfo* info) {
    REQUIRE(active(session) && runtime.phase == Runtime::Drawing && info && info->type == XR_TYPE_FRAME_END_INFO);
    REQUIRE(info->displayTime == runtime.predicted && (info->environmentBlendMode == XR_ENVIRONMENT_BLEND_MODE_OPAQUE ||
             (info->environmentBlendMode == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND && info->layerCount == 1 &&
              (info->layers[0]->layerFlags & XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT))));
    REQUIRE(info->layerCount <= 2 && (!info->layerCount || info->layers));
    REQUIRE(!info->layerCount || (runtime.current.head.valid && info->layers[0]));
    fake::Frame observation{runtime.current.token};
    XrSwapchain chains[2]{};
    unsigned eyes = 0;
    for (uint32_t i = 0; i < info->layerCount; ++i) {
        if (info->layerCount == 1 && info->layers[0]->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
            const auto& layer = *reinterpret_cast<const XrCompositionLayerProjection*>(info->layers[0]);
            REQUIRE(runtime.locatedViews && active(layer.space) && layer.space->type == XR_REFERENCE_SPACE_TYPE_LOCAL);
            REQUIRE(layer.viewCount == 2 && layer.views);
            for (uint32_t eye = 0; eye < 2; ++eye) {
                const auto& view = layer.views[eye];
                REQUIRE(view.type == XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW &&
                        matches(view, runtime.expected[eye]) && validImage(view.subImage));
            }
            const auto a = layer.views[0].subImage.swapchain;
            const auto b = layer.views[1].subImage.swapchain;
            REQUIRE(a != b);
            observation.layer = fake::Layer::Projection;
#if !defined(GW2VR_FRAME_AUDIT) && !defined(GW2VR_RIG)
#ifdef GW2VR_EYE_AUDIT
            // The small test runtime samples actual pixels periodically.
            if((projected.load()%vr::audit::Run::hz)==0)
#endif
            { REQUIRE(measure(observation, a, b)); }
#endif
            // EyeAudit owns the full-size captures. A second synchronous
            // read at xrEndFrame stalls the very poses under measurement.
            submittedPixels += uint64_t(a->width) * a->height + uint64_t(b->width) * b->height;
            ++projected;
            break;
        }
        REQUIRE(info->layers[i] && info->layers[i]->type == XR_TYPE_COMPOSITION_LAYER_QUAD);
        const auto& q = *reinterpret_cast<const XrCompositionLayerQuad*>(info->layers[i]);
        REQUIRE(active(q.space) && poseValid(q.pose) && std::isfinite(q.size.width) &&
                std::isfinite(q.size.height) && q.size.width > 0 && q.size.height > 0);
        const auto chain = q.subImage.swapchain;
        REQUIRE(validImage(q.subImage));
        if (info->layerCount == 1) {
            REQUIRE(q.eyeVisibility == XR_EYE_VISIBILITY_BOTH);
            observation.layer = fake::Layer::Mono;
            chains[0] = chain;
            ++mono;
        } else {
            REQUIRE(q.eyeVisibility == XR_EYE_VISIBILITY_LEFT || q.eyeVisibility == XR_EYE_VISIBILITY_RIGHT);
            chains[q.eyeVisibility == XR_EYE_VISIBILITY_LEFT ? 0 : 1] = chain;
            eyes |= (q.eyeVisibility == XR_EYE_VISIBILITY_LEFT) ? 1u : 2u;
        }
    }
    if (info->layerCount == 2) {
        REQUIRE(eyes == 3 && chains[0] != chains[1]);
        observation.layer = fake::Layer::Stereo;
        ++stereo;
    }
    if (!info->layerCount) ++emptyFramesCount;
#ifdef GW2VR_FRAME_AUDIT
    if(info->layerCount) REQUIRE(displayQueue.released());
#endif
#ifdef GW2VR_RIG
    {
        // No read here. The rig copies on the GPU and reads on its own thread.
        rig::Eye eyes[2]{};
        unsigned count=0;
        for(uint32_t i=0;i<info->layerCount && count<2;++i) {
            const XrSwapchainSubImage* image=nullptr;
            if(info->layers[i]->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
                const auto& layer=*reinterpret_cast<const XrCompositionLayerProjection*>(info->layers[i]);
                for(uint32_t eye=0;eye<2;++eye) {
                    const auto& sub=layer.views[eye].subImage;
                    eyes[count++]={sub.swapchain->images[(sub.swapchain->nextImage-1)%2].Get(),sub.imageRect.offset.x,
                        sub.imageRect.offset.y,unsigned(sub.imageRect.extent.width),unsigned(sub.imageRect.extent.height)};
                }
                break;
            }
            image=&reinterpret_cast<const XrCompositionLayerQuad*>(info->layers[i])->subImage;
            const unsigned at=info->layerCount==2 && reinterpret_cast<const XrCompositionLayerQuad*>(info->layers[i])->eyeVisibility==XR_EYE_VISIBILITY_RIGHT;
            eyes[at]={image->swapchain->images[(image->swapchain->nextImage-1)%2].Get(),image->imageRect.offset.x,
                image->imageRect.offset.y,unsigned(image->imageRect.extent.width),unsigned(image->imageRect.extent.height)};
            ++count;
        }
        rig::endFrame(runtime.device.Get(),rig::Layer(int(observation.layer)),eyes,count);
    }
#elif !defined(GW2VR_EYE_AUDIT)
    if (chains[0] && !runtime.current.head.turnSeconds) REQUIRE(measure(observation, chains[0], chains[1]));
#endif
    {
        std::lock_guard guard(trackingLock);
        submitted = observation;
        auto& item = history[unsigned(observation.token) % history.size()];
        if (item.token != observation.token) item = {observation.token};
        const int layer = int(observation.layer);
        ++item.counts[layer];
        item.samples[layer] = observation;
    }
#ifdef GW2VR_RIG
    {static vr::CardWait wait;wait.pair(runtime.device.Get());}
#endif
    runtime.phase = Runtime::Idle;
    ++completed;
#ifdef GW2VR_TEST_HANDOFF
    if(observation.layer==fake::Layer::Projection)
        if(auto deliver=fake::delivery.exchange(nullptr)) deliver();
    if(fake::endPaced)Sleep(35);
#endif
    return XR_SUCCESS;
}

XrResult XRAPI_CALL xrResultToString(XrInstance, XrResult result, char buffer[XR_MAX_RESULT_STRING_SIZE]) {
    REQUIRE(buffer);
    sprintf_s(buffer, XR_MAX_RESULT_STRING_SIZE, "FakeXR result %d", static_cast<int>(result));
    return XR_SUCCESS;
}
} // extern "C"
#ifdef GW2VR_RIG
namespace rig { void beforeSession(LUID adapter) { fake::reset(adapter); } }
#endif
