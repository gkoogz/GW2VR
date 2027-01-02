#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <memory>
#include <mutex>
#include <atomic>
#include <cstdint>
#include "View.h"
#include "DeskTurn.h"
#include "MouseElevation.h"
#include "DrawCamera.h"
#include "TravelScreen.h"
#include "CameraTrack.h"
#include "NativeSweep.h"
#include "PointerBounds.h"
#include "OrbitSites.h"
#include "PointerField.h"
#include "PointerPatch.h"
#include "HudFrame.h"
#include "good_render.h"
namespace good_render { struct Moment; }

namespace vr {
using Microsoft::WRL::ComPtr;
void check(HRESULT hr, const char* operation);
LUID adapterId(ID3D11Device*);
bool sameAdapter(LUID, LUID);

// Optional producer-thread samples. publish copies these values under
// the pose lock, even when no new texture can be queued.
struct ViewMotion {
    const float* feet{};
    float turn{};
    bool nativePair{};
    PointerGrid grid{};
    HudSource hud{};
    bool mousePan{};
    float confirmed{};
    float panelOpen=1; // the game's own map animation, 0 closed to 1 open
    PanelLayers layers{};
    ID3D11Texture2D* panelAtlas{}; // borrowed only through publish()
    bool trueDepth{}; // ordinary native gameplay can also use the pre-HUD picture
    MouseElevation elevation{};
};

struct FrameInfo {
    unsigned width = 0, height = 0;
    float zFar = 0;
    float cursorX = -1, cursorY = -1;
    uint64_t sequence = 0;
    Lens lens;
    good_render::Camera camera{};
    uint64_t generation = 0, capturedMs = 0;
    float deskYaw=DeskTurn::unset;
    float pointerPhase{};
    PointerFlash edge{};
    bool mapped{};
    PointerContact cursorContact{};
    GamePanel panel=GamePanel::Ordinary;
    float panelOpen=1;
    // The native world has its own paired material packet. This path
    // carries the camera, an optional pointer tile and isolated UI.
    bool cameraOnly{};
    PointerGrid grid{};
    PointerRect pointerTile{};
    uint32_t map{}; // GW2 map number, 0 if this path does not know it
    PanelLayers layers{};
    // A matched pre-HUD world and full depth accompany a native camera.
    // width and height still describe the hand and HUD, not the scene raster.
    bool trueDepth{};
    // These coordinates and the clock are from this native image only.
    // Never borrow an interpolated or later avatar to validate a turn.
    struct Pivot {double clock{};float feet[3]{};NativeSweep::Mark sweep{};} pivot{};
    float mousePitch{}; // signed degrees, resolved with this image
};

struct SharedFrames;
struct Sample {
    FrameInfo info;
    ComPtr<ID3D11ShaderResourceView> color, world, depth;
    // Private per-packet effect output. Never reused as a history layer.
    ComPtr<ID3D11ShaderResourceView> effectColor, effectDepth;
    float effectSlope{},effectOffset{};
    // Lit opaque and post-surface color from the same game frame.
    ComPtr<ID3D11ShaderResourceView> opaqueColor,surfaceColor;
    // Colour around each late run of marks painted on the ground.
    std::array<ComPtr<ID3D11ShaderResourceView>,3> markBefore,markAfter;
    unsigned marks{};
    bool separated{};
    bool ownEdges{}; // This packet labels verified single-surface colours in the separated image.
    // Unused during normal play. The diagnostic target may retain the
    // unmodified reference until the corresponding eye pair is measured.
    ComPtr<ID3D11ShaderResourceView> auditSource;
    // Seven RGB coefficients shared by both eyes for this scene only.
    // No source silhouettes or screen-space masks may enter this stage.
    ComPtr<ID3D11ShaderResourceView> displayCurve;
    // One scalar response and its fit diagnostics. No source-space
    // bloom image survives the separation of this packet.
    ComPtr<ID3D11ShaderResourceView> displayBloom;
    bool observerLight{}; // world contains the paired directional correction
    std::shared_ptr<const HudFrame> hud;
    ComPtr<ID3D11ShaderResourceView> hudColor;
    ComPtr<ID3D11ShaderResourceView> panelAtlas;
};

// Single producer (GW2), single consumer (OpenXR). The CPU lock only protects
// publication and resource lifetime. Keyed mutexes synchronize GPU access.
class Bridge {
public:
    class Reader {
    public:
        bool update(Bridge&, ID3D11Device*, ID3D11DeviceContext*, bool staticSource=false, bool keepFlat=false);
        Sample frame;
    private:
        bool transfer(const std::shared_ptr<SharedFrames>&,const std::shared_ptr<SharedFrames>&,
                      ID3D11Device*,ID3D11DeviceContext*);
        void registerWorld() noexcept;
        DrawCamera::Ticket registration_;
        std::shared_ptr<struct ReadState> source_;
    };

