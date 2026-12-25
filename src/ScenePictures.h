#pragma once
#include "LiveSwitch.h"

namespace vr::switches {
// Every scene the eyes take over arrives as two pictures of the game's size
// (colour and depth) that are copied into private pictures of the eye side.
// Making those two anew for every scene costs the thread that reads the scene
// several milliseconds of processor time (the headset thread in the ordinary
// mode), 15 to 30 times a second. On: the private pictures of scenes that
// nobody shows any more are written again (tests/MatchedFrame.h keeps up to
// four of each per capture lane; one that is still held is never touched, and
// each scene still gets a view of its own). Same bytes, same order of work on
// the card. Off: two new pictures per scene, as before.
inline LiveSwitch scenePictures{"scene-pictures"};
} // namespace vr::switches
