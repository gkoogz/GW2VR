#pragma once
#include "LiveSwitch.h"

namespace vr::switches {
// Ground or wall that a figure hides from the game but not from an eye gets
// its light from the ground the game did see beside the figure, or the
// figure's outline shows on it as a step in the light. Close to the outline
// two small rings of look-ups find that ground. Further in (behind a hand,
// or the player seen from a head that has moved) they see only the figure.
// On, as before: four more look-ups 15 game pixels out in fixed directions
// with a small say, which can jump over a narrow shadow or glow. Off: from
// there the search walks along the one line on which the eye's own ray
// passes the figure, finds the outline on the side the eye looks past, and
// takes the light of the ground just outside it, with all its say up to
// about 25 game pixels in and none from 40 on. No draw and no pass more
// either way; off, those pixels alone take three look-ups of colour where
// there were four, and up to twelve reads of depth.
// The new search is not the default yet: in a test scene it wins clearly,
// in recordings it is sometimes better and sometimes only different, and
// nothing so far says which of the two is nearer to the truth there.
inline LiveSwitch fixedJoin{"fixed-join"};
// The shader's flag for "off"; the next free bit of Params.flags.
inline constexpr unsigned towardOutline=1048576u;
} // namespace vr::switches
