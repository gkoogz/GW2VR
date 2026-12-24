#pragma once
#include "Types.h"

// Who has the focus, as states. No Windows calls. Package C, milestone 2.
namespace vr::pane {
struct Around{bool game{},user{},nobody{},elevated{},shell{},asked{},lease{};uint64_t now{};};
class UseMode{
public:
    const Focus& step(const Around&) noexcept {return state_;}
    void entering(Id) noexcept {}
    void entered(int64_t /*at*/) noexcept {}
    void failed(Refusal) noexcept {}
    void returning() noexcept {}
    void home() noexcept {}
    void kept() noexcept {}
    const Focus& state() const noexcept {return state_;}
private:
    Focus state_{};
};
} // namespace vr::pane
