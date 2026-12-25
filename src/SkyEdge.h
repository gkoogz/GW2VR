#pragma once
#include "LiveSwitch.h"

namespace vr::switches {
// Clouds that cross the edge of the picture the game is showing end there in
// a straight line, against made-up sky or a memory of another time. On, as
// before: the game's own sky keeps all its detail right up to that edge.
// Off: within eleven degrees of the edge, on both sides of it, the sky loses
// its detail scale by scale, so a cloud ends like a brush stroke (largest
// step between neighbouring pixels 10 -> 4 against unseen sky, 16 -> 8
// against a darker memory). The price of off, measured by the checker: about
// half of the sky inside the picture is softer at rest, and a sun three
// degrees wide near the top edge dims (250 of 255 becomes 223 five degrees
// inside the edge, 188 at three degrees). Not the default until it has been
// compared in the game. Two to four look-ups more per sky pixel near an edge
// when off, none when on.
inline LiveSwitch sharpSkyEdge{"sharp-sky-edge"};
// The shader's flag for "off"; the next free bit of Params.flags.
inline constexpr unsigned softSkyEdge=2097152u;
// The game camera stands behind the character and swings round it with every
// turn, the eyes are at the character's head. What stands near the camera
// hides a part of its sky that the eyes look past, and for that part there
// is only the memory. On, as before: the memory of a direction inside the
// game picture is dropped 1.6 s after something hid it, and a smooth guess
// in the exact outline of that thing takes its place (clouds of contrast
// 14.4 become 2.9: the pale patches with hard edges in open sky). Off: it is
// kept for 20 to 60 s with all its detail and joined to the picture softly
// (14.4 stay 14.4). The price of off: when the whole sky changes within
// seconds, the old sky stays that long in the outline of what hides it
// (moving trunk across two different skies: step 8 of 255 becomes 35). Not
// the default until it has been compared in the game. No look-up more.
inline LiveSwitch forgetHiddenSky{"forget-hidden-sky"};
inline constexpr unsigned keepHiddenSky=4194304u;
} // namespace vr::switches
