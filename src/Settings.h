#pragma once
#include <filesystem>
#include "HudPlacement.h"
#include "DeskWindow.h"

namespace vr {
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
    bool hud = true;
    float worldScale = 1.f;
    float renderScale = .80f;
    bool lockHeading = false;
    bool desk = true; // Lab only, with lockHeading. Hold yaw during headset-driven free look.
    bool surround = false;
    bool horizontal = true; // Lab geometry only. Leave head pitch independent.
    unsigned detail = 1;
    // Legacy v3 fields. Fixed Mode ignores both lengths and the wheel
    // preference but round-trips them for users reverting the add-on.
    float behind = 8.f;
    float above = 5.f;
    bool effects = true;
    unsigned cameraOrigin = 0; // Fixed Mode 0, Orbit mode 2
    bool worldCursor = true;
    bool arrowTurn = false; // Requires Turn Left / Right on the two arrow keys.
    float turnSensitivity = 100.f; // Percent of the independent right-drag scale.
    bool wheelZoom = true; // v3 compatibility only
    unsigned eyePixels = 0; // Zero follows the runtime at renderScale. Otherwise square pixels per eye.
    // Independent of Depth Mode's full game image.
    bool gameHud = true, worldLabels = true;
    float hudSize = 100.f, skillDrop = HudPlacement::defaultDrop, hudCurve = HudPlacement::defaultCurve;
    float nameSize = 100.f;
    bool adaptiveWorld = true; // Preserve full-resolution controls at every setting.
    float cursorSpeed = 125.f; // Percent. Slow aim stays precise at any value.
    bool keyboard = false; // An opening to the headset's own cameras, where the runtime offers it.
    DeskWindow::Place keyboardPlace;
    bool smoothMotion = true; // Fill the time between two poses of the game.
    bool menus = true; // Nexus and other add-on windows on the same sheet as the game HUD.
    bool wantsDepth() const { return immersive || (stereo && strength > 0); }
    void clamp();
    static Settings read(const std::filesystem::path&);
    bool write(const std::filesystem::path&) const;
};
}
