#include "WindowList.h"

// Package A.
namespace vr::pane {
bool listed(const Facts&) noexcept {return false;}
void Recent::seed(const std::vector<HWND>&) {}
void Recent::front(HWND) noexcept {}
void Recent::sort(std::vector<Entry>&) const {}
} // namespace vr::pane
