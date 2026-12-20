#pragma once
#include <string>

namespace vr {
struct CapturedBatch;
// Calibrate each orthographic atlas tile separately against same-frame
// scene surfaces. Emit camera-local geometry only for validated tiles.
std::string calibrateShadows(CapturedBatch& frame);
}
