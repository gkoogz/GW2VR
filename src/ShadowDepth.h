#pragma once
#include <d3d11_1.h>
#include <wrl/client.h>
#include "LightMemory.h"

namespace vr {
// Single producer. Freeze the first light-space depth image at its
// material draw. Only the completed world may dispatch the conversion.
class ShadowDepth {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11Texture2D> input_,output_;
    Ptr<ID3D11ShaderResourceView> samples_;
    Ptr<ID3D11UnorderedAccessView> write_;
    Ptr<ID3D11ComputeShader> shader_;
    UINT side_{};
    bool configure(ID3D11Device*,UINT) noexcept;
public:
    static bool supported(ID3D11Device*) noexcept;
    bool snapshot(ID3D11DeviceContext*,ID3D11Texture2D*) noexcept;
    ID3D11Texture2D* original() const noexcept {return input_.Get();}
    ID3D11Texture2D* convert(ID3D11DeviceContext*) const noexcept;
};
// The sun's shadow maps, side by side in one depth atlas. Read once after the
// completed world, from the game's own view, before the next frame redraws it.
class SunShadow {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11Texture2D> output_;
    Ptr<ID3D11UnorderedAccessView> write_;
    Ptr<ID3D11ComputeShader> shader_;
    UINT width_{},height_{},nearColumns_{};
    Ptr<ID3D11Buffer> transform_;
public:
    static constexpr UINT farSide=1024; // the rows added below the atlas
    // The world map can be the only shadow map. Its sampler is independent
    // of the comparison sampler for the close cascades. Shared with TrueLight.
    enum class Address : unsigned { Missing, LitOutside, Wrap, Clamp };
    static Address address(ID3D11SamplerState*) noexcept;
    UINT nearColumns() const noexcept {return nearColumns_;}
    // 2: kept at half its size (live switch half-shadow).
    static UINT part(UINT width) noexcept {return width>=4096 && switches::halfShadow.on()?2:1;}
    // The game's light buffer contains 56 float4 rows. Freeze it on the
    // GPU at the same time as the matching non-blocking CPU snapshot.
    static constexpr UINT projectorBytes=56*4*sizeof(float);
    bool snapshot(ID3D11DeviceContext*,ID3D11Buffer*) noexcept;
    // The reduced image represents one of four samples. Translate the
    // projection, in full-resolution texels, onto the one actually kept.
    static float projectedOffset(float translation,UINT dimension) noexcept;
    static bool usable(ID3D11ShaderResourceView*) noexcept;
    static bool usableFar(ID3D11ShaderResourceView*) noexcept;
    // Either view may be absent. Zero rows above the world map means no cascades.
    ID3D11Texture2D* convert(ID3D11DeviceContext*,ID3D11ShaderResourceView*,ID3D11ShaderResourceView*,
                              bool haveProjection=false,bool* aligned=nullptr) noexcept;
};
} // namespace vr
