#pragma once
#include "Bridge.h"
#include "SurfaceMesh.h"

namespace vr {

// Dedicated D3D11 device only. The caller supplies one sample and a mesh
// from the same instant in left-handed camera space, +Z forward in metres.
// Sample::world is pre-HUD SDR through a non-sRGB view. Sample::depth is
// linear R32_FLOAT axial depth divided by info.zFar (metres), 1 = sky.
// The textures share a normalized viewport. The output RTV is sRGB.
class SurfaceStereo {
public:
    void init(ID3D11Device* device);
    void upload(ID3D11DeviceContext* ctx, const SurfaceMesh& mesh);

    // Clear to black, optionally mark exposed samples magenta. In overlay
    // mode keep the existing image anywhere a surface cannot be validated.
    void draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target,
              unsigned width, unsigned height, const Eye& eye, const Sample& src,
              bool markExposed = false, bool overlay = false);

private:
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11InputLayout> layout_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11Buffer> vertices_, params_;
    ComPtr<ID3D11DepthStencilView> depth_;
    ComPtr<ID3D11DepthStencilState> writeDepth_, testDepth_;
    ComPtr<ID3D11RasterizerState> raster_;
    unsigned count_{}, capacity_{}, width_{}, height_{};
};
} // namespace vr

