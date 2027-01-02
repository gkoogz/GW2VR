#pragma once
#include "MenuFeed.h"
#ifdef GW2VR_TEST_ADDON_WINDOWS
#include "AddonWindows.h"
#endif
#include <cstdint>

struct ImDrawData;
namespace vr {
// Repeats the finished Nexus overlay into a transparent image. The
// original geometry gives exact edges and coverage, so nothing has to be
// subtracted from the game picture and no pixel is read back. Runs once
// after Nexus has drawn, never between two draws of the game.
class MenuCapture {
public:
    // Hides the feed when no window is open. Skips unchanged content.
    void update(ID3D11Device*,ID3D11DeviceContext*,const ImDrawData*,unsigned width,unsigned height,
                MenuFeed&,uint64_t now) noexcept;
    void stop(MenuFeed&) noexcept;
    // Draws straight onto a picture and keeps what is there. No feed involved.
    void onto(ID3D11Device*,ID3D11DeviceContext*,ID3D11RenderTargetView*,const ImDrawData&,unsigned width,unsigned height) noexcept;
    unsigned updates() const noexcept {return updates_;}
#ifdef GW2VR_TEST_ADDON_WINDOWS
    AddonWindows windows;
    bool due(uint64_t now) const noexcept {return now>=next_;}
    uint64_t extraRevision() const noexcept {return hadWindows_ ? updates_ : 0;}
#endif
private:
    static constexpr uint64_t intervalMs=24; // at most about 40 images a second
    static constexpr uint64_t refreshMs=400; // a texture can animate in place
    bool initialize(ID3D11Device*);
    bool upload(ID3D11DeviceContext*,const ImDrawData&);
    void draw(ID3D11DeviceContext*,ID3D11RenderTargetView*,const ImDrawData&,unsigned w,unsigned h);
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertex_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixel_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> layout_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> params_,vertices_,indices_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blend_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth_;
    unsigned vertexRoom_{},indexRoom_{},updates_{};
    uint64_t next_{},refresh_{},hash_{};
    bool ready_{},shown_{};
#ifdef GW2VR_TEST_ADDON_WINDOWS
    bool hadWindows_{};
#endif
};
} // namespace vr
