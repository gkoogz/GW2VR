#pragma once
#include <d3d11_1.h>
#include <wrl/client.h>
#include <array>

namespace vr {
// A light projection belongs to one lamp in one scene. All three rows and
// the image must travel together. A zero tile width is an ordinary lamp.
struct LampPattern {
    float tile[4]{};
    float rows[3][4]{};
};
static_assert(sizeof(LampPattern)==64);

// Collect the authored masks of projectors during the light pass, then
// pack just the distinct images once, at world completion. Never retain a
// game view past the scene or read it back through the CPU.
class LightPatterns {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
public:
    static constexpr UINT side=256,columns=4,capacity=32;
    static constexpr UINT width=columns*side;
    static constexpr UINT invalid=capacity;
    static bool dimensions(UINT w,UINT h) noexcept {
        return w==width && h && h%side==0 && h<=side*(capacity/columns);
    }
    static bool supported(const D3D11_SHADER_RESOURCE_VIEW_DESC&,const D3D11_TEXTURE2D_DESC&,
                          const D3D11_SAMPLER_DESC&) noexcept;
    static bool describe(LampPattern& out,UINT index,UINT height,const float* rows) noexcept;
    void reset() noexcept;
    UINT add(ID3D11ShaderResourceView* image,ID3D11SamplerState* sampler) noexcept;
    ID3D11Texture2D* pack(ID3D11DeviceContext*) noexcept;
private:
    std::array<Ptr<ID3D11ShaderResourceView>,capacity> masks_;
    UINT count_{},height_{};
    Ptr<ID3D11Texture2D> texture_;
    Ptr<ID3D11UnorderedAccessView> write_;
    Ptr<ID3D11ComputeShader> shader_;
    Ptr<ID3D11SamplerState> linear_;
    std::array<Ptr<ID3D11Buffer>,capacity> origins_;
    bool prepare(ID3D11Device*) noexcept;
};
} // namespace vr
