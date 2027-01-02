#include "Session.h"
#include "TrueDepth.h"
#ifdef GW2VR_TEST_MAP_CHECK
#include "MapStudy.h"
#endif
#include "PointerPresentation.h"
#include "Blit.h"
#include "Project.h"
#include "Theater.h"
#include "TheaterRoom.h"
#include "WorldStereo.h"
#include "Heading.h"
#include "Surround.h"
#include "Scene.h"
#include "VrStage.h"
#include "DeskWindow.h"
#include "host/SystemD3D.h"
#include "ConeShade.h"
#include "FocusNotice.h"
#include "LateImage.h"
#include <functional>
#ifdef GW2VR_SIM
#include "ProbeEyes.h"
#elif defined(GW2VR_LAB)
#include "LabEyes.h"
#ifdef GW2VR_TEST_DELAY
#include "HudProbe.h"
#endif
#include "../tests/RigCost.h"
#ifdef GW2VR_FRAME_AUDIT
#include "../tests/PanelEyes.h"
#endif
#endif
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include "KeyboardSearch.h"
#include "XrExtensions.h"
#include "EarlyFlush.h"
#ifdef GW2VR_LAB
#include "DisplayWait.h"
#include "PointerPace.h"
#include "ImportWindow.h"
#include "StereoGpuTime.h"
#include "WorldBudget.h"
#include "XrVisibility.h"
#endif
#if defined(GW2VR_LAB) && !defined(GW2VR_SIM) && !defined(GW2VR_EYE_AUDIT)
#define GW2VR_HEAD_THREAD
#include "HeadView.h"
#ifdef GW2VR_MOTION_AUDIT
#include "../tests/MotionSight.h"
#else
// Never in a build that writes pictures to disk.
#define GW2VR_PANES
#include "panes/PaneRoom.h"
#include "TrackedHands.h"
#endif
#endif
#if defined(GW2VR_LAB) && !defined(GW2VR_SIM)
// The pointer has no desktop access. Audit builds use the very same
// emitter and sheet intersection, with the Windows compositor absent.
#define GW2VR_SHEET_HAND
#include <future>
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
        throw SessionFailure(SessionEnd::NoRuntime, "No active OpenXR runtime. Start your headset's PC software (SteamVR, Meta Horizon Link or Virtual Desktop) and set it as the OpenXR runtime.");
    if (result == XR_ERROR_FORM_FACTOR_UNAVAILABLE)
        throw SessionFailure(SessionEnd::NoHeadset, "Headset unavailable. Connect it to the PC, wake it, then try again.");
    if (result == XR_ERROR_EXTENSION_NOT_PRESENT)
        throw std::runtime_error("The current OpenXR runtime lacks D3D11 support. Try another one, for example SteamVR.");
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
    float acquiredMs = 0; // taking the last image, including its wait
    uint32_t taken = 0;   // which one of the chain that was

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

    // Any picture of the chain, only to ask what kind it is.
    ID3D11RenderTargetView* kind() const noexcept {return rt.empty()?nullptr:rt.front().Get();}
    ID3D11RenderTargetView* take() {
        uint32_t i = 0;
        const auto asked=CameraTrack::now();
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
        acquiredMs=float(CameraTrack::now()-asked);
        taken=i;
        return rt.at(i).Get();
    }
    void release() {
        XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xr(xrReleaseSwapchainImage(swap, &ri), "Release XR texture");
    }
    template<class Draw> void draw(Draw render) {
        render(take());
        release();
    }
    // The renderer asks for the picture when it needs it (LateImage.h). If that
    // fails even once, the old order holds until the program ends. The failure
    // itself ends VR like any other one here: an image that was not handed over
    // in half a second can neither be drawn nor given back.
    template<class Draw> void drawLate(Draw render) try {
        ID3D11RenderTargetView* got=nullptr;
        const std::function<ID3D11RenderTargetView*()> once=[&] {
            if(!got) got=take();
            return got;
        };
        render(kind(),once);
        once();
        release();
    } catch(...) {
        LateImage::fail();
        throw;
    }
};

