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
    UINT width_{},height_{};
public:
    static constexpr UINT farSide=1024; // the rows added below the atlas
    // 2: kept at half its size (live switch half-shadow).
    static UINT part(UINT width) noexcept {return width>=4096 && switches::halfShadow.on()?2:1;}
    static bool usable(ID3D11ShaderResourceView*) noexcept;
    static bool usableFar(ID3D11ShaderResourceView*) noexcept;
    // The second one may be missing.
    ID3D11Texture2D* convert(ID3D11DeviceContext*,ID3D11ShaderResourceView*,ID3D11ShaderResourceView*) noexcept;
};
} // namespace vr
