#pragma once
#include <filesystem>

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
    float behind = 8.f;
    float above = 5.f;
    bool effects = true;
    unsigned cameraOrigin = 0; // fixed, steady zoom, exact GW2 position
    bool worldCursor = true;
    bool arrowTurn = false; // Requires Turn Left / Right on the two arrow keys.
    float turnSensitivity = 100.f; // Percent of the independent right-drag scale.
    bool wheelZoom = true; // Scale the custom seat only during measured wheel zoom.
    bool wantsDepth() const { return immersive || (stereo && strength > 0); }
    void clamp();
    static Settings read(const std::filesystem::path&);
    bool write(const std::filesystem::path&) const;
};
}
