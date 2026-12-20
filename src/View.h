#pragma once

namespace vr {
// Right handed, metres, +Y up, -Z forward, quaternion xyzw.
// left/right/down/up are signed tangents from the XR runtime, not angles.
struct Eye {
    float orientation[4] = {0, 0, 0, 1};
    float position[3] = {};
    float left = -1, right = 1, down = -1, up = 1;
};

// The source camera is the origin of a new local coordinate system each
// game frame. Never add the game's global map position to the XR pose.
struct Lens {
    float tanX = 0, tanY = 0;
    bool valid() const { return tanX > 0 && tanY > 0; }
    static Lens perspective(float verticalRadians, float aspect);
};

float rotationCoverage(const Eye& eye, Lens lens);
}
