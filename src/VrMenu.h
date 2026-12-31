#pragma once
#include "EyeResolutionControl.h"
#include "GamePhase.h"
#include "Hotkeys.h"
#include "IconPlace.h"
#include "PerfMonitor.h"
#include "ProMode.h"
#include "SceneryFeedback.h"
#include "Session.h"
#include <string>

struct ImVec4;
namespace vr {
namespace pane {enum class AltTab : uint8_t; struct Menus;}
// Everything GW2VR draws with ImGui. It knows nothing about the renderer or
// the add-on host: it reads one MenuView, edits Settings and returns wishes.
const char* modeName(Mode);

struct MenuView {
    enum class Tone { Good, Plain, Warn };
    bool trueVr{true};       // this build contains True VR
    bool busy{},stopping{};  // VR runs or starts
    int running{-1};         // the active Mode, -1 on the flat screen or when off
    Tone tone{Tone::Good};
    std::string title,text;  // the status line
    Status state;
    PerfView perf;
    float countdown{};       // seconds until an automatic start, or 0
    bool canRebuild{},canLearn{},learning{};
    bool mouseFilter{true};
    unsigned controllerHand{};
    bool handClick{};
    float drift{-1};
    unsigned scenerySupply{scenery::SceneryBudget::base};
    SceneryFeedback::Report scenery{};
    ClientAspect::State aspectState{};
    unsigned clientWidth{},clientHeight{};
    bool saveError{};
    bool served{};
    bool watching{},surveying{};
    const char* cameraReport{};
    const char* frameReport{};
    const char* probe{};     // the background camera test: its state or result
    bool probing{};
    pane::AltTab altTab{};   // can our Alt+Tab work at the moment
    uint64_t copied{},skipped{};
    pro::View pro{};
};
struct MenuWish {
    int mode{-1};   // switch to this Mode and start VR
    int prefer{-1}; // only remember this Mode
    bool start{},stop{},recenter{},changed{},rebuild{},learn{},watch{},survey{},restore{},toggle{},probe{};
    bool windows{}; // open the row of desktop windows and close this menu
    pro::Action pro{pro::Action::None};
};

class VrMenu {
public:
    // The main window. Returns with open=false after a click on its x.
    void window(bool& open,Settings&,const MenuView&,Hotkeys&,MenuWish&);
    void closed(Hotkeys&) noexcept; // the window is not shown on this frame
    // The rectangle comes back moved while the player drags it with Shift.
    void icon(const IconRect&,float scale,bool open,Settings&,const MenuView&,MenuWish&);
    // Under the icon. Never takes the keyboard.
    void quick(const IconRect&,const Settings&,const MenuView&,MenuWish&);
    void monitor(const IconRect&,const PerfView&,Settings&,MenuWish&);
    void reminder(const MenuView&,MenuWish&); // only in a safe frame outside Settings
    // The bar of another add-on host that shares our ImGui. Unknown when it
    // has none here: it is absent, or it draws with its own copy.
    enum class Bar { Unknown, Hidden, Shown };
    static Bar sharedBar(IconRect&);
    static bool over(float l,float t,float r,float b); // the main window touches this area
    // Every window of all add-ons that takes the mouse, in 0..1 of the screen.
    static void boxes(pane::Menus&) noexcept;
    void newWorld() noexcept {quickClosed_=false;}
    void cancelSizes() noexcept {resolution_.cancel();}
private:
    void start(Settings&,const MenuView&,MenuWish&);
    void picture(Settings&,const MenuView&,MenuWish&);
    void hudPage(Settings&,const MenuView&,MenuWish&);
    void mouse(Settings&,const MenuView&,MenuWish&);
    void keys(Settings&,Hotkeys&,MenuWish&,bool allowWindows);
    void advanced(Settings&,const MenuView&,MenuWish&);
    void performance(Settings&,const MenuView&,MenuWish&);
    EyeResolutionControl resolution_;
    float footerHeight_{},monitorGrabX_{},monitorGrabY_{};
    float pageHeights_[7]{};
    bool quickClosed_{},dragged_{},openPro_{};
    int waiting_{-1}; // KeyAction that listens for a key
    uint64_t waitUntil_{};
    int clash_{-1};   // the action whose new key is taken by another one
    KeyChord clashKey_{};
    const char* keyNote_{};
};

// Replaces every value a page shows by its default. Shortcuts, the icon and
// the way VR starts are personal and stay.
Settings restored(const Settings&);
} // namespace vr
