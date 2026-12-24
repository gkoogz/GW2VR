#pragma once
#include "Types.h"
#include <d3d11.h>

// Rounded rectangles on a curved pane. One shader.
namespace vr::pane {
struct Quad{const Pane* pane{};float x{},y{},halfWidth{},halfHeight{}; // du from the middle of the pane
            float radius{},line{};float colour[4]{1,1,1,1};
            ID3D11ShaderResourceView* image{};float uv[4]{0,0,1,1};float fadeLeft{},fadeRight{};bool mask{};};
class PanePainter{
public:
    bool init(ID3D11Device*) noexcept;
    void begin(ID3D11DeviceContext*,ID3D11RenderTargetView*,unsigned w,unsigned h,const Eye&,float worldScale) noexcept;
    void draw(const Quad&) noexcept;
    void ring(const Sight&,float range,float red,float opacity) noexcept;
    void end() noexcept;
};
} // namespace vr::pane
