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
// Only with forget-hidden-sky off. Where kept sky meets the game picture, the
// two are of different age. On, as built first: they are mixed with the mean
// of six degrees along that line, which softens a real difference but lays a
// faint band along the outline of the hiding thing even when both are the
// same sky. Off: they are mixed only as far as they differ. The sky memory
// keeps, beside the ages, how brightness and age vary together; in a
// neighbourhood that holds kept and fresh sky that is exactly the difference
// of the two. Largest step between neighbouring pixels at the outline of a
// tower, on / off: clouds at rest 11 / 4 (20 / 5 above the tower; the true
// sky has 4); clouds that drifted 1.2 degrees since: 8 / 7; 5.5 degrees:
// 9 / 16; a sky that changed altogether 2.3 s ago: 35 / 35. Three look-ups
// more per sky pixel where ages meet when off, none when on.
inline LiveSwitch softenKeptSky{"soften-kept-sky"};
inline constexpr unsigned plainKeptSky=8388608u;
// Where the game's picture holds little sky (commit 4549d33). On: what it shows
// of it enters the colour of unseen sky slowly, over seconds. Off: at once.
inline LiveSwitch slowSmallSky{"slow-small-sky"};
inline constexpr unsigned quickSmallSky=16777216u;
// On: remembered and estimated sky is kept in the finished colours of the game's
// picture and reaches the eye in them, whatever colour curve is fitted to the
// scene. Off: it is kept without the curve and gets the one of the scene, which
// is another one in every scene: by night it is fitted almost without sky, by day
// it is made flatter than the game's own by a factor that keeps changing.
inline LiveSwitch finishedSky{"finished-sky"};
} // namespace vr::switches
