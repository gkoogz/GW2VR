#pragma once
#include "WindowCapture.h"

// Text of any language as pictures, drawn on the capture worker. White, with
// smileys in their own colours.
namespace vr::pane {
class PaneText{
public:
    // The same call again costs nothing, so it may come with every refresh.
    // pixels: size of the letters in the picture. A line feed starts a new
    // line, three at most. What does not fit ends in "...". While text keeps
    // changing it is drawn twice a second, and the old picture stays until
    // the new one is ready.
    void ask(uint32_t key,const wchar_t* text,float pixels,float maxWidth);
    // Empty until ready. One line is 2 times pixels high, each further one
    // adds 1.5, unless unusual letters need more. At least a quarter of
    // pixels stays free all round.
    Picture get(ID3D11Device*,uint32_t key) noexcept;
    void clear() noexcept;
private:
    struct State;
    std::shared_ptr<State> state_;
};
namespace feed {
// The drawing itself. Needs COM on the calling thread.
bool letters(const std::wstring&,float pixels,float maxWidth,Bitmap&);
}
} // namespace vr::pane
