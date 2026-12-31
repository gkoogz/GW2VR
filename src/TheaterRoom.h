#pragma once
#include "Bridge.h"
#include "HudProjection.h"

namespace vr {
// Shared between the two eyes on the XR thread. No game texture is retained
// and no GPU result is mapped back to the CPU.
class TheaterRoom {
public:
    struct Probes {
        struct Site { float u{},v{},z{},slope{}; };
        Site sites[8]{};
        float farPlane{},feetHeight{},radius{},restartFrom=-1;
        static Probes place(const FrameInfo&) noexcept;
    };
    static_assert(sizeof(Probes)==9*16);

    // OpenXR predicted display times are in nanoseconds. The tick advances
    // once per submitted pair, independently of the two eye draws.
    static constexpr int64_t interval=200000000;
    bool prepare(ID3D11Device*,ID3D11DeviceContext*,const Sample&,int64_t when) noexcept;
    bool ready() const noexcept {return sampled_;}
    bool draw(ID3D11DeviceContext*,ID3D11RenderTargetView*,unsigned w,unsigned h,
              const Eye& physical,const HudPlacement&,ID3D11Buffer* placement=nullptr) const noexcept;
private:
    bool init(ID3D11Device*) noexcept;
    struct Swatches {
        ComPtr<ID3D11ShaderResourceView> view;
        ComPtr<ID3D11UnorderedAccessView> target;
    } colors_[2];
    ComPtr<ID3D11ComputeShader> sample_;
    ComPtr<ID3D11VertexShader> roomVs_,rimVs_;
    ComPtr<ID3D11PixelShader> roomPs_,rimPs_;
    ComPtr<ID3D11Buffer> probes_,view_,panel_;
    ComPtr<ID3D11SamplerState> linear_;
    ComPtr<ID3D11BlendState> shade_;
    bool attempted_{},available_{},sampled_{};
    unsigned current_{};
    uint64_t sequence_{},generation_{};
    int64_t tick_{};
    float fraction_{};
};
}
