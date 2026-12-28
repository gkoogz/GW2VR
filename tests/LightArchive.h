#pragma once
#include "LightingHistory.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace vr {
// Small GPU-only observations of the ratio between pre-HUD shaded colour
// and the matching native material. Nothing here stores the final pixels
// of a source frame, an effect or an eye. Indexing is by capture, never
// by headset refresh or by eye. Each plane is one texel per 8 by 8 tile.
class LightArchive {
    static constexpr unsigned slots=4;
    struct Layer {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> view;
        bool create(ID3D11Device* dev,UINT w,UINT h) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w; d.Height=h; d.ArraySize=slots;
            d.MipLevels=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            return SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&texture)) &&
                   SUCCEEDED(dev->CreateShaderResourceView(texture.Get(),nullptr,&view));
        }
        void copy(ID3D11DeviceContext* ctx,unsigned slot,ID3D11ShaderResourceView* from) const {
            ComPtr<ID3D11Resource> src;
            from->GetResource(&src);
            ctx->CopySubresourceRegion(texture.Get(),slot,0,0,0,src.Get(),0,nullptr);
        }
    } gain_,surface_;
    UINT width_{},height_{};
    std::array<FrameInfo,slots> frames_{};
    unsigned next_{};
    static float distance(const FrameInfo& a,const FrameInfo& b) {
        const auto& p=a.camera.position;
        const auto& q=b.camera.position;
        return std::hypot(p[0]-q[0],p[1]-q[1],p[2]-q[2]);
    }
    static bool compatible(const FrameInfo& f,const FrameInfo& old) {
        return old.sequence && f.sequence>old.sequence && f.generation==old.generation && f.map==old.map &&
            old.capturedMs && f.capturedMs>=old.capturedMs && f.capturedMs-old.capturedMs<3200 &&
            old.width==f.width && old.height==f.height && distance(f,old)<32.f;
    }
public:
    using Transform=LightingHistory::Transform;
    void invalidate() {frames_={};next_=0;}
    void record(ID3D11Device* device,ID3D11DeviceContext* ctx,const FrameInfo& f,UINT w,UINT h,
                ID3D11ShaderResourceView* gain,ID3D11ShaderResourceView* surface) {
        if(width_!=w || height_!=h) {
            *this=LightArchive{};
            width_=w; height_=h;
            if(!gain_.create(device,w,h) || !surface_.create(device,w,h)) {
                gain_={};surface_={};return;
            }
        }
        if(!surface_.view) return;
        auto& latest=frames_[(next_+slots-1)%slots];
        if(!compatible(f,latest)) invalidate();
        else {
            // Spacing is a function of the camera path. Keep independent
            // angles through a pan and avoid churning during a long stand.
            const auto dt=f.capturedMs-latest.capturedMs;
            const auto& a=f.camera.front;
            const auto& b=latest.camera.front;
            const auto dot=a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
            if(dt<100 || (dt<650 && dot>.966f && distance(f,latest)<2.f)) return;
        }
        gain_.copy(ctx,next_,gain);
        surface_.copy(ctx,next_,surface);
        frames_[next_]=f;
        next_=(next_+1)%slots;
    }
    unsigned views(const FrameInfo& f,Transform (&out)[slots],ID3D11ShaderResourceView* (&srv)[2]) const {
        unsigned n=0;
        for(unsigned step=0;step<slots;++step) {
            unsigned slot=(next_+slots-1-step)%slots;
            const auto& old=frames_[slot];
            CameraDelta toOld;
            if(!compatible(f,old) || !relativeCamera(f.camera,old.camera,toOld)) continue;
            auto& t=out[n++];
            for(unsigned j=0;j<3;++j) {
                for(unsigned k=0;k<3;++k) t.columns[j][k]=toOld.rotation[3*k+j];
                t.columns[j][3]=toOld.translation[j];
            }
            t.projection[0]=.5f/old.lens.tanX;
            t.projection[1]=-.5f/old.lens.tanY;
            t.projection[2]=float(slot);
            t.projection[3]=float(f.capturedMs-old.capturedMs);
        }
        if(n) {srv[0]=gain_.view.Get();srv[1]=surface_.view.Get();}
        return n;
    }
};
}
