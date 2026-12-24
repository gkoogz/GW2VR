#include "InputThread.h"

// Package C.
namespace vr::pane {
bool withhold(HWND,UINT,WPARAM,LPARAM) noexcept {return false;}
bool InputThread::start() noexcept {return false;}
void InputThread::stop() noexcept {}
void InputThread::drop() noexcept {}
bool InputThread::arm() noexcept {return false;}
void InputThread::disarm() noexcept {}
bool InputThread::settle() noexcept {return false;}
} // namespace vr::pane
