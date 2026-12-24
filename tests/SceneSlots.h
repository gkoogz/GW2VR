#pragma once
#include <atomic>

namespace vr::lab {
// Experimental. Start capturing the next scene while the last one is still
// on its way to the headset. Off keeps the single capture as it always was.
inline std::atomic<bool> sceneSlots{false};
}
