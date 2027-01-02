#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>
#include "HudPlacement.h"
#include "PlayMode.h"
#include "PlayerCamera.h"
#include "WorldStereo.h"
#include "ClientAspect.h"
#include "DeskWindow.h"
#include "DynamicLevels.h"
#include "SceneryBudget.h"

namespace vr {
// One key or side mouse button with modifiers. Scan codes follow the
// physical key, so a binding survives a keyboard layout change.
struct KeyChord {
    static constexpr uint16_t extended=0x100, mouse=0x200; // mouse + 3, 4 or 5
    static constexpr uint8_t ctrl=1, alt=2, shift=4;
    uint16_t code{};
    uint8_t mods{};
    explicit operator bool() const { return code!=0; }
    bool operator==(const KeyChord& o) const { return code==o.code && mods==o.mods; }
    bool operator!=(const KeyChord& o) const { return !(*this==o); }
    std::string text() const; // "ctrl+alt+sc2f", "none"
    static bool parse(const std::string&,KeyChord&);
};
enum class KeyAction : unsigned { Menu, Recenter, StartStop, FullScreen, NextMode, Performance, Windows, Count };

struct Settings {
    float width = 2.8f;    // metres
    float distance = 2.0f;
    float height = -0.10f;
    float strength = 0.25f;
    float focus = 5.0f;
    bool stereo = false;
    bool cursor = true;
    bool immersive = false;
    bool demo = false; // standalone tool only, never persisted
    bool staticSource = false; // standalone chart and courtyard reference never expire
    bool hud = true; // The game interface in Depth Mode.
    float worldScale = 1.f;
    unsigned stereoDepth=WorldStereo::normal; // True VR, independent of the theater and physical tracking
    float renderScale = .80f;
    bool lockHeading = false;
    bool desk = true; // Lab only, with lockHeading. Hold yaw during headset-driven free look.
    bool surround = false;
    bool horizontal = false; // Lock mouse pitch in True VR and True Depth only.
    unsigned detail = 1;
    // Legacy v3 fields. Fixed Mode ignores both lengths and the wheel
    // preference but round-trips them for users reverting the add-on.
    float behind = 8.f;
    float above = 5.f;
    bool effects = true;
    unsigned cameraOrigin = 0; // Fixed 0, Orbit 2 for either immersive renderer
    bool worldCursor = true;
    bool arrowTurn = false; // Requires Turn Left / Right on the two arrow keys.
    float turnSensitivity = 100.f; // Percent of the independent right-drag scale.
    float orbitSensitivity=100.f;      // True VR camera arm only
    float depthOrbitSensitivity=100.f; // GW2 free look inside the theater
    float trueDepthOrbitSensitivity=100.f; // Independent True Depth camera steering
    float playerHeight{},playerPitch{}; // Vertical metres, optical pitch in degrees
    bool controllerRay=true;
    PlayerCamera playerCamera() const noexcept {
        // Align the native image with the surrounding world without
        // overwriting the user's True VR camera adjustments.
        if(isTrueDepth())return PlayerCamera{0,0,trueDepthOrbitSensitivity}.bounded();
        return PlayerCamera{playerHeight,playerPitch,orbitSensitivity}.bounded();
    }
    bool wheelZoom = true; // v3 compatibility only
    bool fullZoom = true; // Fixed Mode uses GW2's measured orbit outside close-ups.
    unsigned eyePixels = 0; // Zero follows the runtime at renderScale. Otherwise square pixels per eye.
    // Independent of Depth Mode's full game image.
    bool gameHud = true, worldLabels = true;
    float hudForward = 0.f; // Metres the sheet moves away along the floor.
    float hudSize = 100.f, skillDrop = HudPlacement::defaultDrop, hudCurve = HudPlacement::defaultCurve;
    float hudLift{},hudBulge{};
    unsigned hudAspect=0; // True VR only. Zero always leaves the GW2 client alone.
    HudPlacement hudPlacement(float aspect) const noexcept {
        return HudPlacement::fit(aspect,hudSize,skillDrop,hudCurve,hudForward,hudLift,hudBulge);
    }
    float nameSize = 100.f;
    // A theater is centred on the desk, whereas the True VR HUD is
    // anchored at its lower edge. Never exchange their values on a switch.
    struct DepthLayout {
        static constexpr float limit=60.f;
        float size=100.f,down=0.f,forward=0.f,curve=0.f,nameSize=100.f;
        bool worldLabels=true;
        float lift{},bulge{};
        unsigned stereoDepth=WorldStereo::normal;
        bool room=true;
    } depthLayout;
    bool adaptiveWorld = true; // Dynamic resolution. Menus, names and the pointer always stay sharp.
    unsigned dynamicLevel = 2; // How far it may go: 1 light, 2 medium, 3 strong.
    // What the chosen level gives up: DynamicLevels.h. Level 0 is "No dynamic resolution".
    const DynamicLevel& level() const noexcept {return DynamicLevel::of(adaptiveWorld ? dynamicLevel : 0);}
    // The smallest world, in percent of the chosen eye resolution. WorldBudget has its own floor below that.
    unsigned leastWorld() const noexcept {return DynamicLevel::of(dynamicLevel).least;}
    float cursorSpeed = 125.f; // Percent. Slow aim stays precise at any value.
    bool keyboard = false; // An opening to the headset's own cameras, where the runtime offers it.
    DeskWindow::Place keyboardPlace;
    bool keyboardAuto = false; // Find the place from typing hands. The place above holds until then.
    unsigned keyboardLay = 0;  // Counts his wishes to find it with the controllers. Not saved.
    bool smoothMotion = true; // Fill the time between two poses of the game.
    bool smoothEdges = true;  // Soften staircase edges of the world, as the game's anti-aliasing does.

