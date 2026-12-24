#pragma once
#include "InputThread.h"

// Everything about real windows that may block.
namespace vr::pane {
class DeskWorker{
public:
    bool start(InputThread&) noexcept;
    void stop() noexcept;
};
} // namespace vr::pane
