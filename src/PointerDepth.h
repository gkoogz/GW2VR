#pragma once
#include "Bridge.h"
#include "PointerAim.h"
#include <algorithm>
#include <cmath>
namespace vr {
// A one-texel, asynchronous parallax hint for the mouse. Never wait or
// flush here. The final pass also samples the current depth to confirm
// contact. Each result belongs to a specific pick and camera, even if
// multiple reads happen within one coarse Windows clock tick.
class PointerDepth {
    struct Read {
        ComPtr<ID3D11Texture2D> stage;
        uint64_t when{},serial{};
        PointerSample pick;
        float farMetres{};
    } slots_[3];
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> ctx_;
    float inverse_{};
    uint64_t last_{};
public:
    uint64_t submitted{},received{};
    PointerSample sample;
    float measured() const noexcept {return inverse_;}
    void clear() noexcept {
        for(auto& r:slots_) r.when=0;
        last_=0;
        received=0;
        sample={};
    }
    float collect(uint64_t now,float u,float v) noexcept {
        ++submitted;
        if(!ctx_) return -1;
        for(auto& r:slots_) if(r.when) {
            D3D11_MAPPED_SUBRESOURCE map{};
            HRESULT hr=ctx_->Map(r.stage.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&map);
            if(hr==DXGI_ERROR_WAS_STILL_DRAWING) continue;
            if(SUCCEEDED(hr)) {
                const float f=*static_cast<const float*>(map.pData);
                ctx_->Unmap(r.stage.Get(),0);
                if(r.serial>received && f>=0 && f<=1.01f) {
                    received=r.serial;
                    sample=r.pick;
                    last_=r.when;
                    inverse_=f>0 && f<.998f && f*r.farMetres>.08f ? 1/(f*r.farMetres) : 0;
                }
            }
            r.when=0;
        }
        return last_ && now>=last_ && now-last_<=90 && std::abs(u-sample.u)<.12f &&
               std::abs(v-sample.v)<.14f ? inverse_:-1;
    }
    void submit(ID3D11Device* device,ID3D11Texture2D* buffer,uint64_t now,const PointerSample& pick,float farMetres) {
        const float u=pick.u,v=pick.v;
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
            r.serial=submitted;r.pick=pick;
            r.when=now;r.farMetres=farMetres;
            return;
        }
    }
};

// One implementation for actual picks and the simulator's imaginary
// cursors. Only the caller can publish a field to the window.
struct PointerPick {
    PointerAim aim;
    PointerDepth depth;
    float inverse{-1};
    PointerContact contact{};
    int px{},py{};
    void clear() noexcept {aim.reset();depth.clear();contact={};}
    PointerField update(ID3D11Device* device,const Bridge::PendingRay& world,uint64_t now,
                        const float* avatar,int x,int y,int width,int height,bool compensate,
                        const float* arm=nullptr) {
        const float u=(x+.5f)/width,v=(y+.5f)/height;
        const auto was=aim.field();
        inverse=depth.collect(now,PointerField::apply(u,was.x),PointerField::apply(v,was.y));
        const auto f=aim.update(now,world.camera,world.lens,avatar,u,v,inverse,compensate,&depth.sample,arm);
        px=PointerField::pixel(x,width,f.x);py=PointerField::pixel(y,height,f.y);
        contact=aim.contact().at(px,py,width,height) ? aim.contact():PointerContact{};
        const auto sample=PointerSample::capture(world.camera,world.lens,avatar,u,v,
                                                 (px+.5f)/width,(py+.5f)/height);
        depth.submit(device,world.depth,now,sample,world.farMetres);
        return f;
    }
};
} // namespace vr
