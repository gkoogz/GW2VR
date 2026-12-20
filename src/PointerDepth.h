#pragma once
#include "Bridge.h"
#include <algorithm>
#include <cmath>
namespace vr {
// A one-texel, asynchronous parallax hint for the mouse. Never wait or
// flush here. The GPU still samples the definitive depth in the final
// pointer pass, even if all three hints are busy or rejected.
class PointerDepth {
    struct Read {
        ComPtr<ID3D11Texture2D> stage;
        uint64_t when{};
        float u{},v{},farMetres{};
    } slots_[3];
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> ctx_;
    float inverse_{},u_{},v_{};
    uint64_t last_{};
public:
    void clear() noexcept {
        for(auto& r:slots_) r.when=0;
        last_=0;
    }
    float collect(uint64_t now,float u,float v) noexcept {
        if(!ctx_) return -1;
        for(auto& r:slots_) if(r.when) {
            D3D11_MAPPED_SUBRESOURCE map{};
            HRESULT hr=ctx_->Map(r.stage.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&map);
            if(hr==DXGI_ERROR_WAS_STILL_DRAWING) continue;
            if(SUCCEEDED(hr)) {
                const float f=*static_cast<const float*>(map.pData);
                ctx_->Unmap(r.stage.Get(),0);
                if(r.when>last_) {
                    last_=r.when;u_=r.u;v_=r.v;
                    inverse_=f>.0f && f<.998f && f*r.farMetres>.5f ? 1/(f*r.farMetres) : 0;
                }
            }
            r.when=0;
        }
        return last_ && now>=last_ && now-last_<=90 && std::abs(u-u_)<.12f &&
               std::abs(v-v_)<.14f ? inverse_:-1;
    }
    void submit(ID3D11Device* device,ID3D11Texture2D* buffer,uint64_t now,float u,float v,float farMetres) {
        if(!buffer || !device || !(u>=0 && u<1 && v>=0 && v<1 && farMetres>.08f)) return;
        if(device!=device_.Get()) {
            clear();
            for(auto& r:slots_) r.stage.Reset();
            device_=device;
            device->GetImmediateContext(ctx_.ReleaseAndGetAddressOf());
        }
        D3D11_TEXTURE2D_DESC d{};
        buffer->GetDesc(&d);
        if(d.Format!=DXGI_FORMAT_R32_FLOAT || d.SampleDesc.Count!=1 || !d.Width || !d.Height) return;
        for(auto& r:slots_) if(!r.when) {
            if(!r.stage) {
                D3D11_TEXTURE2D_DESC desc{};
                desc.Width=desc.Height=desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
                desc.Format=DXGI_FORMAT_R32_FLOAT;
                desc.Usage=D3D11_USAGE_STAGING;
                desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                if(FAILED(device->CreateTexture2D(&desc,nullptr,&r.stage))) return;
            }
            UINT x=std::min(d.Width-1,UINT(u*d.Width)),y=std::min(d.Height-1,UINT(v*d.Height));
            const D3D11_BOX box{x,y,0,x+1,y+1,1};
            ctx_->CopySubresourceRegion(r.stage.Get(),0,0,0,0,buffer,0,&box);
            r.when=now;r.u=u;r.v=v;r.farMetres=farMetres;
            return;
        }
    }
};
} // namespace vr
