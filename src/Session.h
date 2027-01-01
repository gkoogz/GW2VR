#pragma once
#include "LateImage.h"
#include "Bridge.h"
#include "EyeResolution.h"
#include "FocusNotice.h"
#include "HeadSample.h"
#include "DepthOrbit.h"
#include "KeyFinder.h"
#include "LensBands.h"
#include "MenuFeed.h"
#include "SessionEnd.h"
#include "PortraitView.h"
#include "Settings.h"
#include "StereoPacing.h"
#include "StereoGpuTime.h"
#include <memory>
#include <string>
#include <thread>

namespace vr {
struct Status {
    std::string message = "Ready to start";
    std::string headset;
    bool error = false;
    bool stereo = false;
    bool projected = false;
    TheaterPicture orbitPicture{};
    // A valid world and tracked eyes can be ready for capture while the
    // compositor is still showing the map or waiting for a geometry pair.
    bool worldReady = false;
    bool headingActive = false;
    unsigned remembered = 0;
    float coverage = 0;
    float horizontalFov = 0, verticalFov = 0;
    unsigned width = 0, height = 0;
    EyeLimits eyeLimits{};
    EyeSizePair submitted{},worldSize{};
    float lensCoverage=1;
    LensReport lensMask[2]{};
    bool resizeFailed = false;
    // Last submitted OpenXR angles, in radians. Each eye is asymmetric.
    struct Frustum { float left{},right{},up{},down{}; } headsetFov[2]{};
    uint64_t presented = 0;
    // Successful two-view projection submissions. Count both submitted
    // rectangles at their actual sizes, across resizes and screen changes.
    uint64_t projectionPairs = 0, projectionPixels = 0;
    // Head-tracked pairs without a live world: the map, loading, startup.
    bool stage = false;
    PortraitView portrait{};
    uint64_t stagePairs = 0, stagePixels = 0;
    StereoPacing::Report pacing{};
    StereoGpuTime::Counts gpuQueries{};
    bool passthrough=false; // the runtime can blend its camera view
    KeyFinder::Report keys{};
    // For the performance display and the automatic start.
    float gpuMs=0;         // both eyes, smoothed
    float displayMs=0;     // fastest display period of this session
    unsigned sceneAge=0;   // ms, of the world in the last pair
    uint64_t scenes=0;     // different worlds shown
    // Cumulative counts of projected world views only. A fresh stereo draw
    // can reuse a scene. A refresh of the head view can reuse both.
    uint64_t worldViews{},freshViews{},worldAgeMs{};
    // Source pair supplied to both shaders. Visibility is determined
    // per pixel and never inferred from presentation or read back here.
    uint64_t trueDepthViews{},centerPairs{},centerSources{},centerAgeMs{};
    // Mutually exclusive reasons for views without a center. A rescue
    // and a limited surround are subsets of the successful pairs.
    uint64_t centerNoSource{},centerSeat{},centerPlacement{},centerBinding{},turnRescues{},turnLimits{};
    SweepCounts sweeps{};
    uint64_t easedViews{},fullEaseViews{};
    bool asleep=false;     // the headset asks for no images
    SessionEnd end=SessionEnd::None;
    GpuParts gpuParts{};
    int gpuPriority=0;
    // The headset's own rate while the world has its own thread. Rates are
    // per second, over the last two seconds.
    struct Head {
        bool active{},failed{};
        float shown{},world{},ageMs{},warpMs{},gpuMs{};
        float intervalMs{},latencyMs{},charge{},periodMs{};
        unsigned missed{},ease{},serial{};
        EyeSizePair size{};
        std::shared_ptr<const std::string> reason; // why it stopped for this session
    } head;
    // Windows of the desktop in the headset. Counts only.
    struct Panes {
        bool on{},failed{};
        const char* reason{};       // a fixed text, why they are off for this session
        unsigned open{},opened{},peak{};
    } panes;
    LateImage::Window imageOrder; // when the headset's picture was taken, in the last window
    std::shared_ptr<const std::string> extensions; // names the runtime offers, set once per session
};

class Session {
public:
    ~Session();
    void start(LUID adapter, const Settings&);
    void requestStop() { stop_ = true; headSample.invalidate(); }
    void join();
    bool active() const { return active_; }
    bool running() const { return active_ && !stop_; } // also while the headset sleeps
    bool capturing() const { return capture_ && !stop_; }
    void recenter() { center_ = true; headSample.invalidate(); }
    void configure(const Settings&);
    void selectGeometry(bool wanted) { geometrySelected_ = wanted; }
    // A new renderer needs a fresh capture on its own device. The producer
    // consumes this once, at a game-frame boundary.
    bool takeRendererChange() noexcept {return rendererChanged_.load() && rendererChanged_.exchange(false);}
    // The window whose process must have the Windows foreground. Without
    // one the headset never reports lost focus.
    void gameWindow(HWND window) { gameWindow_ = window; }
    // How the player reads the key that opens windows and leads home.
    void homeKey(std::wstring name) { std::lock_guard guard(lock_); homeKey_=std::move(name); }
    FocusWatch::State focus() const { return focus_.load(); }
    Status status();
    Bridge bridge;
    MenuFeed menus; // add-on windows, drawn over the live world only
private:
    void run(LUID);
    void message(const std::string&, bool error = false, SessionEnd end = SessionEnd::None);
    std::thread worker_;
    std::mutex lock_;
    Settings settings_;
    std::wstring homeKey_;
    Status state_;
    std::atomic<bool> active_{false}, stop_{false}, center_{false}, capture_{false};
    std::atomic<bool> geometrySelected_{false};
    std::atomic<bool> rendererChanged_{false};
    std::atomic<HWND> gameWindow_{};
    std::atomic<FocusWatch::State> focus_{FocusWatch::State{}}; // written by the worker
};
}