struct Runtime {
    float screenPitch{}; // XR worker only, valid with Views::Theater
    XrInstance instance = XR_NULL_HANDLE;
    std::shared_ptr<const std::string> availableExtensions;
    XrSession session = XR_NULL_HANDLE;
    XrSpace view = XR_NULL_HANDLE, local = XR_NULL_HANDLE;
    XrSystemProperties props{XR_TYPE_SYSTEM_PROPERTIES};
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    Blit blit;
    Project project;
    TheaterRoom theaterRoom;
    Heading heading;
    Surround surround;
    INT gpuPriority{};
    DeskWindow deskWindow;
    KeyboardSearch keyboard;
    bool passthrough{};
    unsigned openings{}; // eyes of this pair with the opening
    unsigned roomEyes{}; // separate mask. Never combine a desk eye and a room eye
    bool deskAsked{};    // the first eye has settled it for this pair
    void openDesk(ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& seat,const Settings& s) {
        if(s.keyboard && passthrough && deskWindow.init(device.Get()) &&
           (std::exchange(deskAsked,true)?deskWindow.shown():deskWindow.wanted(seat,s.worldScale,s.keyboardPlace)))
            openings+=deskWindow.draw(ctx.Get(),rt,w,h,seat,s.worldScale,s.keyboardPlace);
    }
    FocusWatch focusWatch;
    FocusNotice notice;
    FocusNoticePainter noticePainter;
    // The key that leads back to the game, if it works at the moment.
    std::wstring homeName;
    bool homeShown{};
    const wchar_t* homeKey() const noexcept {return homeShown && !homeName.empty()?homeName.c_str():nullptr;}
    bool noticeDone{}; // in this eye already, behind the windows
    // The last thing drawn into an eye, once per eye of every True VR pair.
    void drawNotice(ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& seat,const Settings& s) {
        if(!std::exchange(noticeDone,false) && notice.visible() && noticePainter.init(device.Get(),homeKey()))
            noticePainter.draw(ctx.Get(),rt,w,h,seat,s.worldScale,notice.picture());
    }
    void placeNotice(const Eye& left,const Eye& right,const Settings& s,XrTime when,uint64_t now) {
#ifdef GW2VR_PANES
        if(notice.picture().hung) {
            notice.hang(s.hudPlacement(gameAspect));
            return;
        }
#endif
        notice.follow(left,right,s.worldScale,when,now);
    }
    // Without the keyboard the game leaves its camera where it is, and leaves
    // out what lies beside its view. That part of the world gets dark.
    ConeFade coneFade;
    ConeShade coneShade;
    void shadeCone(ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& placed,const good_render::Camera& game,
                   ID3D11ShaderResourceView* depth) noexcept {
        if(const float amount=coneFade.amount();amount>0)
            coneShade.draw(device.Get(),ctx.Get(),rt,w,h,placed,Lens::perspective(game.fov,game.aspect),amount,depth);
    }
#ifdef GW2VR_SIM
    ProbeEyes probe;
#elif defined(GW2VR_LAB)
    lab::Eyes materialEyes;
    // A threaded session composites inside EyeWarp. When rendering on
    // this thread the target already contains the world. Composite now,
    // returning a matching occlusion image for the one native label pass.
    EyeWarp directWarp;
    EyeWarp::Reached directDepth[2];
    TrueDepth directSource{};
    unsigned centerEyes{};
    enum class CenterStep {NoSource,Seat,Placement,Binding};
    CenterStep centerStep{};
    bool turnRescue{},turnLimited{};
    SweepResult sweep{};
    void armCone(TrueDepth source={}) {
        directSource=source;
        centerStep=source.image ? CenterStep::Binding : CenterStep::NoSource;
        if(!(coneFade.amount()>0) && !source.image) {materialEyes.beforeHud=nullptr;return;}
        if(!materialEyes.beforeHud)
            materialEyes.beforeHud=[this](ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& placed,
                                          const good_render::Camera& game,ID3D11ShaderResourceView* depth,
                                          ID3D11ShaderResourceView* solid,unsigned index) {
                auto* cover=solid;
                if(directSource.image && directWarp.init(device.Get())) {
                    const auto live=directSource.from(game);
                    auto& z=directDepth[index && (directDepth[0].w!=w || directDepth[0].h!=h)];
                    auto* reached=lab::nameCover?z.fit(device.Get(),w,h):nullptr;
                    if(directWarp.over(ctx.Get(),rt,w,h,placed,depth,solid,live,reached)) {
                        centerEyes|=1u<<index;
                        if(reached)cover=z.view.Get();
                    }
                }
                shadeCone(rt,w,h,placed,game,cover!=solid?cover:depth);
                return cover;
            };
    }
    HudDraw hud;
    WorldBudget budget;
    XrVisibility visibility;
    LevelRim levelRim[2]; // the circle a dynamic resolution level still shades
    const LensBands* shaded(unsigned i,const Settings& s,const XrFovf& fov,const LensBands* visible) noexcept {
        return levelRim[i].select(s.level(),std::tan(fov.angleLeft),std::tan(fov.angleRight),
                                  std::tan(fov.angleDown),std::tan(fov.angleUp),visible);
    }
    float cover[2]{1,1};
#ifndef GW2VR_EYE_AUDIT
    LateImage lateImage;
#endif
    PFN_xrConvertWin32PerformanceCounterToTimeKHR toDisplayClock{}; // only if offered
    WorldSurface sceneBuffer;
    EyeSizePair worldSize{};
    double locateAt{};
    float flushMs{};
    FirstUse firstUse;
    DriverCalls driverCalls;
#ifndef GW2VR_EYE_AUDIT
    StereoGpuTime gpuTime;
#endif
#ifdef GW2VR_EYE_AUDIT
    lab::EyeAudit theaterAudit;
    lab::EyeTiming timing;
#endif
#endif
#ifdef GW2VR_HEAD_THREAD
    // Only with Settings::headThread. While world exists it owns the scene,
    // and materialEyes above stays untouched and empty.
    HeadView headView;
#ifdef GW2VR_MOTION_AUDIT
    audit::motion::Sight sight;
#endif
    HeadPace headPace;
    WorldLead worldLead;
    PairTurn pairTurn;
    float pendingTurn{};
    std::unique_ptr<WorldThread> world;
    const WorldPair* pair{};       // shown in this frame or the one before
    WorldThread::Status worldState{}; // as of this frame
    uint64_t liveSince{},ticks{};
    double parkedAt{}; // the last refresh in Depth Mode
    bool asked{},freshPair{},drewPair{};
    uint64_t shownPose{}; // of the player, in the last pair that was displayed
    float periodMs{};
#endif
#if defined(GW2VR_LAB)
    // The input thread takes the same base rig, selecting its current
    // owner at dispatch time. Keep the two renderer paths identical.
    void publishRig(PointerRig& rig,const Settings& s,const HudPlacement& panel,
                    const Eye& left,const Eye& right) noexcept {
        uint64_t surface{};
#ifdef GW2VR_PANES
        if(s.controllerRay && s.worldCursor && rig.time)
            surface=handSurface(s.mode,1,rig.epoch);
#endif
        if(s.worldCursor && rig.time && panel.halfWidth)
            rig.bindPanel(panel,left,right,s.worldScale,s.gameHud,surface);
        pointerRig.store(rig);
#ifdef GW2VR_PANES
        rig=trackedHands.world(rig,GetTickCount64());
#endif
    }
#endif
#ifdef GW2VR_SHEET_HAND
    struct PaneTools {
        LitStereo pointer;
#ifdef GW2VR_PANES
        pane::PanePainter painter;
        bool windowsReady{};
#endif
    };
    std::future<std::unique_ptr<PaneTools>> paneToolsSoon;
    std::unique_ptr<PaneTools> paneTools;
#ifdef GW2VR_PANES
    pane::PaneRoom paneRoom;
    TrackedHands trackedHands;
    LUID adapter{};
#endif
    bool pointerFailed{};
    HudPlacement paneHud{};
    HudPlacement::Point paneEmitter{};
    float panePhase{},gameAspect=16.f/9;
    // State shared by both eyes. A physical mouse may belong to ImGui
    // even without a desktop window open or a registered terrain pick.
    struct SheetPointer {
        pane::Sight sight{};
        HudPlacement::Point emitter{};
        float range{},halfIpd{},scale{1},phase{};
        float mapU{},mapV{},mapRatio{};
        uint64_t mapSequence{},mapGeneration{};
        bool ready() const noexcept {return range>.01f;}
    } menuRay;
    SheetPointer sheetPointer(const HudPlacement& panel,const Eye& left,const Eye& right,
                              float scale,float u,float v,float phase) const noexcept {
        SheetPointer at{};
        if(!paneTools || !(u>=0 && u<1 && v>=0 && v<1 && panel.halfWidth>0))return at;
        const auto head=pane::View::from(left,right,scale,projected[0].width);
        if(!head.valid())return at;
        const auto to=panel.placed(u,v);
        at.sight.from=head.at;
        const pane::Point ray{to.x-head.at.x,to.y-head.at.y,to.z-head.at.z};
        at.range=std::hypot(ray.x,ray.y,ray.z);
        pane::direction(ray,at.sight.yaw,at.sight.pitch);
        at.emitter=LitStereo::surfaceEmitter(panel,head,at.sight,at.range);
        const auto a=left.position,b=right.position;
        at.halfIpd=.5f*std::hypot(b[0]-a[0],b[1]-a[1],b[2]-a[2]);
        at.scale=scale;at.phase=phase;
        return at;
    }
    LitStereo::MapContact mapContact(const SheetPointer& at) const noexcept {
        if(!(at.mapRatio>0) || at.mapSequence!=paneSequence || at.mapGeneration!=paneGeneration || !pane)return {};
        return {pane.view(),paneImages.mapFor(pane.width(),pane.height()),pane.width(),pane.height(),
                at.mapU,at.mapV,at.mapRatio};
    }
    bool drawPointer(ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& eye,unsigned i,
                     const SheetPointer& at) {
        const auto map=mapContact(at);
        return at.ready() && paneTools && paneTools->pointer.surfacePointer(ctx.Get(),rt,w,h,eye,
            i?at.halfIpd:-at.halfIpd,at.scale,at.sight,at.range,at.phase,0,at.emitter,&map);
    }
    void preparePanes(const Settings& s) {
        if((!s.panes && !s.worldCursor) || s.demo || paneTools || pointerFailed)return;
        if(!paneToolsSoon.valid()) {
            // Compiling takes a while. Never do it on this thread.
            paneToolsSoon=std::async(std::launch::async,[device=ComPtr<ID3D11Device>(device)] {
                auto tools=std::make_unique<PaneTools>();
                tools->pointer.initPointer(device.Get());
#ifdef GW2VR_PANES
                tools->windowsReady=tools->painter.init(device.Get());
#endif
                return tools;
            });
        } else if(paneToolsSoon.wait_for(0s)==std::future_status::ready) {
            try {paneTools=paneToolsSoon.get();} catch(...) {}
            pointerFailed=!paneTools;
#ifdef GW2VR_PANES
            if(!paneTools || !paneTools->windowsReady)paneRoom.fail("Its graphics programs could not be prepared.");
#endif
        }
    }
    // Sample the client's physical hand while a painting is held. Its
    // pixels need not change for the pointer to move. In particular GW2
    // deliberately hides the Windows pointer while loading.
    void clientHand(HWND window) noexcept {
        if(!window || GetForegroundWindow()!=window)return;
        RECT rc{};
        CURSORINFO ci{sizeof(ci)};
#ifdef GW2VR_PANES
        if(controllers.sheetPoint(window,paneX,paneY))return;
#endif
        if(GetClientRect(window,&rc) && rc.right>0 && rc.bottom>0 && GetCursorInfo(&ci) &&
           ScreenToClient(window,&ci.ptScreenPos) && PtInRect(&rc,ci.ptScreenPos)) {
            paneX=(ci.ptScreenPos.x+.5f)/rc.right;
            paneY=(ci.ptScreenPos.y+.5f)/rc.bottom;
        }
    }
    // Once per pair, after both eyes are known and before the first is drawn.
    // live: the game's frame while its world is on display, with the pointer
    // where the hand is now.
    void stepRoom(const Eye& left,const Eye& right,const Settings& s,XrTime when,VrStage::View stage,
                  const FrameInfo* live,const HudPlacement* theater=nullptr) {
        menuRay={};
        if(!paneTools)return;
        // Keep a hand even on the short interval where the map has
        // faded, but the live terrain picker has not taken over yet.
        const bool painting=pane && (!live || stage.pane>=.5f);
        const float aspect=painting?float(pane.width())/pane.height():gameAspect;
        paneHud=theater?*theater:s.hudPlacement(aspect);
        panePhase=float((when%6400000000LL)*(6.283185307179586/6400000000.));
        float u=-1,v=-1;
        const bool menu=!painting && windows.pointer(u,v);
        float mapRatio=0;
        if(painting) {
            u=paneX;v=paneY;
            float mu,mv;
            bool onMenu=windows.pointer(mu,mv);
#ifdef GW2VR_PANES
            // Map screen packets already contain the desktop UI, so the
            // separate menu image is normally absent. Test the current
            // client pixel against the same boxes as window input.
            if(s.panes && paneImages.layers()==PanelLayers::Map) {
                pane::Menus boxes;
                onMenu=pane::hub.menus.load(boxes) && pane::Lease::fresh(boxes.time,GetTickCount64(),500) &&
                    boxes.holds(u,v);
            }
#endif
            const auto layout=panelPlacement(s,aspect);
            paneHud=PanelSurface::hand(layout,paneImages.layers(),onMenu);
            if(!onMenu && stage.pane>=1 && paneImages.layers()==PanelLayers::Map)
                mapRatio=PanelSurface::ratio(layout,PanelLayers::Map,2)/PanelSurface::ratio(layout,PanelLayers::Map,1);
        }
        const bool screenHand=painting || menu;
        if(s.worldCursor && !theater && screenHand)
            menuRay=sheetPointer(paneHud,left,right,s.worldScale,u,v,panePhase);
        if(menuRay.ready() && mapRatio>0 && mapRatio<1) {
            menuRay.mapU=u;menuRay.mapV=v;menuRay.mapRatio=mapRatio;
            menuRay.mapSequence=paneSequence;menuRay.mapGeneration=paneGeneration;
        }
#ifdef GW2VR_PANES
        const uint64_t surface=painting?handSurface(s.mode,4+unsigned(paneImages.layers())):
            theater?handSurface(s.mode,2):trackedHands.worldSurface(s.mode);
        if(painting || live)trackedHands.meet(paneHud,surface,GetTickCount64());
        else trackedHands.skip();
        if(menuRay.ready())trackedHands.paint(menuRay.emitter,left,right,s.worldScale);
        if((!s.panes && !paneRoom.allowsRoom()) || !paneTools->windowsReady)return;
        pane::PaneRoom::Pair p;
        p.left=&left;p.right=&right;p.settings=&s;p.hud=paneHud;p.eyeWidth=projected[0].width;
        p.display=when;p.now=GetTickCount64();
        p.pointer=(live || painting) && s.worldCursor;
        p.theater=theater && live && !painting && s.cursor && theaterMode(Mode(s.mode));
        p.menus=live || painting;
        if(p.pointer && screenHand && u>=0 && u<1 && v>=0 && v<1) {
            p.gold=p.menuHand=true;
            p.u=u;p.v=v;
        } else if(p.pointer && theater && live && live->cursorX>=0 && live->cursorY>=0) {
            p.gold=true;p.u=live->cursorX;p.v=live->cursorY;
        } else if(p.pointer && live && live->mapped && live->grid) {
            p.gold=true;p.u=live->grid.x;p.v=live->grid.y;
        }
        p.notice=notice.visible() && !notice.picture().hung; // the quiet line is no reason to refuse the cards
        p.ease=world?headPace.ease():0;p.adapter=adapter;
        p.device=device.Get();p.ctx=ctx.Get();
        paneRoom.update(p);
        if(const auto& at=paneRoom.pointer();at.on)
            paneEmitter=LitStereo::surfaceEmitter(paneHud,pane::View::from(left,right,s.worldScale,p.eyeWidth),at.sight,at.range);
        if(const auto& hand=trackedHands.aimed();hand) {
            pane::Scene current;
            if(pane::hub.scene.load(current) && pane::hit(current,hand.ray))
                trackedHands.skip(); // never send a click through a desktop window
            else trackedHands.paint(paneEmitter,left,right,s.worldScale);
        }
        if(paneRoom.drawn())StereoGpuTime::mark(GpuParts::windows);
#endif
    }
#endif
#ifdef GW2VR_PANES
    // Everything after the world and the HUD while there are windows, for one
    // eye. They stay whole above the opening for the keyboard, and in front of
    // the add-on sheet with the VR menus, the icon and the performance display.
    // Only the row of cards and the pointers come in front of them. A notice
    // about the focus lies behind them too, whichever program has it.
    template<class Point> void drawRoom(ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& seat,const Settings& s,
                                        VrStage::View stage,bool menus,float eyeOffset,Point point) {
        foreground(rt,w,h,seat,s,stage,menus,eyeOffset>0);
        if(!paneRoom.roomView())openDesk(rt,w,h,seat,s);
        if(notice.visible()) {drawNotice(rt,w,h,seat,s);noticeDone=true;}
        StereoGpuTime::mark(0);
        const pane::PaneRoom::Target target{&paneTools->painter,ctx.Get(),rt,w,h,&seat,s.worldScale};
        paneRoom.windows(target);
        paneRoom.panel(target);
        point();
        const auto map=mapContact(menuRay);
        if(const auto& at=paneRoom.pointer();at.on && (at.dim ||
           !paneTools->pointer.surfacePointer(ctx.Get(),rt,w,h,seat,eyeOffset,s.worldScale,at.sight,at.range,
                                            panePhase,at.red,paneEmitter,at.gameSheet?&map:nullptr))) {
            auto& painter=paneTools->painter;
            painter.begin(ctx.Get(),rt,w,h,seat,s.worldScale);
            painter.ring(at.sight,at.range,at.red,at.dim?.45f:1.f);
            painter.end();
        }
        StereoGpuTime::mark(GpuParts::windows);
    }
#endif
    bool surroundReady=false, headingActive=false;
    Scene scene;
    bool sceneReady = false, projectReady = false;
    XrViewConfigurationView sizes[2]{{XR_TYPE_VIEW_CONFIGURATION_VIEW},{XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    // Curved panes in the headset. The pane picture is a private copy, so
    // it survives while the game's own image changes underneath.
    CurvedScreen screen;
    ScreenImage pane;
    PanelImages paneImages;
    HudPlacement seatedSheet{};
    PortraitView portrait{};
    HudPlacement panelPlacement(const Settings& s,float aspect) const noexcept {
        return seatedSheet.halfWidth>0?seatedSheet:s.hudPlacement(aspect);
    }
#ifdef GW2VR_FRAME_AUDIT
    audit::PanelEyes panelEyes;
#endif
    MenuFeed::Reader windows;
    uint64_t paneSequence=0,paneGeneration=0;
    float paneX=-1,paneY=-1;
    void clearPane() noexcept {
        paneImages.reset();pane.reset();
        paneSequence=paneGeneration=0;
        paneX=paneY=-1;
    }
    bool storePane(const Sample& frame) noexcept {
        const auto& f=frame.info;
        if(pane && paneSequence==f.sequence && paneGeneration==f.generation)return false;
        if(!pane.store(device.Get(),ctx.Get(),frame.color.Get())) {
            clearPane();return false;
        }
        paneSequence=f.sequence;paneGeneration=f.generation;
        // A missing or rejected snapshot invalidates the *whole* stack.
        // Never borrow the previous frame's icons, backdrop or actor.
        paneImages.store(device.Get(),ctx.Get(),frame.panelAtlas.Get(),f.layers,f.width,f.height);
#ifdef GW2VR_TEST_MAP_CHECK
        if(f.panel==GamePanel::WorldMap) {
            if(f.layers==PanelLayers::Map)++mapstudy::offered;
            else ++mapstudy::noLayers;
            if(paneImages.layers()==PanelLayers::Map)++mapstudy::stored;
        }
#endif
        return true;
    }
    EyeLimits eyeLimits{};
    EyeSizePair submitted{}, rejected{};
    Target eyes[2];
    Target projected[2];
    ~Runtime() {
#ifdef GW2VR_PANES
        trackedHands.close();
        paneRoom.stop();
#endif
        invalidatePointerTracking();
#ifdef GW2VR_HEAD_THREAD
        world.reset();
#endif
        if (ctx) { ctx->ClearState(); ctx->Flush(); }
        for (auto& eye : eyes) eye.close();
        for (auto& eye : projected) eye.close();
        keyboard.close();
        if (view) xrDestroySpace(view);
        if (local) xrDestroySpace(local);
        if (session) xrDestroySession(session);
        if (instance) xrDestroyInstance(instance);
    }
    void init(LUID gameAdapter) {
#ifdef GW2VR_PANES
        adapter=gameAdapter;
#endif
        // Only what the runtime offers. All but the first are optional.
        const char* ext[7]{XR_KHR_D3D11_ENABLE_EXTENSION_NAME};
        uint32_t extensions=1;
        XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
        strcpy_s(ci.applicationInfo.applicationName, "GW2VR");
        ci.applicationInfo.applicationVersion = 1;
        ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
        ci.enabledExtensionNames = ext;
        availableExtensions=extensionNames(xrEnumerateInstanceExtensionProperties);
        const auto offered=[&](const char* name) {
            return availableExtensions && offersExtension(*availableExtensions,name);
        };
#ifdef GW2VR_LAB
        bool masks=offered(XR_KHR_VISIBILITY_MASK_EXTENSION_NAME);
        if(masks)ext[extensions++]=XR_KHR_VISIBILITY_MASK_EXTENSION_NAME;
#endif
        const uint32_t plain=extensions;
        constexpr const char* frameControllers="XR_VALVE_frame_controller_interaction";
        bool hands=false,clock=false,sources=false,frames=false;
        if(availableExtensions) {
            hands=offered(XR_EXT_HAND_TRACKING_EXTENSION_NAME);
            clock=offered(XR_KHR_WIN32_CONVERT_PERFORMANCE_COUNTER_TIME_EXTENSION_NAME);
            sources=hands && offered(XR_EXT_HAND_TRACKING_DATA_SOURCE_EXTENSION_NAME);
            frames=offered(frameControllers);
            if(frames)ext[extensions++]=frameControllers;
            if(hands)ext[extensions++]=XR_EXT_HAND_TRACKING_EXTENSION_NAME;
            if(sources)ext[extensions++]=XR_EXT_HAND_TRACKING_DATA_SOURCE_EXTENSION_NAME;
            if(clock)ext[extensions++]=XR_KHR_WIN32_CONVERT_PERFORMANCE_COUNTER_TIME_EXTENSION_NAME;
        }
        ci.enabledExtensionCount=extensions;
        auto created=xrCreateInstance(&ci,&instance);
        if(XR_FAILED(created) && extensions>plain) {
            hands=clock=sources=frames=false;
            ci.enabledExtensionCount=plain;
            created=xrCreateInstance(&ci,&instance);
        }
        if(created==XR_ERROR_EXTENSION_NOT_PRESENT && plain>1) {
            ci.enabledExtensionCount=1;
#ifdef GW2VR_LAB
            masks=false;
#endif
            created=xrCreateInstance(&ci,&instance);
        }
        xr(created,"Start OpenXR");
#ifdef GW2VR_LAB
        CardStamps::lateOrder=&LateImage::late;
        if(clock) {
            PFN_xrVoidFunction function{};
            static_assert(sizeof toDisplayClock==sizeof function);
            if(xrGetInstanceProcAddr(instance,"xrConvertWin32PerformanceCounterToTimeKHR",&function)==XR_SUCCESS)
                std::memcpy(&toDisplayClock,&function,sizeof function);
        }
#endif
#ifdef GW2VR_LAB
        if(masks) {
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
        if(hands)keyboard.bind(instance,sys,clock,sources);
        keyboard.controllers(instance,frames);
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
        if (s.focusNotice && s.immersive && !s.demo) noticePainter.init(device.Get(),homeKey());
#ifdef GW2VR_SHEET_HAND
        preparePanes(s);
#endif
        if (s.immersive && !s.demo && !projectReady) { project.init(device.Get()); projectReady = true; }
    }

    OrbitOffset sampleHead(uint64_t ticket,XrTime when,const Anchor& anchor,XrViewStateFlags flags,
                           const Settings& settings,uint64_t generation) const {
        if(!ticket)return {};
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
            invalidatePointerTracking();
            return {};
        }
        const auto& q=head.pose.orientation;
        const OrbitDamping::Source source{orbits(validMode(settings.mode))?generation:0,settings.mode};
        return headSample.publish(ticket,stamp,anchor.yaw,q.x,q.y,q.z,q.w,when,source);
    }

    // Everything that belongs in front of the finished world, for one eye.
    // Same sheet and seat as the game HUD, whatever the scene is doing.
    void foreground(ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& seat,const Settings& settings,
               VrStage::View stage,bool menus,bool rightEye) {
        if(!stage.covered() && !menus) return;
        if(!screen.init(device.Get())) return;
        CurvedScreen::Sheet sheet;
        const auto place=[&] {
            sheet.panel=settings.hudPlacement(float(sheet.width)/sheet.height);
            sheet.scale=settings.worldScale;
        };
        if(menus && stage.pane<1 && windows.sheet(sheet)) {
            place();
            sheet.opacity=1-stage.pane;
            // Only an explicit opt-out of the laser can request the
            // legacy marker over an add-on menu.
            if(settings.worldCursor)sheet.cursorX=sheet.cursorY=-1;
            screen.sheet(ctx.Get(),rt,w,h,seat,sheet);
        }
        if(stage.pane>0 && pane) {
            // These pictures already include the game's UI and Nexus.
            sheet={};
            sheet.image=pane.view();sheet.width=pane.width();sheet.height=pane.height();
            sheet.panel=panelPlacement(settings,float(sheet.width)/sheet.height);
            sheet.scale=settings.worldScale;
            sheet.opacity=stage.pane;
            if(!settings.worldCursor && settings.cursor) {
                sheet.cursorX=paneX;sheet.cursorY=paneY;
            }
            sheet.images=&paneImages;
            sheet.rightEye=rightEye;
            // On a map or loading card, keep the last light instead of
            // sampling the menus. Character select owns its own panorama.
            bool heldLight=false;
            if(stage.room==1 && settings.immersive && !settings.demo && seatedSheet.halfWidth>0 &&
               settings.depthLayout.room && theaterMode(Mode(settings.mode)) && theaterRoom.ready() &&
               !portraitLayers(paneImages.layers())) {
                auto physical=seat;
                for(auto& x:physical.position)x*=settings.worldScale;
                heldLight=theaterRoom.draw(ctx.Get(),rt,w,h,physical,sheet.panel);
            }
            if(!heldLight)screen.room(ctx.Get(),rt,w,h,seat,settings.worldScale,stage.room,&sheet);
#ifdef GW2VR_TEST_MAP_CHECK
            if(screen.sheet(ctx.Get(),rt,w,h,seat,sheet))
                ++(paneImages.layers()==PanelLayers::Map?mapstudy::raised:mapstudy::flat)[rightEye?1:0];
#else
            screen.sheet(ctx.Get(),rt,w,h,seat,sheet);
#endif
        } else screen.room(ctx.Get(),rt,w,h,seat,settings.worldScale,stage.room);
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

    enum class Views { LostTracking, WaitingForPair, Projected, Theater };
#ifdef GW2VR_HEAD_THREAD
    bool current() const noexcept {return pair && pair->visit==worldState.visit;}
    static HeadRoom room(const Anchor& anchor,const Settings& s) noexcept {
        return {{anchor.origin.x,anchor.origin.y,anchor.origin.z},anchor.yaw,s.worldScale,s.stereoDepth};
    }
    // The eyes in the room the shown pair was drawn for.
    WorldStereo worldViews(const XrView (&poses)[2]) const {
        Anchor then;
        then.origin={pair->room.origin[0],pair->room.origin[1],pair->room.origin[2]};
        then.yaw=pair->room.yaw;
        Settings scale;
        scale.worldScale=pair->room.scale;
        return {then.relative(poses[0],scale),then.relative(poses[1],scale),pair->room.stereoDepth};
    }
    // Ask for a pair at the pose expected when it will be on display.
    void ask(XrTime when,const Anchor& anchor,const Settings& settings,const FrameInfo& info,
             const XrView (&poses)[2],bool prepare,bool geometry,bool hold,
             [[maybe_unused]] const TrackedView* observed=nullptr,OrbitOffset orbitOffset={}) {
        asked=true;
        const float refresh=std::clamp(periodMs,4.f,50.f);
        const double requestMs=double(when)*1.e-6;
        const float lead=worldLead.ahead(requestMs,refresh,worldState.latencyMs,worldState.intervalMs);
        XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
        locate.viewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        locate.displayTime=when+XrTime(double(lead)*1.e6);
        locate.space=local;
        XrViewState flags{XR_TYPE_VIEW_STATE};
        XrView later[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
        uint32_t count=0;
        constexpr auto valid=XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT;
        const bool known=xrLocateViews(session,&locate,&flags,2,&count,later)==XR_SUCCESS && count==2 &&
            (flags.viewStateFlags & valid)==valid;
        WorldRequest q;
        q.tick=++ticks;
        q.requestMs=requestMs;q.leadMs=known?lead:0;
        q.prepare=prepare;q.geometry=geometry;q.hold=hold;
        q.info=info;q.settings=settings;q.orbitOffset=orbitOffset;
        const auto& predicted=known?later:poses;
        q.stereo=WorldStereo(anchor.relative(predicted[0],settings),anchor.relative(predicted[1],settings),
                             geometry?settings.stereoDepth:WorldStereo::normal);
        q.room=room(anchor,settings);
        q.periodMs=refresh;
        q.optics=StereoFraming::from(poses[0].fov.angleDown,poses[0].fov.angleUp,
                                     poses[1].fov.angleDown,poses[1].fov.angleUp,
                                     std::min(poses[0].fov.angleLeft,poses[1].fov.angleLeft),
                                     std::max(poses[0].fov.angleRight,poses[1].fov.angleRight));
        q.output=submitted;q.limits=eyeLimits;q.format=format;
#ifdef GW2VR_MOTION_AUDIT
        if(observed && observed->valid && observed->hasFeet && !observed->turn.steering()) {
            q.motion.eye=q.stereo.eyes[0];q.motion.generation=info.generation;
            std::copy_n(observed->feet,3,q.motion.feet);
            q.motion.desk=observed->desk;q.motion.tracked=true;
        }
#endif
        world->post(std::move(q));
    }
    bool warpEye(ID3D11RenderTargetView* rt,unsigned w,unsigned h,unsigned i,const Eye& eye,bool orbitMotion,
                 const EyeWarp::Center* center=nullptr,EyeWarp::Surround backdrop={}) {
        drewPair=true;
        if(headView.draw(ctx.Get(),rt,w,h,*pair,i,eye,orbitMotion,center,backdrop)) {
            if(center && headView.usedCenter())centerEyes|=1u<<i;
            return true;
        }
        constexpr float black[]{0,0,0,1};
        ctx->ClearRenderTargetView(rt,black);
        return false;
    }
    // renderViews() for a world on its own thread. Everything but the world
    // itself is drawn here, fresh for every refresh.
    Views present(XrTime when,const Anchor& anchor,const Settings& settings,Sample& frame,Bridge& bridge,
                  XrCompositionLayerProjectionView (&views)[2],float& coverage,uint64_t ticket,VrStage::View stage) {
#ifdef GW2VR_MOTION_AUDIT
        const auto tracked=audit::motion::deskTrial.sample(bridge.latest(frame.info));
#else
        const auto tracked=bridge.latest(frame.info);
#endif
        prepareProjection(settings);
        XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
        locate.viewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        locate.displayTime=when;
        locate.space=local;
        XrViewState flags{XR_TYPE_VIEW_STATE};
        XrView poses[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
        uint32_t count=0;
        locateAt=CameraTrack::now();
        xr(xrLocateViews(session,&locate,&flags,2,&count,poses),"Locate eyes");
        constexpr auto valid=XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT;
        if(count!=2 || (flags.viewStateFlags & valid)!=valid) {
            pairTurn={};
            return Views::LostTracking;
        }
        const auto now=GetTickCount64();
        // The pair from before Depth Mode is still at hand. It may be minutes old.
        const bool live=current() && !pair->held && pair->started>parkedAt && pair->serial>=liveSince && worldState.live && worldState.serial>=liveSince &&
            CameraTrack::now()-worldState.at<1000;
        // Publish one angular sample for the controller, both eyes and the
        // next stereo request. Never feed the farther-ahead worker locate
        // back through the time filter or smooth each eye separately.
        const auto pivot=live?sampleHead(ticket,when,anchor,flags.viewStateFlags,settings,frame.info.generation):OrbitOffset{};
        ask(when,anchor,settings,frame.info,poses,true,true,stage.room<1,&tracked,pivot);
        if(!live) {
            pairTurn={};
            hud.interrupt();
            invalidatePointerTracking();
            return Views::WaitingForPair;
        }
        auto overlay=hud.prepare(ctx.Get(),frame,settings,now);
        frame.info.pointerPhase=float((when%6400000000LL)*(6.283185307179586/6400000000.));
        const Eye desk[]{anchor.relative(poses[0],settings),anchor.relative(poses[1],settings)};
        placeNotice(desk[0],desk[1],settings,when,now);
        const auto currentEyes=worldViews(poses);
        Eye placed[2];
        WalkObserver observer;
        float displayedDesk=pair->seat.desk;
        const auto driver=pair->seat.observer.depthCamera;
        const bool orbitSeat=pair->seat.orbit.valid || driver==DepthDrive::Head;
        const bool sameSeat=frame.info.generation==pair->generation &&
                            driver==settings.depthCamera() && settings.cameraOrigin==(orbitSeat ? 2u : 0u);
        const auto liveDepth=settings.isTrueDepth() && sameSeat &&
                             pair->generation==bridge.generation() && stage.room<1 ?
            TrueDepth::acquire(frame,pair->generation,now) : TrueDepth{};
        const auto visibleTurn=pairTurn.forDisplay(pair->requestMs,pair->seat.turn,tracked,
                                                   sameSeat && !pair->seat.delayed,pair->seat.desk);
        EyeWarp::Surround backdrop;
        const bool orbitMotion=HeadView::place(*pair,currentEyes.eyes,placed,observer,visibleTurn,
                                              sameSeat?&displayedDesk:nullptr,pivot,liveDepth.image?&frame.info:nullptr,&backdrop,&sweep);
        // Only the verified older-image lookup may be bounded. A fresh
        // center, a label ray and a hand always use the same physical eyes.
        const bool registered=liveDepth.image && observer.follows(liveDepth.camera,driver);
        const auto center=registered ? liveDepth.from(pair->seat.source):EyeWarp::Center{};
        if(settings.isTrueDepth()) {
            centerStep=!sameSeat ? CenterStep::Seat : !liveDepth.image ? CenterStep::NoSource :
                       !center ? CenterStep::Placement : CenterStep::Binding;
            turnLimited=backdrop.limited();
            turnRescue=center && orbitMotion &&
                (!EyeWarp::withinTravel(placed[0],pair->seat.placed[0],orbitSeat) ||
                 !EyeWarp::withinTravel(placed[1],pair->seat.placed[1],orbitSeat));
        }
        pendingTurn=driver==DepthDrive::Separate && visibleTurn.valid && observer.valid && std::isfinite(pair->seat.desk) ?
            std::remainder(displayedDesk-pair->seat.desk,6.28318530718f):0.f;
#ifdef GW2VR_MOTION_AUDIT
        using Gate=audit::motion::PanGate;
        audit::motion::deskTrial.record(tracked.desk,pair->seat.desk,displayedDesk,pair->seat.panGate |
            (!sameSeat?Gate::ChangedSeat:0u) | (!visibleTurn.valid?Gate::NoHeading:0u) |
            (!pair->seat.turn.meets(tracked.turn)?Gate::Expired:0u) |
            (!observer.valid?Gate::NoObserver:0u) | (pair->held?Gate::Held:0u));
        if(audit::motion::cameraTest && audit::motion::first)
            audit::motion::cameraObservation.observe(audit::motion::seconds,*pair,frame.info,placed,observer,displayedDesk);
        sight.sample(device.Get(),ctx.Get(),*pair,placed);
#endif
        PointerRig rig{};
        if(pair->seat.aim && observer.valid && (driver==DepthDrive::Separate || registered))
            rig=PointerRig::locate(headSample.read(),desk[0],desk[1],displayedDesk,observer.pos,observer.avatar,
                                   orbitSeat,frame.info.generation,observer.tuning);
        // From here on as in renderViews().
        Sample pointer;
        if(settings.worldCursor && frame.info.height) {
            if(!overlay.panel.halfWidth)
                overlay.panel=settings.hudPlacement(float(frame.info.width)/frame.info.height);
        }
        publishRig(rig,settings,overlay.panel,desk[0],desk[1]);
        if(settings.worldCursor) {
            pointer.info=frame.info;
            refreshPointerHand(pointer.info);
            if(pointer.info.height)overlay.aim(pointer.info,desk[0],desk[1]);
            if(!settings.gameHud)pointer.info.grid.route=PointerRoute::FromOverlay;
            if(overlay.onControl(pointer.info) ||
               (pointer.info.grid.route!=PointerRoute::Panel && locatePointer(pointer.info,rig,now)))
                pointer.depth=frame.depth;
            else pointer.info.mapped=false;
        }
        headingActive=pair->heading;
        worldSize=pair->size;
        gpuTime.start(ctx.Get(),frame.info.generation,0,now);
        stepRoom(desk[0],desk[1],settings,when,stage,&pointer.info);
        bool onPanel=menuRay.ready();
#ifdef GW2VR_PANES
        trackedHands.paint(overlay.emitter,desk[0],desk[1],settings.worldScale);
        onPanel=onPanel || paneRoom.pointer().on;
#endif
        const auto* aimed=settings.worldCursor && !onPanel?&pointer:nullptr;
        for(unsigned i=0;i<2;++i) {
            auto& target=projected[i];
            const unsigned w=target.width,h=target.height;
            coverage+=.5f*rotationCoverage(placed[i],frame.info.lens);
            target.draw([&](ID3D11RenderTargetView* rt) {
                if(warpEye(rt,w,h,i,placed[i],orbitMotion,center?&center:nullptr,backdrop))
                    shadeCone(rt,w,h,placed[i],pair->seat.source,headView.depth(i));
                else pendingTurn=0;
                const auto side=currentEyes.offset(i);
#ifdef GW2VR_PANES
                const bool late=paneRoom.drawn();
#else
                constexpr bool late=false;
#endif
                [[maybe_unused]] const bool shown=headView.front(ctx.Get(),rt,w,h,i,*pair,placed[i],desk[i],hud,overlay,aimed,
                                                side,settings.worldScale,now,late);
#ifdef GW2VR_PANES
                if(late)drawRoom(rt,w,h,desk[i],settings,stage,true,side.hand,[&] {
                    headView.point(ctx.Get(),rt,w,h,i,*pair,placed[i],desk[i],overlay,aimed,side.hand,settings.worldScale,now,shown,true);
                });
                else
#endif
                {
                    foreground(rt,w,h,desk[i],settings,stage,true,i==1);
                    openDesk(rt,w,h,desk[i],settings);
                    drawPointer(rt,w,h,desk[i],i,menuRay);
                }
                drawNotice(rt,w,h,desk[i],settings);
            });
            submitEye(views[i],poses[i],target);
        }
        gpuTime.finish(ctx.Get());
        const auto drawn=CameraTrack::now();
        headView.mark(ctx.Get());
        ctx->Flush();
#ifdef GW2VR_TEST_COPY_TIME
        audit::copyTimeline.submitted(CardStamps::now());
#endif
#ifdef GW2VR_TEST_WORLD_SPLIT
        if(audit::worldSplit.mode.load(std::memory_order_relaxed)>=audit::WorldSplit::Phased)
            audit::worldSplit.beat.sent(CameraTrack::now(),periodMs);
#endif
        flushMs=float(CameraTrack::now()-drawn);
        return Views::Projected;
    }
#endif
    // A head-tracked pair with no live world. The last scene is drawn again
    // at the new pose when it is still valid, otherwise only the room is.
    // The sheet hand stays live, independent of the terrain picker.
    Views renderStage(XrTime when,const Anchor& anchor,const Settings& settings,VrStage::View stage,
                      XrCompositionLayerProjectionView (&views)[2],bool theaterScreen) {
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
        if(theaterScreen && pane) {
            const float aspect=float(pane.width())/pane.height();
            Theater t;
            if(!settings.immersive)
                seatedSheet=PanelSurface::flat(aspect,settings.width,settings.distance,settings.height);
            else if(t.fit(seats[0],seats[1],settings.worldScale,aspect,settings.depthLayout))
                seatedSheet=t.panel;
        }
        portrait=pane && portraitLayers(paneImages.layers()) ?
            PortraitView::measure(panelPlacement(settings,float(pane.width())/pane.height()),
                                  seats[0],seats[1],settings.worldScale):PortraitView{};
        placeNotice(seats[0],seats[1],settings,when,GetTickCount64());
#ifdef GW2VR_HEAD_THREAD
        Eye warped[2];
        bool orbitMotion=false;
        const bool kept=world && stage.room<1 && worldState.canHold && current();
        if(world) {
            if(!asked)ask(when,anchor,settings,{},poses,false,true,stage.room<1);
            if(kept) {
                const auto currentEyes=worldViews(poses);
                WalkObserver observer;
                orbitMotion=HeadView::place(*pair,currentEyes.eyes,warped,observer);
            }
        }
#endif
        // The room hides an exact amount of the scene. Skip a scene that
        // could not be seen at all, for example under a loading picture.
        bool scene=false;
#if defined(GW2VR_LAB) && !defined(GW2VR_SIM)
        const WorldStereo held(seats[0],seats[1],settings.stereoDepth);
        materialEyes.quality(PairQuality::from(settings.level(),settings.smoothEdges));
        scene=stage.room<1 && materialEyes.hold(held.eyes[0],held.eyes[1]);
        armCone();
        const bool adaptive=scene && settings.adaptiveWorld && materialEyes.canResolveWorld();
        const bool scaled=adaptive && budget.percent()<100 && budget.world().eye[0].valid() &&
            sceneBuffer.prepare(device.Get(),format,budget.world());
#endif
#ifdef GW2VR_HEAD_THREAD
        if(!kept)
#endif
        if(!scene) stage.room=1;
#ifdef GW2VR_SHEET_HAND
        // The windows stay while the game shows a map or nothing at all.
        stepRoom(seats[0],seats[1],settings,when,stage,nullptr);
#endif
#ifdef GW2VR_PANES
        const auto &l=poses[0].pose.position,&r=poses[1].pose.position;
        const float halfIpd=.5f*std::hypot(r.x-l.x,r.y-l.y,r.z-l.z)/settings.worldScale;
#endif
        for(unsigned i=0;i<2;++i) {
            auto& target=projected[i];
            const unsigned w=target.width,h=target.height;
            target.draw([&](ID3D11RenderTargetView* rt) {
#ifdef GW2VR_HEAD_THREAD
                if(kept) {
                    if(warpEye(rt,w,h,i,warped[i],orbitMotion))shadeCone(rt,w,h,warped[i],pair->seat.source,headView.depth(i));
                } else
#endif
#if defined(GW2VR_LAB) && !defined(GW2VR_SIM)
                if(scene) {
                    auto eye=held.eyes[i];
                    if(settings.lockHeading) materialEyes.align(eye);
                    const auto* visible=visibility.forEye(session,i,poses[i].fov);
                    // A recording build always draws the world on this
                    // thread. It has no second world worker or panes.
#ifdef GW2VR_HEAD_THREAD
                    if(!world)
#endif
                        visible=shaded(i,settings,poses[i].fov,visible);
                    materialEyes.lensCover(i,visible);
                    materialEyes.draw(ctx.Get(),rt,w,h,eye,i,nullptr,held.offset(i),nullptr,nullptr,nullptr,settings.worldScale,
                                      scaled?sceneBuffer.get(i):WorldSurface::Target{});
                } else
#endif
                {
                    constexpr float black[]{0,0,0,1};
                    ctx->ClearRenderTargetView(rt,black);
                }
#ifdef GW2VR_PANES
                if(paneRoom.drawn())drawRoom(rt,w,h,seats[i],settings,stage,false,i?halfIpd:-halfIpd,[]{});
                else
#endif
                {
                    foreground(rt,w,h,seats[i],settings,stage,false,i==1);
                    openDesk(rt,w,h,seats[i],settings);
#ifdef GW2VR_SHEET_HAND
                    drawPointer(rt,w,h,seats[i],i,menuRay);
#endif
                }
                drawNotice(rt,w,h,seats[i],settings);
#ifdef GW2VR_FRAME_AUDIT
                panelEyes.eye(ctx.Get(),rt,i);
#endif
            });
            submitEye(views[i],poses[i],target);
        }
#ifdef GW2VR_HEAD_THREAD
        if(world)headView.mark(ctx.Get());
#endif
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
        materialEyes.quality(PairQuality::from(settings.level(),settings.smoothEdges));
#ifdef GW2VR_HEAD_THREAD
        // Only Depth Mode comes here while the world has its own thread.
        if(world)bridge.latest(frame.info);
        const bool inspecting=!world && materialEyes.prepare(device.Get(),ctx.Get(),frame.info,bridge,settings.lockHeading,
                                                  settings.cameraOrigin,geometrySelected,settings.fullZoom,settings.playerCamera(),settings.depthCamera());
#else
        const bool inspecting=materialEyes.prepare(device.Get(),ctx.Get(),frame.info,bridge,settings.lockHeading,
                                                  settings.cameraOrigin,geometrySelected,settings.fullZoom,settings.playerCamera(),settings.depthCamera());
#endif
        if(!inspecting && (geometrySelected || (!settings.depthLayout.worldLabels && !settings.hud) ||
                           settings.demo || !frame.hud))hud.interrupt();
        const auto hudNow=GetTickCount64();
        auto overlay=inspecting ? hud.prepare(ctx.Get(),frame,settings,hudNow) : HudDraw::Pair{};
#ifdef GW2VR_TEST_DELAY
        test::hudProbe.observe(hudNow,inspecting,frame,overlay);
#endif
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
#ifdef GW2VR_HEAD_THREAD
        // A capture in flight must still be taken, as prepare() does above
        // without the thread. Otherwise the producer gives up the view it
        // keeps for the return to True VR.
        if(world) {
            ask(when,anchor,settings,frame.info,poses,true,false,false);
            parkedAt=CameraTrack::now();
        }
#endif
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
            invalidatePointerTracking();
            return Views::WaitingForPair;
        }
#endif
        [[maybe_unused]] const auto pivot=sampleHead(ticket,when,anchor,flags.viewStateFlags,settings,frame.info.generation);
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
        WorldStereo gameplay;
        if(inspecting) {
            const auto left=anchor.relative(poses[0],settings);
            const auto right=anchor.relative(poses[1],settings);
            placeNotice(left,right,settings,when,GetTickCount64());
            gameplay=WorldStereo(left,right,geometrySelected?settings.stereoDepth:WorldStereo::normal);
            if(materialEyes.orbiting()) materialEyes.locateOrbit(gameplay.eyes[0],gameplay.eyes[1],pivot);
            auto rig=materialEyes.locateHand(left,right,frame.info.generation);
            // Use the same transform on the game, input and stereo paths.
            // A missed HUD capture must not change the angular mouse field.
            if(settings.worldCursor && frame.info.height) {
                // Keep the near surface through a missed HUD frame, menu
                // transition or world hit. Physical hand coordinates are
                // independent of the projected pixel used by the game.
                if(!overlay.panel.halfWidth)
                    overlay.panel=settings.hudPlacement(float(frame.info.width)/frame.info.height);
            }
            publishRig(rig,settings,overlay.panel,left,right);
            if(settings.worldCursor) {
                pointer.info=frame.info;
                // The game samples its mouse once per frame. Read the hand
                // again for this pair, so the pointer keeps the headset's
                // rate. Clicks still use the game's own queue.
                refreshPointerHand(pointer.info);
                if(pointer.info.height)overlay.aim(pointer.info,left,right);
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
                        settings.worldScale,float(frame.info.width)/frame.info.height,settings.depthLayout);
#endif
        const bool seated=theater.aperture.valid();
        if(seated && settings.mode==unsigned(Mode::DepthOrbit)){
            const auto mid=theater.panel.placed(.5f,.5f);
            screenPitch=std::atan2(mid.y,mid.z);
        }
        const float sceneScale=seated?theater.sceneScale:settings.worldScale;
        bool split=false;
#if defined(GW2VR_LAB) && !defined(GW2VR_SIM)
        if(seated && !geometrySelected && (settings.depthLayout.worldLabels || settings.hud)){
            overlay=hud.prepare(ctx.Get(),frame,settings,hudNow,&theater);
            split=overlay.image!=nullptr;
        }
#endif
        bool golden=false;
#ifdef GW2VR_PANES
        TheaterRay theaterRay{};
        if(seated && settings.worldCursor && settings.cursor && project.rayReady()){
            float u=frame.info.cursorX,v=frame.info.cursorY;
            const bool menu=windows.pointer(u,v);
            theaterRay=TheaterRay::pick(theater,frame,u,v,menu,settings.hud,split,split && overlay.displayOnly);
            golden=theaterRay.ready();
        }
#endif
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
        armCone(geometrySelected && inspecting && settings.isTrueDepth() && stage.room<1 &&
                materialEyes.followsDepth(frame.info.camera,settings.depthCamera()) ?
                TrueDepth::acquire(frame,bridge.generation(),now):TrueDepth{});
        const bool adaptive=inspecting && geometrySelected && settings.adaptiveWorld &&
            materialEyes.canResolveWorld();
        budget.configure(submitted,eyeLimits,adaptive,frame.info.generation,GetTickCount64(),settings.leastWorld(),
                         budgetShare(settings.level()));
        bool scaled=adaptive && budget.percent()<100 &&
            sceneBuffer.prepare(device.Get(),format,budget.world());
        if(!adaptive || budget.percent()==100)sceneBuffer={};
        worldSize=scaled ? budget.world() : submitted;
#ifndef GW2VR_EYE_AUDIT
        if(inspecting && geometrySelected)
            gpuTime.start(ctx.Get(),frame.info.generation,budget.revision(),adaptive?GetTickCount64():0);
#endif
#ifdef GW2VR_SHEET_HAND
        if(inspecting && geometrySelected)
        {
            const auto left=anchor.relative(poses[0],settings),right=anchor.relative(poses[1],settings);
            stepRoom(left,right,settings,when,stage,&pointer.info);
#ifdef GW2VR_PANES
            trackedHands.paint(overlay.emitter,left,right,settings.worldScale);
#endif
        }
        else if(seated && !geometrySelected) {
            stepRoom(anchor.relative(poses[0],settings),anchor.relative(poses[1],settings),settings,when,stage,&frame.info,&theater.panel);
#ifdef GW2VR_PANES
            if(const auto& hand=trackedHands.visible();hand && golden) {
                const auto p=hand.ray.from;
                theaterRay.apex={p.x,p.y,-p.z};
            }
            golden=golden || paneRoom.pointer().on;
#endif
        }
#endif
#endif
        // Resolve the click once before the left eye. No environment samples
        // or dark rim can cover the room, including on this first pair.
        const bool inTheater=seated && !geometrySelected && theaterMode(Mode(settings.mode));
        bool roomView=false;
#ifdef GW2VR_PANES
        roomView=inTheater && passthrough && paneTools && paneRoom.roomView();
#endif
        const TheaterRoom* light=nullptr;
        if(inTheater && !roomView && settings.depthLayout.room) {
            theaterRoom.prepare(device.Get(),ctx.Get(),frame,when);
            if(theaterRoom.ready())light=&theaterRoom;
        }
        float early=0;(void)early;
#if defined(GW2VR_LAB) && !defined(GW2VR_EYE_AUDIT)
        const bool ownWorldShown=inspecting && geometrySelected;
        const bool lateOrder=ownWorldShown?lateImage.next(CameraTrack::now(),adaptive,!lab::backgroundGame.load()):LateImage::usual();
        if(ownWorldShown) lateImage.size(worldSize.eye[0].width);
        const unsigned lateBefore=materialEyes.lateTakes;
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
            const auto paint=[&](ID3D11RenderTargetView* rt,[[maybe_unused]] const std::function<ID3D11RenderTargetView*()>& taken) {
#ifdef GW2VR_SIM
                if(diagnostic>=0) {
                    probe.draw(ctx.Get(),rt,w,h,recordedEye,i,diagnostic);
                    return;
                }
#elif defined(GW2VR_LAB)
                if(inspecting) {
                    // Native geometry uses its own capture camera. Never
                    // apply the orientation of a later live frame to it.
                    auto materialEye=geometrySelected?gameplay.eyes[i]:recordedEye;
                    if(settings.lockHeading) headingActive=materialEyes.align(materialEye);
                    else materialEyes.unlockHeading();
                    const auto side=gameplay.offset(i);
                    // The angular mask comes from this eye's actual
                    // projection. Never trim evidence or reference surfaces.
                    const auto* visible=geometrySelected ? visibility.forEye(session,i,poses[i].fov):nullptr;
                    cover[i]=materialEyes.lensCover(i,geometrySelected ? shaded(i,settings,poses[i].fov,visible) : nullptr);
                    materialEyes.takeDisplay=taken;
                    struct Taken {lab::Eyes& e;~Taken(){e.takeDisplay=nullptr;}} once{materialEyes};
#ifdef GW2VR_PANES
                    if(geometrySelected && paneRoom.drawn()) {
                        const auto* aimed=settings.worldCursor && !paneRoom.pointer().on?&pointer:nullptr;
                        bool shown=false;
                        materialEyes.draw(ctx.Get(),rt,w,h,materialEye,i,aimed,side,&hud,&overlay,&recordedEye,settings.worldScale,
                                          scaled?sceneBuffer.get(i):WorldSurface::Target{},&shown);
                        if(taken)rt=taken();
                        drawRoom(rt,w,h,recordedEye,settings,stage,true,side.hand,[&] {
                            materialEyes.point(ctx.Get(),rt,w,h,materialEyes.placed(i),i,aimed,side.hand,&overlay,&recordedEye,
                                               settings.worldScale,shown,true);
                        });
                        drawNotice(rt,w,h,recordedEye,settings);
                        return;
                    }
#endif
                    bool aim=settings.worldCursor;
#ifdef GW2VR_SHEET_HAND
                    aim=aim && !menuRay.ready();
#endif
                    materialEyes.draw(ctx.Get(),rt,w,h,materialEye,i,aim ? &pointer : nullptr,
                                      side,&hud,&overlay,&recordedEye,settings.worldScale,
                                      scaled?sceneBuffer.get(i):WorldSurface::Target{});
                    if(taken)rt=taken();
                    foreground(rt,w,h,recordedEye,settings,stage,true,i==1);
                    openDesk(rt,w,h,recordedEye,settings);
#ifdef GW2VR_SHEET_HAND
                    drawPointer(rt,w,h,recordedEye,i,menuRay);
#endif
                    drawNotice(rt,w,h,recordedEye,settings);
                    return;
                }
#endif
                if (settings.demo) scene.draw(ctx.Get(), rt, w, h, eye);
                else {
                    const bool filled=useHistory && surround.draw(ctx.Get(),rt,w,h,eye,frame,now);
                    // A complete, matching UI packet replaces the desktop
                    // difference mask. Never draw both copies of a name.
                    const bool separate=split || (seated && !settings.hud);
                    project.draw(ctx.Get(),rt,w,h,eye,frame,!split && settings.hud,!separate && !golden && settings.cursor,filled,
                                 theater.aperture,sceneScale,theater.center,&theater.panel,false,light,roomView);
#if defined(GW2VR_LAB) && !defined(GW2VR_SIM)
                    bool desktop=false;
                    if(separate){
                        desktop=split && !hud.draw(ctx.Get(),rt,w,h,eye,eye,frame.info.camera,overlay) && settings.hud;
#ifdef GW2VR_TEST_MAP_CHECK
                        if(split && !desktop && settings.hud && frame.hud)mapstudy::submitted(i,frame.hud->detail);
#endif
                        if(desktop)
                            project.draw(ctx.Get(),rt,w,h,eye,frame,true,false,false,theater.aperture,
                                         sceneScale,theater.center,&theater.panel,false,light,roomView);
                        CurvedScreen::Sheet sheet;
                        if(!desktop && windows.sheet(sheet) && screen.init(device.Get())){
                            sheet.panel=theater.panel;
                            sheet.scale=1;
                            sheet.cursorX=sheet.cursorY=-1;
#ifdef GW2VR_TEST_ADDON_WINDOWS
                            if(screen.sheet(ctx.Get(),rt,w,h,eye,sheet))mapstudy::menuDrawn(i,windows.revision());
#else
                            screen.sheet(ctx.Get(),rt,w,h,eye,sheet);
#endif
                        }
                    }
#endif
                    bool needMark=separate;
#ifdef GW2VR_PANES
                    if(inTheater && paneTools && paneTools->windowsReady) {
                        const auto seat=anchor.relative(poses[i],settings);
                        paneRoom.roomButton({&paneTools->painter,ctx.Get(),rt,w,h,&seat,settings.worldScale});
                    }
                    const auto depthPoint=[&] {
                        if(paneRoom.pointer().on)needMark=false;
                        else if(golden)needMark=!project.drawRay(ctx.Get(),rt,w,h,eye,frame,theater,theaterRay,desktop);
                    };
                    if(seated && !geometrySelected && paneRoom.drawn()) {
                        const auto seat=anchor.relative(poses[i],settings);
                        const auto &a=poses[0].pose.position,&b=poses[1].pose.position;
                        const float side=(i?.5f:-.5f)*std::hypot(b.x-a.x,b.y-a.y,b.z-a.z)/settings.worldScale;
                        drawRoom(rt,w,h,seat,settings,{},false,side,depthPoint);
                    } else depthPoint();
#endif
                    if(needMark && settings.cursor && frame.info.cursorX>=0){
                        auto point=theater.panel;
#if defined(GW2VR_LAB) && !defined(GW2VR_SIM)
                        // Match the ray when using the simpler cursor too.
                        // A desktop fallback or the add-on's own window
                        // deliberately keeps the original sheet placement.
                        if(split && !desktop && !overlay.displayOnly && settings.hud &&
                           frame.hud && frame.hud->raised()){
                            float u=frame.info.cursorX,v=frame.info.cursorY;
                            if(!windows.pointer(u,v) && frame.hud->over(u,v)!=HudPlane::None)
                                point=point.atRange(frame.hud->contactScale(u,v,&point));
                        }
#endif
                        project.draw(ctx.Get(),rt,w,h,eye,frame,false,true,false,theater.aperture,
                                     sceneScale,theater.center,&point,true);
                    }
#ifdef GW2VR_EYE_AUDIT
                    if(seated && settings.hud && settings.cursor)
                        theaterAudit.theater(ctx.Get(),rt,i,frame.info,eye,theater.aperture);
#endif
                }
            };
#if defined(GW2VR_LAB) && !defined(GW2VR_EYE_AUDIT)
            if(lateOrder) target.drawLate(paint);
            else
#endif
            target.draw([&](ID3D11RenderTargetView* rt) {paint(rt,{});});
            submitEye(views[i],poses[i],target);
            if(roomView)roomEyes|=1u<<i;
            // The GPU draws the left eye while the right one is recorded.
            if(!i) early=EarlyFlush::left(ctx.Get());
        }
#if defined(GW2VR_LAB) && !defined(GW2VR_EYE_AUDIT)
        gpuTime.finish(ctx.Get());
        if(ownWorldShown) {
            lateImage.drawn(materialEyes.lateTakes-lateBefore==2,!stage.covered());
            lateImage.image(projected[0].taken,unsigned(projected[0].rt.size()));
        }
#endif
#ifdef GW2VR_EYE_AUDIT
        timing.beforeFlush();
#endif
#ifdef GW2VR_LAB
        const auto drawn=CameraTrack::now();
#endif
        ctx->Flush();
#ifdef GW2VR_LAB
        flushMs=float(CameraTrack::now()-drawn)+early;
#endif
#ifdef GW2VR_EYE_AUDIT
        timing.afterFlush();
#endif
        return seated ? Views::Theater : Views::Projected;
    }
};
} // namespace

Session::~Session() { requestStop(); join(); }
void Session::join() { if (worker_.joinable()) worker_.join(); }

void Session::start(LUID adapter, const Settings& settings) {
    if (active_) return;
    join();
    invalidatePointerTracking();
    bridge.reset();
    menus.reset();
    rendererChanged_=false;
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
        uint64_t lastCenter{},lastCenterGeneration{};
#endif
        Settings s;
        {
            std::lock_guard guard(lock_);
            state_.headset = r.props.systemName;
            state_.eyeLimits = r.eyeLimits;
            state_.passthrough = r.passthrough;
#ifdef GW2VR_LAB
            state_.extensions = r.availableExtensions;
#endif
            s = settings_;
            r.homeName=homeKey_;
        }
        r.homeShown=s.panes;
#ifdef GW2VR_PANES
        if(s.controllerRay && s.worldCursor && !s.demo)r.keyboard.prepareControllers(r.session);
#endif
        r.prepare(s);
#ifdef GW2VR_HEAD_THREAD
        Status::Head headState;
        double headWindow=0,ageSum=0;
        unsigned headShown=0,headPairs=0;
        const auto headFailed=[&](const char* why) {
            r.headView.retire();
            headState={};headState.failed=true;
            headState.reason=std::make_shared<const std::string>(why);
            r.pair=nullptr;r.worldState={};r.asked=false;
        };
        const auto headPriority=[&](INT wanted) {
            ComPtr<IDXGIDevice> dx;
            if(SUCCEEDED(r.device.As(&dx)) && SUCCEEDED(dx->SetGPUThreadPriority(wanted)))dx->GetGPUThreadPriority(&r.gpuPriority);
        };
#ifdef GW2VR_MOTION_AUDIT
        r.sight.start();
#endif
        if(s.headThread) {
            // Chosen once per session. Handing a running world from one
            // device to the other would interrupt it anyway.
            try {
                if(r.device->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0 || !r.headView.init(r.device.Get()))
                    throw std::runtime_error("The graphics card cannot move finished pictures");
                r.world=std::make_unique<WorldThread>(r.device.Get(),bridge);
                headState.active=true;
                headPriority(7);
            } catch(const std::exception& e) {
                r.world.reset();
                headFailed(e.what());
            }
        }
#endif
        message("Waiting for headset...");
        bool running = false, closing = false, done = false, presenting = false;
        bool hadFocus=false,orbitFocus=false;
#ifdef GW2VR_PANES
        bool xrFocused=false;
#endif
        auto deadline = std::chrono::steady_clock::time_point::max();
        Bridge::Reader reader;
        TravelScreen travel;
        VrStage stage;
        bool wasLive=false,entered=false;
        uint64_t focusLostAt=0;
        [[maybe_unused]] uint64_t awaySince=0;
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
                if (event.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {recenter();r.keyboard.roomChanged();}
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
#ifdef GW2VR_PANES
                if(xrFocused && !closing && !stop_ && change.state==XR_SESSION_STATE_VISIBLE)
                    pane::hub.lostXR(GetTickCount64());
                xrFocused=change.state==XR_SESSION_STATE_FOCUSED;
#endif
                // SteamVR may present both eyes for minutes in VISIBLE
                // before granting XR controller focus. Our culling camera
                // follows VIEW, independently of the XR action system.
                // Physical controls still require the foreground GW2 client.
                presenting = change.state == XR_SESSION_STATE_VISIBLE ||
                             change.state == XR_SESSION_STATE_FOCUSED;
                // A runtime can start in VISIBLE. Once it has actually
                // granted focus, yield the camera to its dashboard.
                const bool focused=change.state==XR_SESSION_STATE_FOCUSED;
                // Hidden ends that presentation. A fresh visible interval
                // can begin without XR controller focus, just as at startup.
                hadFocus=presenting && (hadFocus || focused);
                orbitFocus=presenting && (focused || !hadFocus);
                if(!orbitFocus) {
                    std::lock_guard guard(lock_);
                    state_.orbitPicture={};
                }
                if (!presenting) invalidatePointerTracking();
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
#ifdef GW2VR_PANES
                r.paneRoom.stop(); // no hook and no parked cursor while the runtime takes its time
#endif
                xr(xrRequestExitSession(r.session), "Request stop");
                deadline = std::chrono::steady_clock::now() + 1500ms;
                continue;
            }
            if (closing && std::chrono::steady_clock::now() >= deadline) break;
            {
                std::lock_guard guard(lock_);
                s = settings_;
                if(r.homeName!=homeKey_)r.homeName=homeKey_;
                state_.keys = r.keyboard.report();
            }
            r.prepare(s);
#ifdef GW2VR_HEAD_THREAD
            r.asked=r.drewPair=r.freshPair=false;
            if(r.world) {
                r.headView.poll(r.ctx.Get(),*r.world);
                if(r.world->ended()) {
                    // All leases of the game's images are back. The renderer
                    // on this thread takes over with a fresh start.
                    const auto why=r.world->reason();
                    r.pair=nullptr;
                    r.world.reset();
                    headFailed(why.c_str());
                    headPriority(5);
                    lab::shown=0;
                    // The replacement device has no private scene. Retire
                    // even a parked capture, without blaming its materials.
                    if(!lab::discard) rendererChanged_=true;
                }
            }
            if(!r.world && headState.failed)r.headView.collectPointer(false);
            if(!r.world)
#endif
#ifdef GW2VR_LAB
            r.materialEyes.retireIfClosed();
#endif
            XrFrameState time{XR_TYPE_FRAME_STATE};
#ifdef GW2VR_EYE_AUDIT
            r.timing.startFrame();
#endif
#ifdef GW2VR_LAB
            StereoPacing::Work work;
            const auto asked=CameraTrack::now();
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
#ifdef GW2VR_LAB
            const auto woken=CameraTrack::now();
            // How far ahead the display time lies that the headset software gave.
            if(LARGE_INTEGER counted;r.toDisplayClock && QueryPerformanceCounter(&counted))
                if(XrTime at=0;r.toDisplayClock(r.instance,&counted,&at)==XR_SUCCESS)
                    cardLedger.display(int64_t(time.predictedDisplayTime),int64_t(at),int64_t(time.predictedDisplayPeriod));
            work.wait=float(woken-asked);
#endif
            XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
            xr(xrBeginFrame(r.session, &begin), "Begin XR frame");
#ifdef GW2VR_LAB
            r.locateAt=0;
            r.centerEyes=0;
            r.centerStep=Runtime::CenterStep::NoSource;
            r.turnRescue=r.turnLimited=false;
            r.sweep={};
#ifdef GW2VR_HEAD_THREAD
            r.periodMs=float(time.predictedDisplayPeriod)*1.e-6f;
            // Leave the world producer free to replace a completed pair
            // throughout the runtime wait. Take a single lease for both eyes
            // at the display boundary. Never wait for an unfinished pair.
            if(r.world) {
                try {
                    r.pair=r.world->failed()?nullptr:r.headView.newest(*r.world,r.freshPair);
                } catch(const std::exception& e) {
                    r.pair=nullptr;
                    r.world->fail(e.what());
                }
                r.worldState=r.world->status();
                r.headView.begin();
            }
#endif
            const auto begun=CameraTrack::now();
            work.begin=float(begun-woken);
#endif
            XrCompositionLayerQuad quads[2]{};
            XrCompositionLayerProjectionView views[2]{};
            XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
            // projected means a live world. staged is a head-tracked pair
            // that shows the map, a loading picture or a held scene.
            bool projected = false, staged = false, trackingLost = false, waitingForGame = false;
            bool theaterDrawn=false;
            r.openings=0;r.roomEyes=0;r.deskAsked=false;
            const bool geometrySelected=s.immersive && !s.demo && geometrySelected_.load();
            const HWND gameWindow=gameWindow_.load();
            const auto focusNow=GetTickCount64();
            const auto front=gameWindow?Foreground::read(gameWindow):Foreground{};
            const auto focus=r.focusWatch.step(gameWindow!=nullptr,front,focusNow);
            focus_=focus;
            if(const auto watchdog=focusWatchdog.load())watchdog(focusNow);
            if(focus.lost)focusLostAt=focusNow;
#ifdef GW2VR_PANES
            r.trackedHands.begin();
            r.paneRoom.beat({&s,s.panes && !s.demo && !closing && !stop_,
                         s.worldCursor && presenting && time.shouldRender && !closing,
                         gameWindow,focus.lost,focusNow,
                         r.passthrough && s.immersive && s.worldCursor && s.cursor && !s.demo &&
                         !geometrySelected && theaterMode(Mode(s.mode)) && orbitFocus && !closing && !stop_});
            // Another program may own the key. That is known shortly after the
            // loss, and the words must not change while they are read.
            if(!focus.lost) {awaySince=0;r.homeShown=s.panes && !r.paneRoom.report().failed;}
            else {
                if(!awaySince)awaySince=focusNow;
                if(!r.notice.visible() && focusNow-awaySince>=300)r.homeShown=pane::hub.homeKey;
            }
#endif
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
                invalidatePointerTracking();
                ticket=0;
            }
            if (time.shouldRender && !closing) {
                const bool recenter=center_.exchange(false);
#ifdef GW2VR_HEAD_THREAD
                if(r.world && (recenter || r.freshPair || !presenting || focus.lost || focus.minimised))
                    r.pairTurn.submitted(0);
#endif
                if (recenter) {
                    invalidatePointerTracking();
                    ticket=0;
                    r.heading.reset();
#ifdef GW2VR_HEAD_THREAD
                    if(r.world)r.world->recenter();
                    else
#endif
#ifdef GW2VR_LAB
                    r.materialEyes.recenter();
#endif
                }
                if (recenter && !anchor.place(r.view, r.local, time.predictedDisplayTime)) {
                    anchor.valid = false;
                    center_ = true;
                    message("Waiting for headset tracking...");
                }
                if(anchor.valid)
                    r.keyboard.step(s.keyboard && s.immersive && r.passthrough,s.keyboardAuto,s.keyboardLay,r.session,r.local,
                                    end.displayTime,anchor.origin,anchor.yaw,s.keyboardPlace);
#ifdef GW2VR_PANES
                if(s.controllerRay && s.immersive && s.worldCursor && !s.demo && !r.keyboard.placing() &&
                   !stop_ && !recenter && anchor.valid && xrFocused && gameWindow &&
                   !focus.lost && !focus.minimised && GetForegroundWindow()==gameWindow)
                    r.trackedHands.sample(r.keyboard.aim(r.session,r.local,end.displayTime),anchor,s);
#endif
#ifdef GW2VR_EYE_AUDIT
                lab::stage(1);
#endif
                reader.update(bridge, r.device.Get(), r.ctx.Get(),s.staticSource,geometrySelected);
#ifdef GW2VR_EYE_AUDIT
                lab::stage(2);
#endif
                const Sample& frame = reader.frame;
#ifdef GW2VR_SHEET_HAND
                if(frame.info.width && frame.info.height)r.gameAspect=float(frame.info.width)/frame.info.height;
#endif
                const bool camera=geometrySelected && frame.info.cameraOnly;
                const bool source=camera || (frame.color && frame.world && frame.depth);
                waitingForGame=!s.demo && !frame.color && !camera;
                if(!s.immersive || !source || !frame.info.lens.valid() || s.demo ||
                   frame.info.generation!=lastWorldGeneration) {
                    r.heading.reset(); r.surround.reset();
#ifdef GW2VR_HEAD_THREAD
                    if(r.world)r.liveSince=r.world->missingProjection(!s.immersive,s.lockHeading);
                    else
#endif
#ifdef GW2VR_LAB
                    r.materialEyes.missingProjection(!s.immersive,s.lockHeading);
#endif
                }
                lastWorldGeneration=frame.info.generation;
                VrStage::View look{};
#if defined(GW2VR_LAB) && !defined(GW2VR_SIM)
#ifdef GW2VR_TEST_ADDON_WINDOWS
                mapstudy::leftRevision=0;
#endif
                if(anchor.valid && (geometrySelected || (s.immersive && !s.demo)))
                    r.windows.update(menus,r.device.Get(),r.ctx.Get());
#endif
                // Both immersive modes have a real pair of eyes over menus.
                // Only True VR keeps the loading artwork during calibration.
                r.seatedSheet={};
                bool theaterScreen=!geometrySelected && s.immersive && !s.demo &&
                    !(source && frame.info.lens.valid() && frame.info.zFar>0);
#ifdef GW2VR_SHEET_HAND
                // Ctrl+Alt+B keeps its flat shape, physical placement and
                // controls, but let the player reach the surrounding windows.
                // Leave the legacy two-quad diagnostic viewer alone.
                if(gameWindow && !s.immersive && !s.demo && (s.worldCursor || s.panes) &&
                   !(s.stereo && s.strength>0 && frame.info.zFar>0))theaterScreen=true;
#endif
                const bool onStage=geometrySelected || theaterScreen;
                if(!geometrySelected)travel.reset();
                const auto panel=travel.classify(frame.info.panel,frame.info.layers);
                if(onStage && anchor.valid) {
                    const auto now=GetTickCount64();
                    bool scene=false;
#if defined(GW2VR_LAB) && !defined(GW2VR_SIM)
                    scene=r.materialEyes.canHold();
#ifdef GW2VR_HEAD_THREAD
                    if(r.world)scene=r.worldState.canHold && r.current();
#endif
#endif
                    look=stage.step({panel,!!frame.color,frame.info.panelOpen,travel.sequence!=0,
                                     geometrySelected && wasLive,geometrySelected && scene,now,focus.lost,focus.minimised,
                                     frame.info.layers,r.paneImages.layers(),theaterScreen});
                    if(theaterScreen)look={1,1};
                    FocusNotice::Input words{s.focusNotice,entered,focus.lost,focus.minimised,now};
                    words.click=front.pointed;
#ifdef GW2VR_PANES
                    r.paneRoom.words(words);
#endif
                    r.notice.step(words);
                    r.coneFade.step(focus.lost && entered,now);
                    if(stage.takesImage()) {
                        if(r.storePane(frame) && geometrySelected && panel==GamePanel::Loading)
                            travel.presented(frame.info.width,frame.info.height,frame.info.sequence,now,
                                             frame.info.layers==PanelLayers::Loading);
                        if(frame.info.cursorX>=0 && frame.info.cursorY>=0) {
                            r.paneX=frame.info.cursorX;r.paneY=frame.info.cursorY;
                        } else if(!s.worldCursor)r.paneX=r.paneY=-1;
                    } else if(!look.covered() && !travel.sequence && wasLive && r.pane)r.clearPane();
#ifdef GW2VR_SHEET_HAND
                    if(r.pane && s.worldCursor)r.clientHand(gameWindow);
#endif
                } else {
                    stage.reset();
                    r.notice.reset();
                    r.coneFade.reset();
                    r.clearPane();
                    travel.reset();
                    entered=false;
                }
#ifdef GW2VR_FRAME_AUDIT
                r.panelEyes.begin(r.paneImages.layers(),look.pane);
#endif
                if (anchor.valid && (s.demo || (s.immersive && frame.info.lens.valid() &&
                    frame.info.zFar > 0 && source))) {
#ifdef GW2VR_HEAD_THREAD
                    const auto result=r.world && geometrySelected ?
                        r.present(end.displayTime,anchor,s,reader.frame,bridge,views,coverage,ticket,look) :
                        r.renderViews(end.displayTime,anchor,s,reader.frame,bridge,views,coverage,ticket,
                                      geometrySelected,look);
#else
                    const auto result=r.renderViews(end.displayTime,anchor,s,reader.frame,bridge,views,coverage,ticket,
                                                    geometrySelected,look);
#endif
                    trackingLost=result==Runtime::Views::LostTracking;
                    theaterDrawn=result==Runtime::Views::Theater;
                    projected=theaterDrawn || result==Runtime::Views::Projected;
                    worldReady=!trackingLost && !s.demo;
                    if (trackingLost) invalidatePointerTracking();
                }
                // Keep consuming arriving frames while the game prepares the
                // next pair. Report worldReady independently of what is shown.
                bool ready=projected,materialsReady=true;
#ifdef GW2VR_LAB
                // The first calibration can render but fail on the first
                // refresh if the map's arrival zoom was still moving.
                if(travel.sequence && lab::continuous && !lab::panorama) {
#ifdef GW2VR_HEAD_THREAD
                    if(r.world) {
                        ready=ready && r.pair && r.pair->sequence>=2;
                        materialsReady=!ready || r.worldState.materials;
                    } else
#endif
                    {
                        ready=ready && lab::shown.load()>=2;
                        if(ready) materialsReady=r.materialEyes.arrivalMaterialsReady();
                    }
                }
#endif
                const bool hold=travel.hold(geometrySelected,ready,!!frame.color,
                                            panel,GetTickCount64(),materialsReady);
                // The live pair is complete but still covered by the loading
                // picture. Nothing may treat it as visible.
                if (hold && projected) {projected=false;staged=true;}
                // Once there was something to see, never leave the headset
                // empty while the game stalls or changes worlds.
                entered=onStage && (entered || projected || staged || r.pane);
                if (entered && !projected && !staged && !trackingLost && anchor.valid) {
                    const auto result=r.renderStage(end.displayTime,anchor,s,look,views,theaterScreen);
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
                    if(r.openings==2 || (projected && r.roomEyes==3 && r.passthrough)) {
                        projection.layerFlags=XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
                        end.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND;
                    }
                    layers[0] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&projection);
                    end.layerCount = 1;
                }
                if (!projected) invalidatePointerTracking();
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
#ifdef GW2VR_FRAME_AUDIT
                r.panelEyes.end(frame.info.sequence,frame.info.panel,frame.info.layers,r.paneImages.layers(),r.paneSequence,
                    look.pane,look.room,r.menuRay.ready(),hold,projected,staged,ready,geometrySelected,
                    end.layerCount?unsigned(layers[0]->type):0,r.paneX,r.paneY);
#endif
            }
#ifdef GW2VR_EYE_AUDIT
            lab::stage(16);
#endif
#ifdef GW2VR_LAB
            // Both swapchain images have been released. Detach this
            // pair's counters before a new packet can populate the next.
            work.packet=r.materialEyes.takeImport();
#ifdef GW2VR_HEAD_THREAD
            if(r.world) {
                // Scenes count even if their pair was overtaken unseen, the
                // rest only with the pair on display. One that is shown
                // again still shows the same pose of the player.
                work.packet=r.world->takeImport();
                work.packet.display(r.pair && r.freshPair?r.pair->packet:StereoPacing::Work::Import{});
                if(r.pair) {
                    // Drawing compared with the last pair drawn, which may
                    // never have been shown. Count what the player saw.
                    auto& actor=work.packet.evidence.actor;
                    actor.presented=r.pair->packet.evidence.actor.presented;
                    if(actor.pairs)actor.changed=r.shownPose && actor.presented!=r.shownPose;
                    r.shownPose=actor.presented;
                }
                // Nothing to draw this time. Keep the scene hand-over going.
                if(!r.asked)r.world->post({});
            }
#endif
            const auto rendered=CameraTrack::now();
            auto submitting=rendered;
#ifndef GW2VR_EYE_AUDIT
            const auto world=projected && geometrySelected?reader.frame.info.generation:0;
            if(importWindow.open(world,rendered,float(time.predictedDisplayPeriod)*1.e-6f,
                                 float(rendered-begun),work.packet.upload) && allowImport()) {
                // The runtime cannot take this pair yet. Give a scene that
                // is about to arrive until then, never longer.
                const auto latest=importWindow.until(rendered);
                if(latest>rendered && !std::atomic_load(&queuedBatch)) {
                    std::unique_lock guard(batchMutex);
                    batchChanged.wait_for(guard,std::chrono::duration<double,std::milli>(latest-rendered),
                                          [&]{return stop_ || std::atomic_load(&queuedBatch);});
                    guard.unlock();
                    submitting=CameraTrack::now();
                    work.held=float(submitting-rendered);
                }
                if(allowImport() && r.materialEyes.afterProjection(r.device.Get(),r.ctx.Get())) {
                    const auto from=submitting;
                    submitting=CameraTrack::now();
                    work.launch=float(submitting-from);
                }
            }
#endif
#endif
            xr(xrEndFrame(r.session, &end), "Submit XR frame");
#ifdef GW2VR_PANES
            r.trackedHands.finish((projected || staged) && end.layerCount && !trackingLost && !stop_);
#endif
#ifdef GW2VR_EYE_AUDIT
            r.timing.submitFrame();
#endif
#ifdef GW2VR_LAB
            [[maybe_unused]] bool threaded=false;
#ifdef GW2VR_HEAD_THREAD
            threaded=bool(r.world);
            if(threaded) {
                r.pairTurn.submitted(projected && geometrySelected && presenting && !focus.lost && !focus.minimised ?
                                     r.pendingTurn:0.f);
                r.headView.submitted(projected && geometrySelected);
                r.world->show(projected && geometrySelected?r.pair:nullptr);
            } else
#endif
            r.materialEyes.submitted(projected && geometrySelected);
            if(!projected) lab::shown=0;
            StereoPacing::Report window{};
            const auto submitted=CameraTrack::now();
            work.prediction=double(time.predictedDisplayTime)*1.e-6;
            work.age=lab::ageMs.load();
#ifdef GW2VR_HEAD_THREAD
            // The world thread may be on a newer pair already, or stalled.
            const bool displayed=threaded && projected && geometrySelected && r.pair;
            if(displayed) {
                work.age=unsigned(std::clamp(submitted-r.pair->captured,0.,1.e9));
                if(!r.pair->held && r.current())r.worldLead.observe(work.prediction,r.pair->requestMs,r.periodMs);
            }
            lab::displayedAgeMs=displayed?int(work.age):-1;
#endif
            if(r.locateAt>=begun && r.locateAt<=rendered) {
                work.prepare=float(r.locateAt-begun);
                work.eyes=float(rendered-r.locateAt);
                work.submit=float(submitted-submitting);
                work.flush=r.flushMs;
                work.newPrograms=r.firstUse.take();
                work.calls=r.driverCalls.take();
                work.acquire=r.projected[0].acquiredMs+r.projected[1].acquiredMs;
            }
#ifndef GW2VR_EYE_AUDIT
            importWindow.finish(submitted,work.submit,work.launch,work.held);
            work.gpu=r.gpuTime.take();
            // While another program has the GPU, a slow pair says nothing
            // about our own cost. Let old timings drain after the return.
            // The world thread judges its own pairs by the same rule.
            const bool ownLoad=!focusLostAt || GetTickCount64()-focusLostAt>500;
            lab::ownLoad=ownLoad;
#ifdef GW2VR_HEAD_THREAD
            if(r.world) {
                if(work.gpu>0)headState.warpMs=headState.warpMs?headState.warpMs*.8f+work.gpu*.2f:work.gpu;
                work.gpu=r.world->takeGpu();
                if(projected && geometrySelected && r.pair) {
                    // Pictures of windows cost the headset time that says
                    // nothing about the thread.
                    bool judge=ownLoad;
#ifdef GW2VR_PANES
                    judge=judge && !r.paneRoom.busy();
#endif
#ifdef GW2VR_MOTION_AUDIT
                    r.headPace.referenceRecovery=audit::motion::referenceRecovery;
#endif
                    if(!r.headPace.shown(submitted,work.prediction,r.periodMs,r.freshPair,judge))
                        r.world->fail("The headset did not get more pictures than before");
                    r.world->display(r.pair->generation,submitted,work.prediction,r.periodMs,
                                     judge && !r.pair->held && r.current(),r.headPace.ease());
                    ++headShown;headPairs+=r.freshPair;
                    ageSum+=submitted-r.pair->started;
                    if(!headWindow)headWindow=submitted;
                    const double span=submitted-headWindow;
                    if(span>=2000) {
                        headState.shown=float(1000*headShown/span);headState.world=float(1000*headPairs/span);
                        headState.ageMs=float(ageSum/headShown);
                        headState.gpuMs=r.worldState.gpuMs;headState.size=r.pair->size;
                        headState.intervalMs=r.worldState.intervalMs;headState.latencyMs=r.worldState.latencyMs;
                        headState.charge=r.worldState.charge;headState.periodMs=r.periodMs;
                        headState.missed=r.headPace.missed();headState.ease=r.headPace.ease();
                        ++headState.serial;
                        headWindow=submitted;ageSum=0;headShown=headPairs=0;
                    }
                } else {
                    headWindow=ageSum=0;headShown=headPairs=0;
                    headState.shown=headState.world=0;
                }
            }
#endif
            r.budget.hold(!threaded && r.lateImage.holdsSize(),GetTickCount64());
            if(!threaded && projected && geometrySelected && ownLoad && r.worldSize.sameSize(r.budget.world()))
                r.budget.sample(GetTickCount64(),float(time.predictedDisplayPeriod)*1.e-6f,work.gpu,r.gpuTime.tag(),r.gpuTime.pixels());
#endif
            unsigned shownScene=lab::shown.load(),reuses=r.materialEyes.lightReuses();
            bool boom=r.materialEyes.boomContact();
#ifdef GW2VR_HEAD_THREAD
            if(threaded) {
                shownScene=r.pair?r.pair->sequence:0;
                reuses=r.worldState.reuses;boom=r.worldState.boom;
            }
#endif
#ifdef GW2VR_MOTION_AUDIT
            audit::motion::record(submitted,work,projected,staged,geometrySelected,threaded,shownScene,
                reader.frame.info.sequence,displayed?uint64_t(r.pair->requestMs*1.e3):0,displayed?submitted-r.pair->started:0.,
                displayed?r.freshPair:projected,headState.warpMs,headState.ease,headState.failed,
                r.projected[0].width,r.projected[0].height,r.sight.rotation,r.sight.displacement,r.sight.outside,r.sight.safety,displayed?r.pair->leadMs:0.f,
                displayed?work.prediction-r.pair->requestMs:0.,ownLoad,displayed?r.pair->actorDelta:audit::ActorDelta{},
                s.isTrueDepth(),r.centerEyes,
                r.centerEyes?GetTickCount64()-reader.frame.info.capturedMs:0);
#endif
            const bool report=stereoPacing.pair(window,submitted,
                float(time.predictedDisplayPeriod)*1.e-6f,reader.frame.info.generation,
                projected && geometrySelected?shownScene:0u,
                s.cameraOrigin?0.f:lab::fittedBack.load(),lab::fittedHeight.load(),
                boom,reuses,work);
            if(projected && geometrySelected && geometrySelected_.load() && presenting &&
               !closing && !stop_ && !center_)
                r.materialEyes.afterProjection(r.device.Get(),r.ctx.Get());
            if(!time.shouldRender && !closing) {
                std::lock_guard guard(lock_);
                state_.message="Headset display paused";
                state_.asleep=true;
                state_.orbitPicture={};
                state_.worldReady=state_.projected=state_.stereo=state_.stage=state_.headingActive=false;
                state_.remembered=0;
                state_.coverage=0;
                continue;
            }
#endif
#ifdef GW2VR_HEAD_THREAD
            {
                std::lock_guard guard(lock_);
                state_.head=headState;
#ifdef GW2VR_PANES
                const auto p=r.paneRoom.report();
                state_.panes={p.on,p.failed,p.reason,p.open,p.opened,p.peak};
#endif
            }
#endif
            if (trackingLost || !anchor.valid || (waitingForGame && !staged)) {
                std::lock_guard guard(lock_);
                state_.asleep = false;
                state_.message = waitingForGame ? "Waiting for a fresh game frame..." : "Waiting for headset tracking...";
                state_.worldReady = state_.projected = state_.stereo = state_.stage = false;
                state_.orbitPicture={};
                state_.headingActive = false;
                state_.remembered = 0;
                state_.coverage = 0;
            } else if (end.layerCount) {
                std::lock_guard guard(lock_);
                state_.asleep = false;
                state_.projected = projected;
                // Only after submission. A repeated image retains its original
                // capture time. Stages never authorize a camera gesture.
                const auto& source=reader.frame.info;
                const TheaterSubmission submission{
                    Mode(s.mode),theaterDrawn && projected && !geometrySelected,
                    worldReady && !staged && s.immersive && !s.demo,
                    !stop_ && !closing && orbitFocus,!focus.lost && !focus.minimised,
                    source.panel==GamePanel::Ordinary && !source.cameraOnly && source.zFar>0 &&
                    source.lens.valid() && source.generation==bridge.generation()};
                state_.orbitPicture=submission.issue({source.generation,source.capturedMs,GetTickCount64(),r.screenPitch});
                state_.stage = staged;
                state_.portrait = staged?r.portrait:PortraitView{};
                state_.worldReady = worldReady;
                state_.headingActive = projected && r.headingActive;
                state_.remembered = projected ? r.surround.count() : 0;
                state_.stereo = projected || staged || end.layerCount == 2;
                state_.coverage = coverage;
                const Lens lens = reader.frame.info.lens;
                state_.horizontalFov = 114.59156f * std::atan(lens.tanX);
                state_.verticalFov = 114.59156f * std::atan(lens.tanY);
                if(projected)state_.message=s.demo?"Courtyard active":"Immersive view active";
                else if(staged && r.paneImages.layers()==PanelLayers::Map)state_.message="World map";
                else if(staged && portraitLayers(r.paneImages.layers()))state_.message="Character select";
                else if(staged && r.paneImages.layers()==PanelLayers::Loading)state_.message="Loading the world";
                else state_.message=s.immersive?"Waiting for the world":
                    (state_.stereo?"Depth stereo active":"Virtual screen active");
#ifdef GW2VR_LAB
                if(report) {
                    state_.pacing=window;
#ifndef GW2VR_EYE_AUDIT
                    state_.gpuQueries=r.gpuTime.counts();
                    state_.gpuParts=r.gpuTime.takeParts();
                    state_.gpuPriority=r.gpuPriority;
                    state_.imageOrder=r.lateImage.take();
#ifdef GW2VR_HEAD_THREAD
                    if(r.world) {
                        // The windows are drawn on this side.
                        const auto here=state_.gpuParts;
                        state_.gpuQueries=r.worldState.queries;state_.gpuParts=r.world->takeParts();
                        state_.gpuParts.ms[GpuParts::windows]=here.ms[GpuParts::windows];
                        state_.gpuParts.quiet[GpuParts::windows]=here.quiet[GpuParts::windows];
                        if(here.pairs)state_.gpuParts.runs[GpuParts::windows]=
                            unsigned(float(here.runs[GpuParts::windows])*float(state_.gpuParts.pairs)/float(here.pairs)+.5f);
                    }
#endif
#endif
                }
                if(!geometrySelected || !projected) state_.pacing={};
                if(geometrySelected && !projected && (!staged || r.paneImages.layers()==PanelLayers::None)) {
                    state_.message=worldReady ? "True VR Mode | Preparing both eyes" : "True VR Mode | Waiting for the world";
                } else if(projected && lab::shown) {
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
#ifdef GW2VR_RIG
                if(work.gpu>0) rigcost::pair(work.gpu);
#endif
                if(work.gpu>0) state_.gpuMs=state_.gpuMs>0 ? state_.gpuMs+.2f*(work.gpu-state_.gpuMs) : work.gpu;
                if(projected && geometrySelected) {
                    state_.sceneAge=unsigned(work.age);
                    ++state_.worldViews;
                    state_.worldAgeMs+=state_.sceneAge;
                    if(s.isTrueDepth()) {
                        ++state_.trueDepthViews;
                        if(r.centerEyes==3 && source.trueDepth) {
                            ++state_.centerPairs;
                            state_.turnRescues+=r.turnRescue;
                            state_.turnLimits+=r.turnLimited;
                            state_.sweeps.add(r.sweep,true);
                            state_.centerAgeMs+=GetTickCount64()-source.capturedMs;
                            if(source.sequence!=lastCenter || source.generation!=lastCenterGeneration) {
                                ++state_.centerSources;
                                lastCenter=source.sequence;lastCenterGeneration=source.generation;
                            }
                        } else switch(r.centerStep) {
                            case Runtime::CenterStep::NoSource:++state_.centerNoSource;break;
                            case Runtime::CenterStep::Seat:++state_.centerSeat;break;
                            case Runtime::CenterStep::Placement:++state_.centerPlacement;state_.sweeps.add(r.sweep,false);break;
                            case Runtime::CenterStep::Binding:++state_.centerBinding;break;
                        }
                    }
#ifdef GW2VR_HEAD_THREAD
                    if(displayed) {
                        state_.freshViews+=r.freshPair;
                        state_.easedViews+=r.headPace.ease()==1;
                        state_.fullEaseViews+=r.headPace.ease()>=2;
                        state_.head.missed=r.headPace.missed();
                    } else
#endif
                        ++state_.freshViews;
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
    lab::ownLoad=true;
    lab::displayedAgeMs=-1;
#endif
    active_ = false;
}
} // namespace vr
