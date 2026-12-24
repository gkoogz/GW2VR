#include "PanePainter.h"

// Package B.
namespace vr::pane {
bool PanePainter::init(ID3D11Device*) noexcept {return false;}
void PanePainter::begin(ID3D11DeviceContext*,ID3D11RenderTargetView*,unsigned,unsigned,const Eye&,float) noexcept {}
void PanePainter::draw(const Quad&) noexcept {}
void PanePainter::ring(const Sight&,float,float,float) noexcept {}
void PanePainter::end() noexcept {}
} // namespace vr::pane
