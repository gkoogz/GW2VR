#pragma once
#include "Board.h"
#include "DeskWorker.h"
#include "PaneLook.h"
#include "PaneText.h"
#include "Ring.h"
#include "Shelf.h"

// Ties the parts together on the headset thread. Its public part belongs to
// the integration, package E.
namespace vr::pane {
class PaneRoom{
public:
    bool busy() const noexcept {return false;}               // a window or the panel is open
};
} // namespace vr::pane
