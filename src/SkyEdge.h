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
} // namespace vr::switches
