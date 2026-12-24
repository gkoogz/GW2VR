#pragma once
#include <d3d11.h>
#include "LiveSwitch.h"
#include <wrl/client.h>

namespace vr {
// The game's materials write display values as plain numbers, the headset
// picture is viewed as sRGB. A picture created without a fixed type (headset
// software hands out such pictures, and so does WorldSurface) can take the
// plain numbers through a second view of the same memory. Every other
// picture needs a scratch target and a copy of the whole eye per pass,
// 37 MB at 3036 px: one after the solid pass, two around water and two
// around the late effects. Empty when the picture has a fixed type.
inline Microsoft::WRL::ComPtr<ID3D11RenderTargetView> plainView(ID3D11Device* device,ID3D11Resource* picture,
                                                                DXGI_FORMAT plain) noexcept {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> out;
    if(!switches::plainView.on()) return {};
    if(!device || !picture || FAILED(picture->QueryInterface(IID_PPV_ARGS(&texture)))) return {};
    const auto family=plain==DXGI_FORMAT_R8G8B8A8_UNORM ? DXGI_FORMAT_R8G8B8A8_TYPELESS :
                      plain==DXGI_FORMAT_B8G8R8A8_UNORM ? DXGI_FORMAT_B8G8R8A8_TYPELESS : DXGI_FORMAT_UNKNOWN;
    D3D11_TEXTURE2D_DESC d{};
    texture->GetDesc(&d);
    // Ask only where the answer is yes. A refused view is an error
    // message in a checked build and nothing else.
    if(family==DXGI_FORMAT_UNKNOWN || d.Format!=family || d.SampleDesc.Count!=1 || d.ArraySize!=1 ||
       !(d.BindFlags&D3D11_BIND_RENDER_TARGET)) return {};
    D3D11_RENDER_TARGET_VIEW_DESC view{};
    view.Format=plain;
    view.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
    if(FAILED(device->CreateRenderTargetView(texture.Get(),&view,&out))) return {};
    return out;
}
// The fixed type's family, for a picture that both views can share.
constexpr DXGI_FORMAT withoutType(DXGI_FORMAT format) noexcept {
    return format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || format==DXGI_FORMAT_R8G8B8A8_UNORM ? DXGI_FORMAT_R8G8B8A8_TYPELESS :
           format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || format==DXGI_FORMAT_B8G8R8A8_UNORM ? DXGI_FORMAT_B8G8R8A8_TYPELESS :
           format;
}
} // namespace vr