    // Only the producer calls these. No references to GW2 targets survive a call.
    void onWorld(const good_render::Moment&,const DrawCamera::Ticket& registration={});
    void discardWorld() { pending_ = 0; pendingView_.reset(); }
    // Test rig, a picture whose world was not drawn (tests/SparePicture.h): put
    // the last full one under the interface. The depth keeps the camera it was
    // drawn with, poses and the interface get the new one.
    bool coverWorld(const good_render::Moment&);
    const good_render::Camera& liveCamera() const noexcept {return pendingCamera_;}
    const Lens& liveLens() const noexcept {return pendingLens_;}
    ID3D11Texture2D* pendingWorld() const noexcept {return pending_>0 ? world_.Get() : nullptr;}
    // Borrowed only on the producer, until the next publish/discard.
    struct PendingRay {
        const good_render::Camera& camera;
        Lens lens;
        ID3D11Texture2D* depth;
        float farMetres;
        // Independent matrix evidence for these pixels only. The live
        // camera above remains the reference for current input.
        DrawCamera::Ticket registration{};
    };
    PendingRay pickSource() const noexcept {
        if(covered_) return {depthCamera_,depthLens_,pending_>0?depth_.Get():nullptr,pending_,pending_>0?depthView_:nullptr};
        return {pendingCamera_,pendingLens_,pending_>0?depth_.Get():nullptr,pending_,pending_>0?pendingView_:nullptr};
    }
    bool publish(ID3D11Texture2D*,float cursorX,float cursorY,DeskDrag drag=DeskDrag::Disabled,
                 bool mapped=false,PointerContact contact={},ViewMotion motion={},
                 GamePanel panel=GamePanel::Ordinary);
    // Only a validated in-world opaque callback may submit movement.
    bool earlyStep(const float* position,const float* feet,double ms) {
        std::lock_guard lock(poseLock_);
        return track_.earlyStep(generation_.load(),ms,position,feet);
    }
    void recenterDesk() noexcept {desk_.reset();}
    void suspendDesk() noexcept {desk_.suspend();}
    // Called on the stereo thread once per eye pair. The producer never
    // waits for graphics commands, shared resources or GPU fences here.
    TrackedView latest(FrameInfo& frame);
    uint64_t generation() const noexcept {return generation_.load();}
    float deskHeading() const noexcept {return desk_.yaw;}
    float sourceHeading() const noexcept {return desk_.previous;}
    bool clearOrbitStart(ID3D11Texture2D* back,POINT* offset=nullptr,OrbitSites* attempts=nullptr);
    void reset();
    std::atomic<uint64_t> copied{0}, skipped{0};
    std::atomic<unsigned> hudQueued{0},hudAdvanced{0},hudFallback{0},busyWriter{0};
private:
    ComPtr<ID3D11Texture2D> world_, depth_;
    ComPtr<ID3D11Texture2D> orbitBefore_,orbitAfter_;
    float pending_ = 0;
    DrawCamera::Ticket pendingView_;
    Lens pendingLens_;
    good_render::Camera pendingCamera_{};
    good_render::Camera depthCamera_{};
    Lens depthLens_;
    DrawCamera::Ticket depthView_;
    bool covered_{},matchedRaster_{};
    std::atomic<bool> fullNative_{false};
    std::atomic<uint64_t> generation_{1};
    uint64_t previousMs_ = 0;
    bool hadWorld_ = false;
    DeskTurn desk_;
    PointerBounds pointer_;
    std::mutex poseLock_;
    CameraTrack track_;
    NativeSweep sweep_;
    PointerGrid hand_{};
    PointerFlash handEdge_{};
    unsigned flatFrames_ = 0;
    friend struct BridgeReaderTest;
    std::mutex lock_;
    std::shared_ptr<SharedFrames> slot_,standby_;
    uint64_t retryStandby_=0;
};
}
