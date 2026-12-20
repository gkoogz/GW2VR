#pragma once

#include "View.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <vector>

namespace vr {

// A self-contained calibration world on the private OpenXR graphics device.
class Scene {
public:
    struct CalibrationVertex { float xyz[3],normal[3],tint[3]; };
    static std::vector<CalibrationVertex> calibrationMesh();
    void init(ID3D11Device* device);
    void draw(ID3D11DeviceContext* context, ID3D11RenderTargetView* target,
              unsigned width, unsigned height, const Eye& eye,
              ID3D11RenderTargetView* axial = nullptr);

private:
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11Buffer> mesh_, params_;
    Ptr<ID3D11VertexShader> camera_, sun_, sky_;
    Ptr<ID3D11PixelShader> surface_, atmosphere_;
    Ptr<ID3D11InputLayout> layout_;
    Ptr<ID3D11RasterizerState> raster_;
    Ptr<ID3D11DepthStencilView> shadow_;
    Ptr<ID3D11ShaderResourceView> shade_;
    Ptr<ID3D11SamplerState> sampler_;
    struct Buffer {
        unsigned width = 0, height = 0;
        Ptr<ID3D11DepthStencilView> depth;
    } buffers_[2];
    unsigned count_ = 0;
    bool baked_ = false;
};

} // namespace vr
