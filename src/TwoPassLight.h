#pragma once
#include "LiveSwitch.h"

namespace vr::switches {
// The card shades pixels in batches that all walk through the same steps: a
// batch with one pixel in a dear branch pays for the whole branch. The pixels
// inside the game's picture whose depth does not match it (thin outlines
// beside every figure and blade, 3 to 5 % of an eye) take the dearest branch
// of the light program and sit in three times as many batches as they would
// fill. On: the eye's light is drawn twice. The first pass finishes every
// other pixel and marks it in a private depth picture; the second pass runs
// the unchanged program, and the card throws the marked pixels away before
// shading, so the outline pixels fill their batches. Same program text and
// the same inputs for every pixel: the picture is the same bit for bit.
// Off: one pass, as before. Kept in its own header, as CornerLight.h is.
inline LiveSwitch lightTwoPass{"light-two-pass"};
} // namespace vr::switches
