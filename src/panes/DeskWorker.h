#pragma once
#include "InputThread.h"

// Everything about real windows that may block.
//
// Milestone 1: brings a minimized window back below the game, and the game
// back to the front after Ctrl+Alt+W. Each Restore and each way home, asked
// for or by key, ends with one Answer.
namespace vr::pane {
class DeskWorker{
public:
    bool start(InputThread&) noexcept;
    void stop() noexcept;
private:
    Runner runner_;
};
} // namespace vr::pane
