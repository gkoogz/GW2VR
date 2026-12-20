#pragma once

#include <d3d11.h>
#include <wrl/client.h>

namespace vr {

struct BlitParams {
    float eye = 0;           // -1 left, +1 right, 0 mono
    float strength = 0;      // 0..1
    float focus = 5;         // convergence distance in meters
    float zFar = 0;          // meters at a depth sample of 1
    float cursorX = -1;      // normalized client position, negative hides marker
    float cursorY = -1;
    bool outputSrgb = false; // true for an _SRGB render target view
};

// Owns the pipeline on the XR device. Never call draw on GW2's immediate context.
// Both color inputs are SDR display values sampled through non-sRGB views.
class Blit {
public:
    void init(ID3D11Device* device);
    void draw(ID3D11DeviceContext* context, ID3D11RenderTargetView* target,
              unsigned width, unsigned height, ID3D11ShaderResourceView* color,
              ID3D11ShaderResourceView* depth, ID3D11ShaderResourceView* world,
              const BlitParams& p);

private:
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertex_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixel_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> linear_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> point_;
};

} // namespace vr