    // Version 4 fields, stored by name in settings.ini.
    unsigned mode = unsigned(Mode::Fixed); // Last mode, see PlayMode.h for persisted IDs.
    bool orbitBeforeTrueDepth = false; // Shared True VR / Depth choice while True Depth is selected.
    bool trueDepthOrbit = true; // Remember the third button when another renderer is selected.
    DepthDrive depthCamera() const noexcept {return depthDrive(validMode(mode));}
    bool isTrueDepth() const noexcept {return hybridMode(validMode(mode));}
    void selectMode(Mode selected) noexcept;
    Mode nextMode() const noexcept {return vr::nextMode(mode,orbitBeforeTrueDepth,trueDepthOrbit);}
    bool autoStart = false;     // Start VR in the last mode when a headset is connected.
    bool quickMenu = true;      // Small start / stop window at character select.
    bool showIcon = true;
    unsigned iconPlace = 0;     // 0 below the game's menu icons, 1 after them, 2 custom.
    unsigned iconSlots = 11;    // Icons in the game's own row, for place 1.
    float iconX = 0.f, iconY = 0.f; // Offset in pixels at interface scale 1.
    float interfaceScale = 1.f; // Last scale seen in a world, for character select.
    bool performance = false;   // Small performance display.
    // Fractions of the space available to the display. Until dragged,
    // or when icon placement is automatic, it lives beside the icon.
    float monitorX=-1.f,monitorY=-1.f;
    bool focusNotice = true;    // Say in the headset that the game lost focus.
    bool flatNotice = true;     // Say on the monitor that VR runs.
    bool menuGuard = true;      // Pause head steering while a right-click menu is open.
    unsigned aimLead = 0;       // Camera prediction for a ground cast: 0 automatic, 1 or 2 game frames, 3 none.
    bool aimSettle = false;     // Let our camera drag end before a cast key is sent.
    bool aimHold = false;       // Rest the camera from a skill key until its ring is placed.
    bool headThread = false;    // Experimental: own thread and rate for head motion.
    bool sceneSlots = false;    // Experimental: capture the next scene before the last is shown.
    bool shareGpu = true;       // Pass vertex and texture data on without the processor.
    unsigned sceneryMiB=scenery::SceneryBudget::medium; // Maximum, subject to available memory.
    unsigned sceneryLighting=0; // Every frame, per scene, or automatic based on measured cost.
    unsigned sceneryPace=0; // Full speed, balanced, or give more time to live poses.
    bool keepScenery = false;   // Experimental: keep still scenery outside the game camera.
    // Only this subset is selected by the Advanced preset. Keep the
    // neutral renderer constructor for tools, archived profiles and
    // legacy launchers. The actual player and Restore defaults opt in.
    template<class Apply> void recommendedFields(Apply set) {
        set(sceneryPace,0u);set(sceneryLighting,2u);
        set(smoothMotion,true);set(headThread,true);
        set(sceneSlots,false);set(keepScenery,true);
        set(sceneryMiB,unsigned(scenery::SceneryBudget::medium));set(detail,1u);
        set(effects,true);set(smoothEdges,true);set(shareGpu,true);
        set(width,2.8f);set(distance,2.f);set(height,-.10f);set(cursor,true);
    }
    bool recommended(bool apply=false) {
        bool same=true;
        recommendedFields([&](auto& field,auto value){
            if(field!=value){same=false;if(apply)field=value;}
        });
        return same;
    }
    std::array<KeyChord,size_t(KeyAction::Count)> keys{{
        {0x2f,KeyChord::ctrl|KeyChord::alt},{0x2e,KeyChord::ctrl|KeyChord::alt},{},
        {0x30,KeyChord::ctrl|KeyChord::alt},{},{},{0x11,KeyChord::ctrl|KeyChord::alt}}};
    bool panes = true;          // Windows of the desktop as floating windows in True VR.
    bool paneAltTab = true;     // Alt+Tab opens them. Needs a keyboard hook.
    bool paneInput = true;      // Click and type in them.
    std::vector<std::pair<std::string,std::string>> unknown; // Kept for newer builds.

    bool wantsDepth() const { return immersive || (stereo && strength > 0); }
    void clamp();
    // Only True VR upgrades the flat-screen preset in positional versions 1–3.
    enum class LegacyScreen { Preserve, Upgrade };
    static Settings read(const std::filesystem::path&, LegacyScreen = LegacyScreen::Preserve);
    // settings.ini, its backup, then the settings.txt of older builds, which
    // is never written again so that an older build still starts with it.
    static Settings load(const std::filesystem::path& folder, LegacyScreen = LegacyScreen::Preserve);
    static bool stored(const std::filesystem::path& folder);
    bool write(const std::filesystem::path&) const;
};
}
