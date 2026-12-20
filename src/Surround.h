#pragma once
#include "Bridge.h"
#include <vector>

namespace vr {
// World-space history confined to the private XR device. Never emit a prior HUD.
class Surround {
    struct View {
        FrameInfo frame{};
        ComPtr<ID3D11ShaderResourceView> world,depth;
        uint64_t time{};
        uint64_t pixels{};
    };
    std::vector<View> history_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11GeometryShader> gs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11VertexShader> rayVS_;
    ComPtr<ID3D11PixelShader> rayPS_;
    ComPtr<ID3D11Buffer> constants_, indices_;
    struct DepthTarget {
        ComPtr<ID3D11DepthStencilView> view;
        UINT width{},height{};
    };
    DepthTarget depths_[2]; // Equal-sized eyes share one. Different sizes can alternate.
    unsigned nextDepth_{};
    ComPtr<ID3D11DepthStencilState> depthState_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11SamplerState> sampler_;
    uint64_t lastSequence_{};
public:
    void init(ID3D11Device*);
    void remember(ID3D11DeviceContext*,const Sample&,uint64_t nowMs);
    void reset() {
        history_.clear();
        lastSequence_=0;
        for(auto& d:depths_) d={};
        nextDepth_=0;
    }
    unsigned count() const { return static_cast<unsigned>(history_.size()); }
    bool draw(ID3D11DeviceContext*,ID3D11RenderTargetView*,unsigned width,unsigned height,
              const Eye&,const Sample&,uint64_t nowMs);
};
} // namespace vr
