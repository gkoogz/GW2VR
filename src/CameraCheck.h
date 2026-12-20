#pragma once

#include "good_render.h"
#include <string>

namespace vr {
// Check a single documented Good Render camera snapshot. Returns no world coordinates.
std::string inspectCamera(const good_render::Camera& camera);
} // namespace vr
