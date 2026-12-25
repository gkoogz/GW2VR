#pragma once
#include "LiveSwitch.h"

namespace vr::switches {
// What the game's own picture does not show is lit by an estimate: ground
// behind a pillar or a person, everything beyond the edge of that picture.
// The game camera swings around the character, a metre for four degrees of
// the head, so with every new scene other places are hidden and the estimate
// starts from other neighbours. Each such place jumped between the measured
// light, a picture up to 750 ms old and the estimate.
// On: each eye remembers the light of every place it drew, as the ratio
// between finished colour and plain material, with how surely the game
// showed it. A place that was measured keeps that light when it is hidden,
// and lets go of it over seconds. An estimate glides instead of jumping.
// Off: every scene is estimated afresh, as before.
inline LiveSwitch lightMemory{"light-memory"};
// The lamps, the sun with its shadow maps and the sky are read from the game,
// and the light of a place its camera does not see is worked out from them.
// Off: that light is guessed from the nearest places the camera does see
// (TrueLight.hlsli).
inline LiveSwitch trueLight{"true-light"};
// The game's picture reaches the eyes through a filter that is equally sharp
// at every position. Off: bilinear filtering, which sharpens and blurs fine
// texture in turn as the head moves (SteadyPicture.hlsli).
inline LiveSwitch steadyPicture{"steady-picture"};
// Rig only. Off: paints where the light of each place comes from.
inline LiveSwitch plainLight{"plain-light"};
} // namespace vr::switches
