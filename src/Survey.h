#pragma once

#include <string>

struct IDXGISwapChain;
namespace good_render { struct Moment; }

namespace vr {
// All calls, including arm(), are serialized on the game's render thread.
// The report contains descriptive metadata only. No GPU pointers survive a call.
class Survey {
public:
    void arm();
    bool armed() const { return armed_; }
    void observe(const good_render::Moment&);
    void finish(IDXGISwapChain* swap);
    const std::string& report() const { return report_; }

private:
    bool armed_ = false, camera_ = false;
    unsigned posts_ = 0, seen_ = 0;
    std::string report_;
};
} // namespace vr
