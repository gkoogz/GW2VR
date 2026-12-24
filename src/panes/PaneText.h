#pragma once
#include "WindowCapture.h"

// Text of any language as pictures, drawn on the capture worker.
namespace vr::pane {
class PaneText{
public:
    void ask(uint32_t key,const wchar_t* text,float pixels,float maxWidth);
    Picture get(ID3D11Device*,uint32_t key) noexcept;        // empty until ready
    void clear() noexcept;
};
} // namespace vr::pane
