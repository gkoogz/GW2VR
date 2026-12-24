#include "PaneText.h"

// Package A.
namespace vr::pane {
void PaneText::ask(uint32_t,const wchar_t*,float,float) {}
Picture PaneText::get(ID3D11Device*,uint32_t) noexcept {return {};}
void PaneText::clear() noexcept {}
} // namespace vr::pane
