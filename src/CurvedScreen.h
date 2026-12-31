#pragma once
#include "PanelSurface.h"
#include <d3d11.h>
#include <wrl/client.h>

namespace vr {
// A private copy of one game image with a full mip chain. Text on a wide
// curved pane covers fewer eye pixels than desktop pixels, so sampling the
// original directly would shimmer. Lives on the headset device only.
class ScreenImage {
public:
    bool store(ID3D11Device*,ID3D11DeviceContext*,ID3D11ShaderResourceView* source) noexcept;
    bool store(ID3D11Device*,ID3D11DeviceContext*,ID3D11Texture2D* source) noexcept;
    void reset() noexcept {*this={};}
    ID3D11ShaderResourceView* view() const noexcept {return view_.Get();}
    unsigned width() const noexcept {return width_;}
    unsigned height() const noexcept {return height_;}
    explicit operator bool() const noexcept {return bool(view_);}
private:
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view_;
    unsigned width_{},height_{};
    DXGI_FORMAT format_{};
};

// The game transfers a full-height strip using one keyed texture. On the
// headset GPU split it into independent array slices *before* filtering.
// Even the coarsest mip used for the sky cannot bleed into the next row.
class PanelImages {
public:
    bool store(ID3D11Device*,ID3D11DeviceContext*,ID3D11ShaderResourceView*,
               PanelLayers,unsigned width,unsigned height) noexcept;
    void reset() noexcept {*this={};}
    PanelLayers layers() const noexcept {return layers_;}
    ID3D11ShaderResourceView* mapFor(unsigned w,unsigned h) const noexcept {
        return layers_==PanelLayers::Map && w==width_ && h==height_ ? view_.Get():nullptr;
    }
    ID3D11ShaderResourceView* view() const noexcept {return view_.Get();}
private:
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view_;
    unsigned width_{},height_{},mips_{};
    PanelLayers layers_{};
};

// Draws whole images on exactly the sheet used by the game HUD, for the
// world map, loading pictures and Nexus windows. Also draws the plain
// room that surrounds them when there is no world to stand in.
class CurvedScreen {
public:
    struct Sheet {
        ID3D11ShaderResourceView* image{};
        unsigned width{},height{};       // source pixels
        HudPlacement panel{};
        float scale=1;                   // world scale
        float opacity=1;
        bool transparent{};              // premultiplied display RGB with coverage
        float bounds[4]{0,0,1,1};        // used part of the image, in UV
        float cursorX=-1,cursorY=-1;     // normalized client position
        bool rightEye{};                 // explicit view index, even while leaning
        const PanelImages* images{};     // optional same-Present intermediate pictures
    };
    bool init(ID3D11Device*) noexcept;
    bool sheet(ID3D11DeviceContext*,ID3D11RenderTargetView*,unsigned w,unsigned h,const Eye&,const Sheet&) noexcept;
    bool room(ID3D11DeviceContext*,ID3D11RenderTargetView*,unsigned w,unsigned h,const Eye&,float scale,float opacity,
              const Sheet* backdrop=nullptr) noexcept;
private:
    struct Params;
    void begin(ID3D11DeviceContext*,ID3D11RenderTargetView*,unsigned w,unsigned h,const Params&) noexcept;
    static void finish(ID3D11DeviceContext*) noexcept;
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> sheetVertex_,roomVertex_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> sheetPixel_,roomPixel_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> params_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blend_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_;
    bool ready_{};
};
} // namespace vr
