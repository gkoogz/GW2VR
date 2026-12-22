#pragma once
#include "Bridge.h"
#include "HudPlacement.h"
#include "Settings.h"

namespace vr {
// A single snapshot and rectangle partition for both eyes. Submit after
// world post-processing, before the stereoscopic pointer.
class HudDraw {
    struct Rect {
        float u0,v0,u1,v1,z;
    };
    struct Params {
        float panel[16],skills[16],world[16];
        float atlas[4];
    };
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11InputLayout> layout_;
    ComPtr<ID3D11Buffer> rectangles_,params_;
    ComPtr<ID3D11BlendState> blend_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11RasterizerState> raster_;
    std::shared_ptr<const HudFrame> frame_;
    unsigned capacity_{},panels_{},words_{};
    bool ready_{};
    bool init(ID3D11Device*);
    bool partition(ID3D11DeviceContext*,const std::shared_ptr<const HudFrame>&);
public:
    struct Pair {
        const Sample* image{};
        HudPlacement panel{},skills{};
        float scale{};
        bool hud{},names{};
        // Match mapHover. The grid always holds the original physical
        // hand sample, even after locating a newer 3D world ray.
        const HudPlacement* control(const FrameInfo& f) const noexcept {
            // A world ray can be clamped to the bottom of the desktop
            // as the player looks up. That is not a visit to the XP bar.
            return f.mapped && f.grid ? over(f.grid.x,f.grid.y):nullptr;
        }
        bool onControl(FrameInfo& f) const noexcept {
            if(!control(f))return false;
            f.cursorX=f.grid.x;
            f.cursorY=f.grid.y;
            return true;
        }
        const HudPlacement* over(float x,float y) const noexcept {
            if(!hud || !image || !image->hud)return nullptr;
            switch(image->hud->over(x,y)) {
                case HudPlane::Skills:return &skills;
                case HudPlane::Panel:return &panel;
                default:return nullptr;
            }
        }
    };
    Pair prepare(ID3D11DeviceContext*,const Sample&,const Settings&,uint64_t now) noexcept;
    bool draw(ID3D11DeviceContext*,ID3D11RenderTargetView*,unsigned w,unsigned h,
              const Eye& desk,const Eye& world,const good_render::Camera& source,const Pair&) const noexcept;
};
} // namespace vr
