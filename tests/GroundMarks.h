#pragma once
#include "MatchedFrame.h"
#include <array>

namespace vr {
// GW2 paints rings, combo fields and skill marks on the ground late, among
// the particles. Such a draw has no surface of its own. It covers a volume,
// ignores the depth test and reads the scene depth to find the ground.
// Colour before and after each run of these draws isolates their exact
// contribution, so particles in front of a mark cannot hide it.
struct GroundMarks {
    static constexpr unsigned limit=3; // separate runs in one scene
    enum Refusal : unsigned {Target, View, Vertex, Program, DepthInput, Camera, Limit, Copy, Refusals};
    std::array<MatchedFrame,limit> runs;
    unsigned count{},draws{};
    unsigned copies{}; // whole pictures copied for the runs, two for each
    std::array<unsigned,Refusals> refused{};
};
}
