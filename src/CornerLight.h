#pragma once
#include "LiveSwitch.h"

namespace vr::switches {
// The corners of an eye picture outside the circle around the lens axis
// that reaches its farthest side (21 % of a square, even-sided picture; the
// circle of the dynamic resolution levels at rim 1) are the last thing a
// lens shows, if it shows them at all, and nearly all of that ground lies outside the game's own
// picture: its light is made up from far-away tiles, up to 96 look-ups per
// pixel. On: that full sum, as before. Off: the same levels there, but the
// four enclosing knots instead of sixteen from the third level on, as inside
// the lens (64 look-ups become 16); nothing inside the circle changes.
// Shadows that reach into a corner stay (the two fine levels are untouched).
// Both eyes of a pair take the same choice: it is read with the left eye.
// Kept here, not in LiveSwitch.h, so that two areas adding a switch in the
// same hour do not collide again.
inline LiveSwitch cornerLight{"corner-light"};
// The shader's flag for "off"; the next free bit of Params.flags.
inline constexpr unsigned cheapCornerLight=524288u;
} // namespace vr::switches
