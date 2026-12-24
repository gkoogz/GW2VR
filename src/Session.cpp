#include "Session.h"
#include "Blit.h"
#include "Project.h"
#include "Theater.h"
#include "Heading.h"
#include "Surround.h"
#include "Scene.h"
#include "VrStage.h"
#include "DeskWindow.h"
#include "host/SystemD3D.h"
#include "FocusNotice.h"
#ifdef GW2VR_SIM
#include "ProbeEyes.h"
#elif defined(GW2VR_LAB)
#include "LabEyes.h"
#endif
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#ifdef GW2VR_LAB
#include "DisplayWait.h"
#include "PointerPace.h"
#include "ImportWindow.h"
#include "StereoGpuTime.h"
#include "WorldBudget.h"
#include "XrVisibility.h"
#endif
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace vr {
namespace {
using namespace std::chrono_literals;

void xr(XrResult result, const char* operation) {
    if (result == XR_ERROR_RUNTIME_UNAVAILABLE)
        throw SessionFailure(SessionEnd::NoRuntime, "No active OpenXR runtime. Start SteamVR and set it as the OpenXR runtime.");
    if (result == XR_ERROR_FORM_FACTOR_UNAVAILABLE)
        throw SessionFailure(SessionEnd::NoHeadset, "Headset unavailable. Connect it to the PC, wake it, then try again.");
    if (result == XR_ERROR_EXTENSION_NOT_PRESENT)
        throw std::runtime_error("The current OpenXR runtime lacks D3D11 support. Try SteamVR.");
    if (result == XR_ERROR_SESSION_LOST || result == XR_ERROR_INSTANCE_LOST || result == XR_SESSION_LOSS_PENDING)
        throw SessionFailure(SessionEnd::Lost, std::string(operation) + " (OpenXR " + std::to_string(result) + ")");
    if (XR_FAILED(result))
        throw std::runtime_error(std::string(operation) + " (OpenXR " + std::to_string(result) + ")");
}
constexpr XrPosef identity{{0, 0, 0, 1}, {0, 0, 0}};

// Anchor the panel in LOCAL space. Only heading is taken from VIEW so tilting
// the head when centering doesn't permanently tilt the game's horizon.
struct Anchor {
    XrVector3f origin{};
    float yaw = 0;
    bool valid = false;
    bool place(XrSpace view, XrSpace local, XrTime when) {
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        xr(xrLocateSpace(view, local, when, &loc), "Locate head");
        constexpr auto mask = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
        if ((loc.locationFlags & mask) != mask) return false;
        const auto& q = loc.pose.orientation;
        yaw = std::atan2(2.f * (q.w*q.y + q.x*q.z), 1.f - 2.f * (q.y*q.y + q.x*q.x));
        origin = loc.pose.position;
        valid = true;
        return true;
    }
    XrPosef pose(const Settings& s) const {
        return {{0, std::sin(yaw * .5f), 0, std::cos(yaw * .5f)},
                {origin.x - s.distance * std::sin(yaw), origin.y + s.height,
                 origin.z - s.distance * std::cos(yaw)}};
    }
    Eye relative(const XrView& in, const Settings& settings) const {
        // Cancel the recentered heading only. Preserve head roll and pitch,
        // the physical eye offsets and the asymmetric FOV of each lens.
        Eye out;
        const auto& q = in.pose.orientation;
        float s = std::sin(yaw * .5f), c = std::cos(yaw * .5f);
        out.orientation[0] = c*q.x - s*q.z;
        out.orientation[1] = c*q.y - s*q.w;
        out.orientation[2] = c*q.z + s*q.x;
        out.orientation[3] = c*q.w + s*q.y;
        const auto& p = in.pose.position;
        float x = p.x - origin.x, z = p.z - origin.z;
        s = std::sin(yaw); c = std::cos(yaw);
        out.position[0] = (c*x - s*z) / settings.worldScale;
        out.position[1] = (p.y - origin.y) / settings.worldScale + (settings.demo ? 1.8f : 0.f);
        out.position[2] = (s*x + c*z) / settings.worldScale;
        out.left = std::tan(in.fov.angleLeft);
        out.right = std::tan(in.fov.angleRight);
        out.up = std::tan(in.fov.angleUp);
        out.down = std::tan(in.fov.angleDown);
        return out;
    }
};

struct Target {
    XrSwapchain swap = XR_NULL_HANDLE;
    std::vector<ComPtr<ID3D11RenderTargetView>> rt;
    unsigned width = 0, height = 0;

    Target()=default;
    Target(const Target&)=delete;
    Target& operator=(const Target&)=delete;
    ~Target() { close(); }
    void exchange(Target& other) noexcept {
        std::swap(swap,other.swap);
        rt.swap(other.rt);
        std::swap(width,other.width);
        std::swap(height,other.height);
    }
    void close() {
        rt.clear();
        if (swap) xrDestroySwapchain(swap);
        swap = XR_NULL_HANDLE;
        width = height = 0;
    }
    void ensure(XrSession session, ID3D11Device* device, DXGI_FORMAT format, unsigned w, unsigned h) {
        if (swap && w == width && h == height) return;
        close();
        width = w;
        height = h;
        XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        ci.format = format;
        ci.faceCount = ci.arraySize = ci.mipCount = ci.sampleCount = 1;
        ci.width = w;
        ci.height = h;
        xr(xrCreateSwapchain(session, &ci, &swap), "Create display surface");
        uint32_t n = 0;
        xr(xrEnumerateSwapchainImages(swap, 0, &n, nullptr), "Count XR textures");
        std::vector<XrSwapchainImageD3D11KHR> images(n, {XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
        xr(xrEnumerateSwapchainImages(swap, n, &n,
           reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data())), "Get XR textures");
        rt.resize(n);
        D3D11_RENDER_TARGET_VIEW_DESC desc{};
        desc.Format = format;
        desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        for (uint32_t i = 0; i < n; ++i)
            check(device->CreateRenderTargetView(images[i].texture, &desc, &rt[i]), "Create XR render view");
    }

    template<class Draw> void draw(Draw render) {
        uint32_t i = 0;
        XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        xr(xrAcquireSwapchainImage(swap, &ai, &i), "Acquire XR texture");
        XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        // On timeout the image is still acquired and cannot be released or drawn.
        // Abort this session and let teardown reclaim the chain if the GPU stalls.
        wi.timeout = 500'000'000; // nanoseconds
        auto waited = xrWaitSwapchainImage(swap, &wi);
        if (waited == XR_TIMEOUT_EXPIRED)
            throw std::runtime_error("Timed out waiting for a headset image. Restart VR.");
        xr(waited, "Wait for XR texture");
        render(rt.at(i).Get());
        XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xr(xrReleaseSwapchainImage(swap, &ri), "Release XR texture");
    }
};

struct Runtime {
    XrInstance instance = XR_NULL_HANDLE;
    XrSession session = XR_NULL_HANDLE;
    XrSpace view = XR_NULL_HANDLE, local = XR_NULL_HANDLE;
    XrSystemProperties props{XR_TYPE_SYSTEM_PROPERTIES};
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    Blit blit;
    Project project;
    Heading heading;
    Surround surround;
    INT gpuPriority{};
    DeskWindow deskWindow;
    bool passthrough{};
    unsigned openings{}; // eyes of this pair with the opening
    void openDesk(ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& seat,const Settings& s) {
        if(s.keyboard && passthrough && deskWindow.init(device.Get()))
            openings+=deskWindow.draw(ctx.Get(),rt,w,h,seat,s.worldScale,s.keyboardPlace);
    }
    FocusWatch focusWatch;
    FocusNotice notice;
    FocusNoticePainter noticePainter;
    // The last thing drawn into an eye, once per eye of every True VR pair.
    void drawNotice(ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& seat,const Settings& s) {
        if(notice.visible() && noticePainter.init(device.Get()))
            noticePainter.draw(ctx.Get(),rt,w,h,seat,s.worldScale,notice.picture());
    }
#ifdef GW2VR_SIM
    ProbeEyes probe;
#elif defined(GW2VR_LAB)
    lab::Eyes materialEyes;
    HudDraw hud;
    WorldBudget budget;
    XrVisibility visibility;
    float cover[2]{1,1};
    WorldSurface sceneBuffer;
    EyeSizePair worldSize{};
    double locateAt{};
#ifndef GW2VR_EYE_AUDIT
    StereoGpuTime gpuTime;
#endif
#ifdef GW2VR_EYE_AUDIT
    lab::EyeAudit theaterAudit;
    lab::EyeTiming timing;
#endif
#endif
    bool surroundReady=false, headingActive=false;
    Scene scene;
    bool sceneReady = false, projectReady = false;
    XrViewConfigurationView sizes[2]{{XR_TYPE_VIEW_CONFIGURATION_VIEW},{XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    // Curved panes in the headset. The pane picture is a private copy, so
    // it survives while the game's own image changes underneath.
    CurvedScreen screen;
    ScreenImage pane;
    MenuFeed::Reader windows;
    uint64_t paneSequence=0;
    float paneX=-1,paneY=-1;
    EyeLimits eyeLimits{};
    EyeSizePair submitted{}, rejected{};
    Target eyes[2];
    Target projected[2];
    ~Runtime() {
        headSample.invalidate();
        if (ctx) { ctx->ClearState(); ctx->Flush(); }
        for (auto& eye : eyes) eye.close();
        for (auto& eye : projected) eye.close();
        if (view) xrDestroySpace(view);
        if (local) xrDestroySpace(local);
        if (session) xrDestroySession(session);
        if (instance) xrDestroyInstance(instance);
    }
    void init(LUID gameAdapter) {
        const char* ext[]{XR_KHR_D3D11_ENABLE_EXTENSION_NAME,XR_KHR_VISIBILITY_MASK_EXTENSION_NAME};
        XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
        strcpy_s(ci.applicationInfo.applicationName, "GW2VR");
        ci.applicationInfo.applicationVersion = 1;
        ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
        ci.enabledExtensionCount = 1;
        ci.enabledExtensionNames = ext;
#ifdef GW2VR_LAB
        if(XrVisibility::available(xrEnumerateInstanceExtensionProperties))ci.enabledExtensionCount=2;
#endif
        auto created=xrCreateInstance(&ci,&instance);
        if(created==XR_ERROR_EXTENSION_NOT_PRESENT && ci.enabledExtensionCount==2) {
            ci.enabledExtensionCount=1;
            created=xrCreateInstance(&ci,&instance);
        }
        xr(created,"Start OpenXR");
#ifdef GW2VR_LAB
        if(ci.enabledExtensionCount==2) {
            PFN_xrVoidFunction function{};
            PFN_xrGetVisibilityMaskKHR mask{};
            static_assert(sizeof mask==sizeof function);
            if(xrGetInstanceProcAddr(instance,"xrGetVisibilityMaskKHR",&function)==XR_SUCCESS){
                std::memcpy(&mask,&function,sizeof function);
                visibility.bind(mask);
            }
        }
#endif
        XrSystemGetInfo si{XR_TYPE_SYSTEM_GET_INFO};
        si.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        XrSystemId sys = XR_NULL_SYSTEM_ID;
        xr(xrGetSystem(instance, &si, &sys), "Find headset");
        xr(xrGetSystemProperties(instance, sys, &props), "Query headset");
        uint32_t viewCount = 0;
        xr(xrEnumerateViewConfigurationViews(instance, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
            2, &viewCount, sizes), "Get headset eye dimensions");
        if (viewCount != 2) throw std::runtime_error("This build requires two headset views.");
        {
            XrEnvironmentBlendMode modes[8]{};
            uint32_t count=0;
            passthrough=XR_SUCCEEDED(xrEnumerateEnvironmentBlendModes(instance,sys,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                                                     8,&count,modes)) &&
                std::find(modes,modes+std::min(count,8u),XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND)!=modes+std::min(count,8u);
        }
        for(unsigned i=0;i<2;++i) {
            const auto& v=sizes[i];
            const auto& g=props.graphicsProperties;
            eyeLimits.recommended[i]={v.recommendedImageRectWidth,v.recommendedImageRectHeight};
            eyeLimits.maximum[i]={std::min(v.maxImageRectWidth,g.maxSwapchainImageWidth),
                                  std::min(v.maxImageRectHeight,g.maxSwapchainImageHeight)};
            if(!eyeLimits.recommended[i].valid() || !eyeLimits.maximum[i].valid())
                throw std::runtime_error("OpenXR returned invalid eye dimensions.");
        }
        PFN_xrGetD3D11GraphicsRequirementsKHR reqFn = nullptr;
        xr(xrGetInstanceProcAddr(instance, "xrGetD3D11GraphicsRequirementsKHR",
            reinterpret_cast<PFN_xrVoidFunction*>(&reqFn)), "Query OpenXR graphics support");
        if (!reqFn) throw std::runtime_error("No D3D11 runtime support.");
        XrGraphicsRequirementsD3D11KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
        xr(reqFn(instance, sys, &req), "Get required graphics adapter");
        if (!sameAdapter(gameAdapter, req.adapterLuid))
            throw SessionFailure(SessionEnd::WrongGpu, "Run Guild Wars 2 and the headset on the same GPU.");

        ComPtr<IDXGIFactory1> factory;
        ComPtr<IDXGIAdapter1> adapter;
        check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "Create DXGI factory");
        for (UINT i = 0; ; ++i) {
            check(factory->EnumAdapters1(i, adapter.ReleaseAndGetAddressOf()), "Find headset GPU");
            DXGI_ADAPTER_DESC1 desc{};
            check(adapter->GetDesc1(&desc), "Read GPU ID");
            if (sameAdapter(desc.AdapterLuid, gameAdapter)) break;
        }
        D3D_FEATURE_LEVEL level{};
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                             D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
        check(gw2vr::createSystemDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 4, &device, &level, &ctx),
            "Create private headset device");
        if (level < req.minFeatureLevel) throw std::runtime_error("GPU feature level below headset minimum.");
        // The game and the headset share one GPU. The game waits at its own
        // frame limit, while a late eye is seen at once as a stutter. Ask
        // for the eyes to go first. A driver may refuse, that is harmless.
        ComPtr<IDXGIDevice> scheduler;
        if(SUCCEEDED(device.As(&scheduler)) && SUCCEEDED(scheduler->SetGPUThreadPriority(5)))
            scheduler->GetGPUThreadPriority(&gpuPriority);
        blit.init(device.Get());
        XrGraphicsBindingD3D11KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};
        binding.device = device.Get();
        XrSessionCreateInfo sc{XR_TYPE_SESSION_CREATE_INFO};
        sc.next = &binding;
        sc.systemId = sys;
        xr(xrCreateSession(instance, &sc, &session), "Create OpenXR session");
        XrReferenceSpaceCreateInfo space{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        space.poseInReferenceSpace = identity;
        space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        xr(xrCreateReferenceSpace(session, &space, &local), "Create room space");
        space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
        xr(xrCreateReferenceSpace(session, &space, &view), "Create head space");

        uint32_t count = 0;
        xr(xrEnumerateSwapchainFormats(session, 0, &count, nullptr), "Count headset formats");
        std::vector<int64_t> formats(count);
        xr(xrEnumerateSwapchainFormats(session, count, &count, formats.data()), "Get headset formats");
        for (auto f : {DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB})
            if (std::find(formats.begin(), formats.end(), f) != formats.end()) { format = f; break; }
        if (format == DXGI_FORMAT_UNKNOWN) throw std::runtime_error("This headset lacks an 8-bit sRGB surface.");
    }

    void prepareProjection(const Settings& s) {
        const auto request=eyeLimits.resolve(s.renderScale,s.eyePixels);
        if(request.sameSize(submitted)) {
            submitted.limited=request.limited;
            rejected={};
            return;
        }
        // Don't allocate again on every display frame after a size failed.
        if(request.sameSize(rejected)) return;
        // No eye image has been acquired yet. Retire any idle flat-screen
        // chains, then replace both projection targets as a single operation.
        // A failed second eye must leave the last good stereo pair intact.
        if(submitted.eye[0].valid()) for(auto& eye:eyes) eye.close();
        auto allocate=[&](const EyeSizePair& pair) {
            Target next[2];
            for(unsigned i=0;i<2;++i)
                next[i].ensure(session,device.Get(),format,pair.eye[i].width,pair.eye[i].height);
            for(unsigned i=0;i<2;++i) projected[i].exchange(next[i]);
            submitted=pair;
        };
        try {
            allocate(request);
            rejected={};
        } catch(const std::runtime_error&) {
            if(FAILED(device->GetDeviceRemovedReason())) throw;
            if(!submitted.eye[0].valid()) {
                // A saved supersampled size may no longer fit at next start.
                const auto fallback=eyeLimits.resolve(.65f);
                if(fallback.eye[0].width>=request.eye[0].width &&
                   fallback.eye[0].height>=request.eye[0].height) throw;
                allocate(fallback);
            }
            rejected=request;
        }
    }

    void prepare(const Settings& s) {
        if (s.surround && s.immersive && !s.demo && !surroundReady && device->GetFeatureLevel()>=D3D_FEATURE_LEVEL_11_0) {
            surround.init(device.Get());
            surroundReady=true;
        }
        if (s.demo && !sceneReady) { scene.init(device.Get()); sceneReady = true; }
        // Before anything is shown. Building it later would be a stutter.
        if (s.focusNotice && s.immersive && !s.demo) noticePainter.init(device.Get());
        if (s.immersive && !s.demo && !projectReady) { project.init(device.Get()); projectReady = true; }
    }

    void sampleHead(uint64_t ticket, XrTime when, const Anchor& anchor, XrViewStateFlags flags) const {
        if (!ticket) return;
        // Locate the head itself at the eye prediction time. Canted views
        // can have different rotations. This optional query must never
        // interrupt ordinary stereo rendering when tracking is unavailable.
        constexpr auto tracked=XR_VIEW_STATE_ORIENTATION_TRACKED_BIT | XR_VIEW_STATE_POSITION_TRACKED_BIT;
        constexpr auto required=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT |
                                XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
        XrSpaceLocation head{XR_TYPE_SPACE_LOCATION};
        const auto stamp=GetTickCount64();
        if ((flags & tracked)!=tracked || xrLocateSpace(view,local,when,&head)!=XR_SUCCESS ||
            (head.locationFlags & required)!=required) {
            headSample.invalidate();
            return;
        }
        const auto& q=head.pose.orientation;
        headSample.publish(ticket,stamp,anchor.yaw,q.x,q.y,q.z,q.w,when);
    }

    // Everything that belongs in front of the finished world, for one eye.
    // Same sheet and seat as the game HUD, whatever the scene is doing.
    void foreground(ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& seat,const Settings& settings,
               VrStage::View stage,bool menus) {
        if(!stage.covered() && !menus) return;
        if(!screen.init(device.Get())) return;
        CurvedScreen::Sheet sheet;
        const auto place=[&] {
            sheet.panel=HudPlacement::fit(float(sheet.width)/sheet.height,settings.hudSize,settings.skillDrop,settings.hudCurve);
            sheet.scale=settings.worldScale;
        };
        if(menus && stage.pane<1 && windows.sheet(sheet)) {
            place();
            sheet.opacity=1-stage.pane;
            screen.sheet(ctx.Get(),rt,w,h,seat,sheet);
        }
        screen.room(ctx.Get(),rt,w,h,seat,settings.worldScale,stage.room);
        if(stage.pane>0 && pane) {
            // These pictures already include the game's UI and Nexus.
            sheet={};
            sheet.image=pane.view();sheet.width=pane.width();sheet.height=pane.height();
            place();
            sheet.opacity=stage.pane;
            sheet.cursorX=paneX;sheet.cursorY=paneY;
            screen.sheet(ctx.Get(),rt,w,h,seat,sheet);
        }
    }
    static void submitEye(XrCompositionLayerProjectionView& out,const XrView& view,const Target& target) {
        out.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
        // The compositor needs the actual predicted LOCAL poses, even
        // though the renderer uses the recentered game coordinate system.
        out.pose = view.pose;
        out.fov = view.fov;
        out.subImage.swapchain = target.swap;
        out.subImage.imageRect.extent = {int32_t(target.width), int32_t(target.height)};
    }

    enum class Views { LostTracking, WaitingForPair, Projected };
    // A head-tracked pair with no live world. The last scene is drawn again
    // at the new pose when it is still valid, otherwise only the room is.
    // This never feeds the camera, the pointer or the geometry handshake.
    Views renderStage(XrTime when,const Anchor& anchor,const Settings& settings,VrStage::View stage,
                      XrCompositionLayerProjectionView (&views)[2]) {
        prepareProjection(settings);
        XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
        locate.viewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        locate.displayTime=when;
        locate.space=local;
        XrViewState flags{XR_TYPE_VIEW_STATE};
        XrView poses[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
        uint32_t count=0;
        xr(xrLocateViews(session,&locate,&flags,2,&count,poses),"Locate eyes");
        constexpr auto valid=XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT;
        if(count!=2 || (flags.viewStateFlags & valid)!=valid) return Views::LostTracking;
        const Eye seats[]{anchor.relative(poses[0],settings),anchor.relative(poses[1],settings)};
        notice.follow(seats[0],seats[1],settings.worldScale,when,GetTickCount64());
        // The room hides an exact amount of the scene. Skip a scene that
        // could not be seen at all, for example under a loading picture.
        bool scene=false;
#if defined(GW2VR_LAB) && !defined(GW2VR_SIM)
        scene=stage.room<1 && materialEyes.hold(seats[0],seats[1]);
        const bool adaptive=scene && settings.adaptiveWorld && materialEyes.canResolveWorld();
        const bool scaled=adaptive && budget.percent()<100 && budget.world().eye[0].valid() &&
            sceneBuffer.prepare(device.Get(),format,budget.world());
#endif
        if(!scene) stage.room=1;
        for(unsigned i=0;i<2;++i) {
            auto& target=projected[i];
            const unsigned w=target.width,h=target.height;
            target.draw([&](ID3D11RenderTargetView* rt) {
#if defined(GW2VR_LAB) && !defined(GW2VR_SIM)
                if(scene) {
                    auto eye=seats[i];
                    if(settings.lockHeading) materialEyes.align(eye);
                    materialEyes.lensCover(i,visibility.forEye(session,i,poses[i].fov));
                    materialEyes.draw(ctx.Get(),rt,w,h,eye,i,nullptr,0,nullptr,nullptr,nullptr,settings.worldScale,
                                      scaled?sceneBuffer.get(i):WorldSurface::Target{});
                } else
#endif
                {
                    constexpr float black[]{0,0,0,1};
                    ctx->ClearRenderTargetView(rt,black);
                }
                foreground(rt,w,h,seats[i],settings,stage,false);
                openDesk(rt,w,h,seats[i],settings);
                drawNotice(rt,w,h,seats[i],settings);
            });
            submitEye(views[i],poses[i],target);
        }
        ctx->Flush();
        return Views::Projected;
    }

    Views renderViews(XrTime when, const Anchor& anchor, const Settings& settings, Sample& frame,Bridge& bridge,
                     XrCompositionLayerProjectionView (&views)[2], float& coverage, uint64_t ticket,
                     [[maybe_unused]] bool geometrySelected,
                     [[maybe_unused]] VrStage::View stage={}) {
        // Import the previous frame and adopt prepared resources before
        // locating the eyes, so rendering uses the latest predicted pose.
#ifdef GW2VR_SIM
        (void)bridge;
        const int diagnostic=sim::probePose();
        probe.prepare(device.Get(),ctx.Get(),frame);
#elif defined(GW2VR_LAB)
#ifdef GW2VR_EYE_AUDIT
        lab::EyeTiming::Scope trace(timing,ctx.Get());
#endif
        const bool inspecting=materialEyes.prepare(device.Get(),ctx.Get(),frame.info,bridge,settings.lockHeading,
                                                  settings.cameraOrigin,geometrySelected);
        if(!inspecting)hud.interrupt();
        auto overlay=inspecting ? hud.prepare(ctx.Get(),frame,settings,GetTickCount64()) : HudDraw::Pair{};
        lab::eyeMark(2);
        locateAt=CameraTrack::now();
#else
        (void)bridge;
#endif
        prepareProjection(settings);
        XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
        locate.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        locate.displayTime = when;
        locate.space = local;
        XrViewState flags{XR_TYPE_VIEW_STATE};
        XrView poses[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
        uint32_t count = 0;
        xr(xrLocateViews(session, &locate, &flags, 2, &count, poses), "Locate eyes");
        constexpr auto valid = XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT;
        if (count != 2 || (flags.viewStateFlags & valid) != valid) return Views::LostTracking;
#ifdef GW2VR_LAB
        // Remember only the projection envelope for the next seat
        // calibration. Pose prediction stays on the current display frame.
        materialEyes.optics(StereoFraming::from(poses[0].fov.angleDown,poses[0].fov.angleUp,
                                                  poses[1].fov.angleDown,poses[1].fov.angleUp,
                                                  std::min(poses[0].fov.angleLeft,poses[1].fov.angleLeft),
                                                  std::max(poses[0].fov.angleRight,poses[1].fov.angleRight)));
        // Always pump the importer above. A new zone may have a complete
        // game depth image for many frames before a native pair is ready.
        if(geometrySelected && !inspecting && !settings.demo) {
            heading.reset();
            surround.reset();
            headSample.invalidate();
            return Views::WaitingForPair;
        }
#endif
        sampleHead(ticket,when,anchor,flags.viewStateFlags);
        // Stamp the pair before copying metadata for the late cursor.
        // Both eyes must animate the wedge at the same instant, even
        // when they use the same game packet as the previous pair.
        frame.info.pointerPhase=float((when%6400000000LL)*(6.283185307179586/6400000000.));
        Theater theater;
#ifdef GW2VR_LAB
        // Locate both eyes first. Carry only metadata and a depth view
        // into the pair. Repeated packets retain the original hand and
        // range, never a correction calculated for the preceding pair.
        Sample pointer;
        if(inspecting) {
            const auto left=anchor.relative(poses[0],settings);
            const auto right=anchor.relative(poses[1],settings);
            notice.follow(left,right,settings.worldScale,when,GetTickCount64());
            if(materialEyes.orbiting()) materialEyes.locateOrbit(left,right);
            auto rig=materialEyes.locateHand(left,right,frame.info.generation);
            // Use the same transform on the game, input and stereo paths.
            // A missed HUD capture must not change the angular mouse field.
            if(settings.worldCursor && frame.info.height) {
                // Keep the near surface through a missed HUD frame, menu
                // transition or world hit. Physical hand coordinates are
                // independent of the projected pixel used by the game.
                if(!overlay.panel.halfWidth)
                    overlay.panel=HudPlacement::fit(float(frame.info.width)/frame.info.height,
                        settings.hudSize,settings.skillDrop,settings.hudCurve);
                overlay.aim(frame.info,left,right);
                if(rig.time && settings.gameHud)
                    rig.ui=PointerPanel::locate(overlay.panel,left,right,settings.worldScale);
            }
            pointerRig.store(rig);
            if(settings.worldCursor) {
                pointer.info=frame.info;
                // The game samples its mouse once per frame. Read the hand
                // again for this pair, so the pointer keeps the headset's
                // rate. Clicks still use the game's own queue.
                float u,v;
                const auto now=livePointer.load();
                if(now && pointer.info.mapped && pointer.info.grid &&
                   now(pointer.info.generation,u,v)) {
                    pointer.info.grid.x=u;pointer.info.grid.y=v;
                }
                // The original hand owns GUI pixels. A panel can be
                // clickable even when the projected terrain is behind
                // the eye or no longer has a valid depth sample.
                if(!settings.gameHud)pointer.info.grid.route=PointerRoute::FromOverlay;
                if(overlay.onControl(pointer.info) ||
                   (pointer.info.grid.route!=PointerRoute::Panel && locatePointer(pointer.info,rig,GetTickCount64()))) {
                    pointer.depth=frame.depth;
                } else pointer.info.mapped=false;
            }
        } else pointerRig.store({});
        // Live Depth has its own stable frame independent of desk rotation.
        if(!inspecting && !settings.demo && frame.info.height)
            theater.fit(anchor.relative(poses[0],settings),anchor.relative(poses[1],settings),
                        settings.worldScale,float(frame.info.width)/frame.info.height);
#endif
        const bool seated=theater.aperture.valid();
        const bool useHistory=!seated && settings.surround && !settings.demo && surroundReady
#ifdef GW2VR_SIM
            && diagnostic<0
#elif defined(GW2VR_LAB)
            && !inspecting
#endif
            ;
        const auto now=GetTickCount64();
        if (useHistory) surround.remember(ctx.Get(),frame,now);
        else surround.reset();
        if(!settings.lockHeading || settings.demo || seated) heading.reset();
#ifdef GW2VR_LAB
        // Select a *pair* before acquiring the first eye. Don't change
        // swapchains or the projected FOV to relieve fragment pressure.
        const bool adaptive=inspecting && geometrySelected && settings.adaptiveWorld &&
            materialEyes.canResolveWorld();
        budget.configure(submitted,eyeLimits,adaptive,frame.info.generation,GetTickCount64());
        bool scaled=adaptive && budget.percent()<100 &&
            sceneBuffer.prepare(device.Get(),format,budget.world());
        if(!adaptive || budget.percent()==100)sceneBuffer={};
        worldSize=scaled ? budget.world() : submitted;
#ifndef GW2VR_EYE_AUDIT
        if(inspecting && geometrySelected)
            gpuTime.start(ctx.Get(),frame.info.generation,budget.revision(),adaptive?GetTickCount64():0);
#endif
#endif
        for (unsigned i = 0; i < 2; ++i) {
            auto& target = projected[i];
            const unsigned w=target.width,h=target.height;
            Eye eye = seated ? theater.eyes[i] : anchor.relative(poses[i], settings);
#if defined(GW2VR_SIM) || defined(GW2VR_LAB)
            const auto recordedEye=eye;
#endif
            const bool desk=settings.desk && std::isfinite(frame.info.deskYaw);
            headingActive = !seated && settings.lockHeading && !settings.demo &&
                (desk ? Heading::desk(frame.info.camera,frame.info.deskYaw,eye) : heading.align(frame.info.camera,eye));
            coverage += .5f * (settings.demo ? 1.f : rotationCoverage(eye, seated?theater.aperture:frame.info.lens));
            target.draw([&](ID3D11RenderTargetView* rt) {
#ifdef GW2VR_SIM
                if(diagnostic>=0) {
                    probe.draw(ctx.Get(),rt,w,h,recordedEye,i,diagnostic);
                    return;
                }
#elif defined(GW2VR_LAB)
                if(inspecting) {
                    // Native geometry uses its own capture camera. Never
                    // apply the orientation of a later live frame to it.
                    auto materialEye=recordedEye;
                    if(settings.lockHeading) headingActive=materialEyes.align(materialEye);
                    else materialEyes.unlockHeading();
                    const auto& a=poses[0].pose.position;
                    const auto& b=poses[1].pose.position;
                    const float halfIpd=.5f*std::hypot(b.x-a.x,b.y-a.y,b.z-a.z)/settings.worldScale;
                    // The angular mask comes from this eye's actual
                    // projection. Never trim evidence or reference surfaces.
                    const auto* visible=geometrySelected ? visibility.forEye(session,i,poses[i].fov):nullptr;
                    cover[i]=materialEyes.lensCover(i,visible);
                    materialEyes.draw(ctx.Get(),rt,w,h,materialEye,i,settings.worldCursor ? &pointer : nullptr,
                                      i?halfIpd:-halfIpd,&hud,&overlay,&recordedEye,settings.worldScale,
                                      scaled?sceneBuffer.get(i):WorldSurface::Target{});
                    foreground(rt,w,h,recordedEye,settings,stage,settings.menus);
                    openDesk(rt,w,h,recordedEye,settings);
                    drawNotice(rt,w,h,recordedEye,settings);
                    return;
                }
#endif
                if (settings.demo) scene.draw(ctx.Get(), rt, w, h, eye);
                else {
                    const bool filled=useHistory && surround.draw(ctx.Get(),rt,w,h,eye,frame,now);
                    project.draw(ctx.Get(), rt, w, h, eye, frame, settings.hud, settings.cursor,filled,
                                 theater.aperture,settings.worldScale,theater.center);
#ifdef GW2VR_EYE_AUDIT
                    if(seated && settings.hud && settings.cursor)
                        theaterAudit.theater(ctx.Get(),rt,i,frame.info,eye,theater.aperture);
#endif
                }
            });
            submitEye(views[i],poses[i],target);
        }
#if defined(GW2VR_LAB) && !defined(GW2VR_EYE_AUDIT)
        gpuTime.finish(ctx.Get());
#endif
#ifdef GW2VR_EYE_AUDIT
        timing.beforeFlush();
#endif
        ctx->Flush();
#ifdef GW2VR_EYE_AUDIT
        timing.afterFlush();
#endif
        return Views::Projected;
    }
};
} // namespace

Session::~Session() { requestStop(); join(); }
void Session::join() { if (worker_.joinable()) worker_.join(); }

void Session::start(LUID adapter, const Settings& settings) {
    if (active_) return;
    join();
    headSample.invalidate();
    bridge.reset();
    menus.reset();
    configure(settings);
    {
        std::lock_guard guard(lock_);
        state_ = {};
        state_.message = "Connecting to OpenXR...";
    }
    center_ = true;
    stop_ = false;
    active_ = true;
    try {
        worker_ = std::thread(&Session::run, this, adapter);
    } catch (...) {
        active_ = false;
        throw;
    }
}

void Session::configure(const Settings& settings) {
    std::lock_guard guard(lock_);
    settings_ = settings;
    settings_.clamp();
}
Status Session::status() {
    std::lock_guard guard(lock_);
    return state_;
}
void Session::message(const std::string& m, bool error, SessionEnd end) {
    std::lock_guard guard(lock_);
    state_.message = m;
    state_.error = error;
    state_.end = end;
}

void Session::run(LUID adapter) {
    try {
        // Mostly waiting. When a display slot opens it must not queue
        // behind the game's worker threads.
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_HIGHEST);
        Runtime r;
        r.init(adapter);
#ifdef GW2VR_LAB
        lab::DisplayWait displayWait; // joined before Runtime releases the session
        StereoPacing stereoPacing;
        [[maybe_unused]] ImportWindow importWindow;
        unsigned lastScene=0;
#endif
        Settings s;
        {
            std::lock_guard guard(lock_);
            state_.headset = r.props.systemName;
            state_.eyeLimits = r.eyeLimits;
            state_.passthrough = r.passthrough;
            s = settings_;
        }
        r.prepare(s);
        message("Waiting for headset...");
        bool running = false, closing = false, done = false, presenting = false;
        auto deadline = std::chrono::steady_clock::time_point::max();
        Bridge::Reader reader;
        TravelScreen travel;
        VrStage stage;
        bool wasLive=false,entered=false;
        uint64_t focusLostAt=0;
        Anchor anchor;
        uint64_t lastSequence = 0, lastWorldGeneration = 0;
        Settings previous{};
        bool wasStereo = false;
        while (!done) {
            for (;;) {
                XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
                auto result = xrPollEvent(r.instance, &event);
                if (result == XR_EVENT_UNAVAILABLE) break;
                xr(result, "Poll headset");
                if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING)
                    throw SessionFailure(SessionEnd::Lost, "OpenXR closed. Reconnect your headset and try again.");
                if (event.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) recenter();
#ifdef GW2VR_LAB
                if(event.type==XR_TYPE_EVENT_DATA_VISIBILITY_MASK_CHANGED_KHR) {
                    const auto& mask=reinterpret_cast<const XrEventDataVisibilityMaskChangedKHR&>(event);
                    if(mask.session==r.session && mask.viewConfigurationType==XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO)
                        r.visibility.invalidate(mask.viewIndex);
                }
#endif
                if (event.type != XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) continue;
                auto& change = reinterpret_cast<const XrEventDataSessionStateChanged&>(event);
                if (change.session != r.session) continue;
                // SteamVR may present both eyes for minutes in VISIBLE
                // before granting XR controller focus. Our culling camera
                // follows VIEW, independently of the XR action system.
                // Physical controls still require the foreground GW2 client.
                presenting = change.state == XR_SESSION_STATE_VISIBLE ||
                             change.state == XR_SESSION_STATE_FOCUSED;
                if (!presenting) headSample.invalidate();
                switch (change.state) {
                case XR_SESSION_STATE_READY: {
                    XrSessionBeginInfo bi{XR_TYPE_SESSION_BEGIN_INFO};
                    bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    xr(xrBeginSession(r.session, &bi), "Begin headset session");
                    running = true;
                    capture_ = true;
                    message("Waiting for the first game frame...");
                    break;
                }
                case XR_SESSION_STATE_STOPPING:
                    capture_ = false;
                    if (running) xr(xrEndSession(r.session), "End headset session");
                    running = false;
                    done = true;
                    break;
                case XR_SESSION_STATE_EXITING: done = true; break;
                case XR_SESSION_STATE_LOSS_PENDING: throw SessionFailure(SessionEnd::Lost, "Headset disconnected. Start VR again.");
                default: break;
                }
            }
            if (done || (stop_ && !running)) break;
            if (!running) { std::this_thread::sleep_for(12ms); continue; }
            if (stop_ && !closing) {
                closing = true;
                message("Stopping...");
                xr(xrRequestExitSession(r.session), "Request stop");
                deadline = std::chrono::steady_clock::now() + 1500ms;
                continue;
            }
            if (closing && std::chrono::steady_clock::now() >= deadline) break;
            {
                std::lock_guard guard(lock_);
                s = settings_;
            }
            r.prepare(s);
#ifdef GW2VR_LAB
            r.materialEyes.retireIfClosed();
#endif
            XrFrameState time{XR_TYPE_FRAME_STATE};
#ifdef GW2VR_EYE_AUDIT
            r.timing.startFrame();
#endif
#ifdef GW2VR_LAB
            const auto allowImport=[&] {
                return s.immersive && !s.demo && geometrySelected_.load() && presenting &&
                    !closing && !stop_ && !center_ && r.materialEyes.acceptsEarlyPacket();
            };
            xr(displayWait.wait(r.session,time,allowImport(),[&] {
                if(allowImport()) r.materialEyes.afterProjection(r.device.Get(),r.ctx.Get());
            }),"Wait for display");
#else
            XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
            xr(xrWaitFrame(r.session, &wait, &time), "Wait for display");
#endif
            XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
            xr(xrBeginFrame(r.session, &begin), "Begin XR frame");
#ifdef GW2VR_LAB
            r.locateAt=0;
            const auto begun=CameraTrack::now();
#endif
            XrCompositionLayerQuad quads[2]{};
            XrCompositionLayerProjectionView views[2]{};
            XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
            // projected means a live world. staged is a head-tracked pair
            // that shows the map, a loading picture or a held scene.
            bool projected = false, staged = false, trackingLost = false, waitingForGame = false;
            r.openings=0;
            const bool geometrySelected=s.immersive && !s.demo && geometrySelected_.load();
            const HWND gameWindow=gameWindow_.load();
            const auto focusNow=GetTickCount64();
            const auto focus=r.focusWatch.step(gameWindow!=nullptr,gameWindow?Foreground::read(gameWindow):Foreground{},focusNow);
            focus_=focus;
            if(const auto watchdog=focusWatchdog.load())watchdog(focusNow);
            if(focus.lost)focusLostAt=focusNow;
#ifdef GW2VR_LAB
            lab::backgroundGame=focus.lost;
#endif
            bool worldReady=false;
            float coverage = 0;
            const XrCompositionLayerBaseHeader* layers[2]{};
            XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
            end.displayTime = time.predictedDisplayTime;
            end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
            end.layers = layers;
            auto ticket=headSample.ticket();
            if (ticket && (!presenting || !time.shouldRender || closing || stop_ || center_ || s.demo || !s.immersive)) {
                headSample.invalidate();
                ticket=0;
            }
            if (time.shouldRender && !closing) {
                const bool recenter=center_.exchange(false);
                if (recenter) {
                    headSample.invalidate();
                    ticket=0;
                    r.heading.reset();
#ifdef GW2VR_LAB
                    r.materialEyes.recenter();
#endif
                }
                if (recenter && !anchor.place(r.view, r.local, time.predictedDisplayTime)) {
                    anchor.valid = false;
                    center_ = true;
                    message("Waiting for headset tracking...");
                }
#ifdef GW2VR_EYE_AUDIT
                lab::stage(1);
#endif
                reader.update(bridge, r.device.Get(), r.ctx.Get(),s.staticSource,geometrySelected);
#ifdef GW2VR_EYE_AUDIT
                lab::stage(2);
#endif
                const Sample& frame = reader.frame;
                const bool camera=geometrySelected && frame.info.cameraOnly;
                const bool source=camera || (frame.color && frame.world && frame.depth);
                waitingForGame=!s.demo && !frame.color && !camera;
                if(!s.immersive || !source || !frame.info.lens.valid() || s.demo ||
                   frame.info.generation!=lastWorldGeneration) {
                    r.heading.reset(); r.surround.reset();
#ifdef GW2VR_LAB
                    r.materialEyes.missingProjection(!s.immersive,s.lockHeading);
#endif
                }
                lastWorldGeneration=frame.info.generation;
                VrStage::View look{};
                if(geometrySelected && anchor.valid) {
                    const auto now=GetTickCount64();
                    bool scene=false;
#if defined(GW2VR_LAB) && !defined(GW2VR_SIM)
                    scene=r.materialEyes.canHold();
                    r.windows.update(menus,r.device.Get(),r.ctx.Get());
#endif
                    look=stage.step({frame.info.panel,!!frame.color,frame.info.panelOpen,travel.sequence!=0,
                                     wasLive,scene,now,focus.lost,focus.minimised});
                    r.notice.step({s.focusNotice,entered,focus.lost,focus.minimised,now});
                    if(stage.takesImage()) {
                        if(r.paneSequence!=frame.info.sequence && r.pane.store(r.device.Get(),r.ctx.Get(),frame.color.Get())) {
                            r.paneSequence=frame.info.sequence;
                            if(frame.info.panel==GamePanel::Loading)
                                travel.presented(frame.info.width,frame.info.height,frame.info.sequence,now);
                        }
                        r.paneX=frame.info.cursorX;r.paneY=frame.info.cursorY;
                    } else r.paneX=r.paneY=-1;
                } else {
                    stage.reset();
                    r.notice.reset();
                    r.pane.reset();
                    r.paneSequence=0;
                    entered=false;
                }
                if (anchor.valid && (s.demo || (s.immersive && frame.info.lens.valid() &&
                    frame.info.zFar > 0 && source))) {
                    const auto result=r.renderViews(end.displayTime,anchor,s,reader.frame,bridge,views,coverage,ticket,
                                                    geometrySelected,look);
                    trackingLost=result==Runtime::Views::LostTracking;
                    projected=result==Runtime::Views::Projected;
                    worldReady=!trackingLost && !s.demo;
                    if (trackingLost) headSample.invalidate();
                }
                // Keep consuming arriving frames while the game prepares the
                // next pair. Report worldReady independently of what is shown.
                bool ready=projected,materialsReady=true;
#ifdef GW2VR_LAB
                // The first calibration can render but fail on the first
                // refresh if the map's arrival zoom was still moving.
                if(travel.sequence && lab::continuous && !lab::panorama) {
                    ready=ready && lab::shown.load()>=2;
                    if(ready) materialsReady=r.materialEyes.arrivalMaterialsReady();
                }
#endif
                const bool hold=travel.hold(geometrySelected,ready,!!frame.color,
                                            frame.info.panel,GetTickCount64(),materialsReady);
                // The live pair is complete but still covered by the loading
                // picture. Nothing may treat it as visible.
                if (hold && projected) {projected=false;staged=true;}
                // Once there was something to see, never leave the headset
                // empty while the game stalls or changes worlds.
                entered=geometrySelected && (entered || projected || staged || r.pane);
                if (entered && !projected && !staged && !trackingLost && anchor.valid) {
                    const auto result=r.renderStage(end.displayTime,anchor,s,look,views);
                    trackingLost=result==Runtime::Views::LostTracking;
                    staged=result==Runtime::Views::Projected;
                }
                wasLive=projected;
                if (projected || staged) {
                    projection.space = r.local;
                    projection.viewCount = 2;
                    projection.views = views;
                    // Blend only when both eyes of this very pair carry the
                    // opening. Every other picture stays opaque.
                    if(r.openings==2) {
                        projection.layerFlags=XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
                        end.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND;
                    }
                    layers[0] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&projection);
                    end.layerCount = 1;
                }
                if (!projected) headSample.invalidate();
                if (!projected && !staged && !geometrySelected && !trackingLost && anchor.valid && frame.color) {
                    const auto& lim = r.props.graphicsProperties;
                    const auto& f = frame.info;
                    const unsigned width=f.width, height=f.height;
                    const float scale = std::min({1.f, float(lim.maxSwapchainImageWidth) / width,
                                                   float(lim.maxSwapchainImageHeight) / height});
                    const unsigned w = std::max(1u, unsigned(width * scale));
                    const unsigned h = std::max(1u, unsigned(height * scale));
                    bool stereo = !s.immersive && s.stereo && s.strength > 0 && f.zFar > 0 && lim.maxLayerCount >= 2;
                    // The compositor can reuse the last released images between game frames.
                    // Placement changes need only new poses, not another shader pass.
                    bool redraw = lastSequence != f.sequence || wasStereo != stereo ||
                                  previous.cursor != s.cursor || previous.strength != s.strength ||
                                  previous.focus != s.focus;
                    end.layerCount = stereo ? 2 : 1;
                    for (uint32_t i = 0; i < end.layerCount; ++i) {
                        auto& eye = r.eyes[i];
                        eye.ensure(r.session, r.device.Get(), r.format, w, h);
                        BlitParams p;
                        p.eye = stereo ? (i == 0 ? -1.f : 1.f) : 0.f;
                        p.strength = s.strength;
                        p.focus = s.focus;
                        p.zFar = stereo ? f.zFar : 0.f;
                        if (s.cursor) { p.cursorX = f.cursorX; p.cursorY = f.cursorY; }
                        p.outputSrgb = true;
                        if (redraw) {
                            r.ctx->ClearState();
                            eye.draw([&](ID3D11RenderTargetView* rt) {
                                r.blit.draw(r.ctx.Get(), rt, w, h, frame.color.Get(), stereo ? frame.depth.Get() : nullptr,
                                            stereo ? frame.world.Get() : nullptr, p);
                            });
                        }
                        auto& q = quads[i];
                        q.type = XR_TYPE_COMPOSITION_LAYER_QUAD;
                        q.space = r.local;
                        q.eyeVisibility = stereo ? (i == 0 ? XR_EYE_VISIBILITY_LEFT : XR_EYE_VISIBILITY_RIGHT)
                                                 : XR_EYE_VISIBILITY_BOTH;
                        q.subImage.swapchain = eye.swap;
                        q.subImage.imageRect.extent = {int32_t(w), int32_t(h)};
                        q.pose = anchor.pose(s);
                        q.size = {s.width, s.width * float(height) / width};
                        layers[i] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&q);
                    }
                    if (redraw) {
                        r.ctx->Flush();
                        lastSequence = f.sequence;
                        previous = s;
                        wasStereo = stereo;
                    }
                }
            }
#ifdef GW2VR_EYE_AUDIT
            lab::stage(16);
#endif
#ifdef GW2VR_LAB
            // Both swapchain images have been released. Detach this
            // pair's counters before a new packet can populate the next.
            StereoPacing::Work work;
            work.packet=r.materialEyes.takeImport();
            const auto rendered=CameraTrack::now();
            auto submitting=rendered;
#ifndef GW2VR_EYE_AUDIT
            const auto world=projected && geometrySelected?reader.frame.info.generation:0;
            if(importWindow.open(world,rendered,float(time.predictedDisplayPeriod)*1.e-6f,
                                 float(rendered-begun),work.packet.upload) && allowImport() &&
               r.materialEyes.afterProjection(r.device.Get(),r.ctx.Get())) {
                submitting=CameraTrack::now();
                work.launch=float(submitting-rendered);
            }
#endif
#endif
            xr(xrEndFrame(r.session, &end), "Submit XR frame");
#ifdef GW2VR_EYE_AUDIT
            r.timing.submitFrame();
#endif
#ifdef GW2VR_LAB
            r.materialEyes.submitted(projected && geometrySelected);
            if(!projected) lab::shown=0;
            StereoPacing::Report window{};
            const auto submitted=CameraTrack::now();
            work.prediction=double(time.predictedDisplayTime)*1.e-6;
            work.age=lab::ageMs.load();
            if(r.locateAt>=begun && r.locateAt<=rendered) {
                work.prepare=float(r.locateAt-begun);
                work.eyes=float(rendered-r.locateAt);
                work.submit=float(submitted-submitting);
            }
#ifndef GW2VR_EYE_AUDIT
            importWindow.finish(submitted,work.submit,work.launch);
            work.gpu=r.gpuTime.take();
            // While another program has the GPU, a slow pair says nothing
            // about our own cost. Let old timings drain after the return.
            const bool ownLoad=!focusLostAt || GetTickCount64()-focusLostAt>500;
            if(projected && geometrySelected && ownLoad && r.worldSize.sameSize(r.budget.world()))
                r.budget.sample(GetTickCount64(),float(time.predictedDisplayPeriod)*1.e-6f,work.gpu,r.gpuTime.tag(),r.gpuTime.pixels());
#endif
            const bool report=stereoPacing.pair(window,submitted,
                float(time.predictedDisplayPeriod)*1.e-6f,reader.frame.info.generation,
                projected && geometrySelected?lab::shown.load():0u,
                s.cameraOrigin?0.f:lab::fittedBack.load(),lab::fittedHeight.load(),
                r.materialEyes.boomContact(),r.materialEyes.lightReuses(),work);
            if(projected && geometrySelected && geometrySelected_.load() && presenting &&
               !closing && !stop_ && !center_)
                r.materialEyes.afterProjection(r.device.Get(),r.ctx.Get());
            if(!time.shouldRender && !closing) {
                std::lock_guard guard(lock_);
                state_.message="Headset display paused";
                state_.asleep=true;
                state_.worldReady=state_.projected=state_.stereo=state_.stage=state_.headingActive=false;
                state_.remembered=0;
                state_.coverage=0;
                continue;
            }
#endif
            if (trackingLost || !anchor.valid || (waitingForGame && !staged)) {
                std::lock_guard guard(lock_);
                state_.asleep = false;
                state_.message = waitingForGame ? "Waiting for a fresh game frame..." : "Waiting for headset tracking...";
                state_.worldReady = state_.projected = state_.stereo = state_.stage = false;
                state_.headingActive = false;
                state_.remembered = 0;
                state_.coverage = 0;
            } else if (end.layerCount) {
                std::lock_guard guard(lock_);
                state_.asleep = false;
                state_.projected = projected;
                state_.stage = staged;
                state_.worldReady = worldReady;
                state_.headingActive = projected && r.headingActive;
                state_.remembered = projected ? r.surround.count() : 0;
                state_.stereo = projected || staged || end.layerCount == 2;
                state_.coverage = coverage;
                const Lens lens = reader.frame.info.lens;
                state_.horizontalFov = 114.59156f * std::atan(lens.tanX);
                state_.verticalFov = 114.59156f * std::atan(lens.tanY);
                state_.message = projected ? (s.demo ? "Courtyard active" : "Immersive view active") :
                    (s.immersive ? "Screen fallback - waiting for world, camera and depth" :
                        (state_.stereo ? "Depth stereo active" : "Virtual screen active"));
#ifdef GW2VR_LAB
                if(report) {
                    state_.pacing=window;
#ifndef GW2VR_EYE_AUDIT
                    state_.gpuQueries=r.gpuTime.counts();
                    state_.gpuParts=r.gpuTime.takeParts();
                    state_.gpuPriority=r.gpuPriority;
#endif
                }
                if(!geometrySelected || !projected) state_.pacing={};
                if(geometrySelected && !projected) {
                    state_.message=worldReady ? "True VR Mode | Preparing both eyes" : "True VR Mode | Waiting for the world";
                } else if(lab::shown) {
                    state_.message=lab::continuous ? "Material Lab active" : "Material Lab capture active";
                    state_.headingActive=state_.headingActive && lab::avatarActive;
                }
#endif
                const auto& output = projected || staged ? r.projected[0] : r.eyes[0];
                state_.width = output.width;
                state_.height = output.height;
                ++state_.presented;
                if(const float ms=float(time.predictedDisplayPeriod)*1.e-6f; ms>1 && ms<100)
                    state_.displayMs=state_.displayMs>0 ? std::min(state_.displayMs,ms) : ms;
#ifdef GW2VR_LAB
                if(work.gpu>0) state_.gpuMs=state_.gpuMs>0 ? state_.gpuMs+.2f*(work.gpu-state_.gpuMs) : work.gpu;
                if(projected && geometrySelected) {
                    state_.sceneAge=work.age;
                    if(const unsigned scene=lab::shown.load();scene && scene!=lastScene) {lastScene=scene;++state_.scenes;}
                }
#endif
                if (staged) {
                    ++state_.stagePairs;
                    for (const auto& view:views) {
                        const auto size=view.subImage.imageRect.extent;
                        state_.stagePixels+=uint64_t(size.width)*uint64_t(size.height);
                    }
                }
                if (projected) {
                    state_.submitted=r.submitted;
#ifdef GW2VR_LAB
                    state_.worldSize=geometrySelected ? r.worldSize : EyeSizePair{};
                    state_.lensCoverage=.5f*(r.cover[0]+r.cover[1]);
                    for(unsigned i=0;i<2;++i) state_.lensMask[i]=r.visibility.report(i);
#endif
                    state_.resizeFailed=r.rejected.eye[0].valid();
                    ++state_.projectionPairs;
                    for (unsigned i=0;i<2;++i) {
                        const auto& view=views[i];
                        const auto& f=view.fov;
                        state_.headsetFov[i]={f.angleLeft,f.angleRight,f.angleUp,f.angleDown};
                        const auto size = view.subImage.imageRect.extent;
                        state_.projectionPixels += uint64_t(size.width) * uint64_t(size.height);
                    }
                }
            }
        }
        message("Stopped", false, stop_ ? SessionEnd::Stopped : SessionEnd::Closed);
    } catch (const SessionFailure& e) {
        message(e.what(), true, e.end);
    } catch (const std::exception& e) {
        message(e.what(), true, SessionEnd::Failed);
    } catch (...) {
        message("Unexpected headset failure", true, SessionEnd::Failed);
    }
    capture_ = false;
    focus_ = FocusWatch::State{};
#ifdef GW2VR_LAB
    lab::backgroundGame=false;
#endif
    active_ = false;
}
} // namespace vr
