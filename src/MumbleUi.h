#pragma once
#include <cstdint>

namespace vr {
// MumbleLink Context.uiState. A map can be competitive and focused at
// the same time. Only the map, focus and text bits own world input.
struct MumbleUi {
    static constexpr uint32_t mapOpen=1u,focused=8u,competitive=16u,textEntry=32u,inCombat=64u;
    static constexpr const char* blocked(uint32_t ui) noexcept {
        if(ui&mapOpen) return "World map open.";
        if(!(ui&focused)) return "Game reports focus lost.";
        if(ui&textEntry) return "Game text field active.";
        return nullptr;
    }
};
} // namespace vr
