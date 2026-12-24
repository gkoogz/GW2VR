#pragma once
#include "PanePainter.h"
#include "Switcher.h"
#include "WindowCapture.h"

// Windows and panel as quads and labels. Package B.
namespace vr::pane {
struct Dressed{const Item* item{};Picture picture,popups[maxPopups],icon,title,note;
               Box covers[maxCovers]{};uint8_t coverCount{};
               Part hover{};float opacity{1};bool used{},dragging{},iconic{},pulse{};};
inline void drawPane(PanePainter&,const Dressed&,bool /*controlsOnly*/=false) noexcept {}
inline void drawSwitcher(PanePainter&,const Switcher&,const Dressed*,unsigned /*count*/,const Picture& /*hint*/) noexcept {}
inline void drawLine(PanePainter&,const View&,const Picture& /*text*/,float /*toYaw*/,float /*opacity*/) noexcept {} // looking away
} // namespace vr::pane
