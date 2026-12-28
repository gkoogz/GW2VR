#pragma once
#include "CaptureStorage.h"
// Private-device motion comparisons, before the mouse and UI. One crop
// around the measured avatar per layer. Keep absolute pixel addresses so
// a motion test can separate camera motion from a moving layer.
#include "Observer.h"
#include "good_render.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace vr::audit {
class AvatarTrace {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
public:
    enum Stage:unsigned { Game, Opaque, Lit, Left, Right, BeforePose, BeforeLate, Direct, Count };
    static constexpr UINT w=432,h=480;
    static constexpr float pivot=1.45f;
    struct Center {float u{},v{},z{};};
    static bool center(const good_render::Camera& camera,const float* feet,const Eye* eye,
                       Lens lens,Center& c) noexcept {
        if(!feet) return false;
        auto torso=camera;
        std::copy_n(feet,3,torso.position);
        torso.position[1]+=pivot;
        CameraDelta delta;
        if(!relativeCamera(torso,camera,delta)) return false;
        if(eye) {
            float m[16]{};
            auto source=ClipSource::perspective({1,1},1,.08f,1000.f);
            if(!eyePointMatrix(source,*eye,m,&delta) || !(m[11]>.08f)) return false;
            c={.5f+.5f*m[8]/m[11],.5f-.5f*m[9]/m[11],m[11]};
        } else {
            const auto& p=delta.translation;
            if(!(p[2]>.08f) || !lens.valid()) return false;
            c={.5f+.5f*p[0]/(lens.tanX*p[2]),.5f-.5f*p[1]/(lens.tanY*p[2]),p[2]};
        }
        return c.u>=0 && c.u<1 && c.v>=0 && c.v<1;
    }
private:
    struct Row {
        Ptr<ID3D11Texture2D> copy;
        DXGI_FORMAT format{};
        uint32_t header[12]{};
    };
    static_assert(sizeof(float)==4);
    std::array<Row,4*Count> slots_;
    FILE* out_{};
    unsigned head_{},tail_{},skip_{};
    bool failed_{};
    std::vector<uint8_t> image_;
    bool open(const std::string& path) {
        image_.resize(size_t(4)*w*h);
        if(!vr::audit::storage::reserve(4096) || fopen_s(&out_,(path+"torso.bin").c_str(),"wb") || !out_) return false;
        const uint32_t header[]={0x31545647,w,h,0};
        return std::fwrite(header,sizeof(header),1,out_)==1;
    }
    bool drain(ID3D11DeviceContext* ctx,bool wait) noexcept {
        while(tail_<head_) {
            Row& slot=slots_[tail_%slots_.size()];
            D3D11_MAPPED_SUBRESOURCE m{};
            auto hr=ctx->Map(slot.copy.Get(),0,D3D11_MAP_READ,wait?0:D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
            if(!wait && hr==DXGI_ERROR_WAS_STILL_DRAWING) break;
            if(FAILED(hr)) return false;
            for(unsigned y=0;y<h;++y)
                std::memcpy(image_.data()+y*w*4,static_cast<const uint8_t*>(m.pData)+size_t(y)*m.RowPitch,w*4);
            ctx->Unmap(slot.copy.Get(),0);
            if(!vr::audit::storage::reserve(sizeof(slot.header)+image_.size()) ||
               std::fwrite(slot.header,sizeof(slot.header),1,out_)!=1 ||
               std::fwrite(image_.data(),image_.size(),1,out_)!=1) return false;
            ++tail_;
        }
        return true;
    }
public:
    AvatarTrace()=default;
    AvatarTrace(const AvatarTrace&)=delete;
    AvatarTrace& operator=(const AvatarTrace&)=delete;
    ~AvatarTrace(){if(out_) std::fclose(out_);}
    void sample(ID3D11DeviceContext* ctx,ID3D11View* view,const good_render::Camera& camera,
                const float* feet,const Eye* eye,Lens lens,Stage stage,unsigned pair,unsigned seq,
                const std::string& path) noexcept {
        if(failed_) return;
        Center c;
        if(!view || head_>=1200*Count || !center(camera,feet,eye,lens,c)) {++skip_;return;}
        try {
            Ptr<ID3D11Resource> res;
            Ptr<ID3D11Texture2D> src;
            view->GetResource(&res);
            if(!res || FAILED(res.As(&src))) {failed_=true;return;}
            D3D11_TEXTURE2D_DESC d{};src->GetDesc(&d);
            const bool bgra=d.Format==DXGI_FORMAT_B8G8R8A8_UNORM || d.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
                            d.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS;
            const bool rgba=d.Format==DXGI_FORMAT_R8G8B8A8_UNORM || d.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
                            d.Format==DXGI_FORMAT_R8G8B8A8_TYPELESS;
            if(d.Width<w || d.Height<h || d.ArraySize!=1 || d.SampleDesc.Count!=1 ||
               (!rgba && !bgra)) {++skip_;return;}
            if((!out_ && !open(path)) || !drain(ctx,false)) {failed_=true;return;}
            if(head_-tail_==slots_.size()) {++skip_;return;}
            auto& slot=slots_[head_%slots_.size()];
            const auto format=bgra?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
            if(!slot.copy || slot.format!=format) {
                Ptr<ID3D11Device> dev;ctx->GetDevice(&dev);
                D3D11_TEXTURE2D_DESC dst{};
                dst.Width=w;dst.Height=h;dst.Format=format;
                dst.ArraySize=dst.MipLevels=dst.SampleDesc.Count=1;
                dst.Usage=D3D11_USAGE_STAGING;
                dst.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                slot.copy.Reset();
                if(FAILED(dev->CreateTexture2D(&dst,nullptr,&slot.copy))) {failed_=true;return;}
                slot.format=format;
            }
            auto x=UINT(std::clamp(int(c.u*d.Width)-int(w/2),0,int(d.Width-w)));
            auto y=UINT(std::clamp(int(c.v*d.Height)-int(h/2),0,int(d.Height-h)));
            const D3D11_BOX box{x,y,0,x+w,y+h,1};
            const uint32_t values[]={pair,stage,seq,d.Width,d.Height,x,y,uint32_t(bgra),GetTickCount()};
            std::memcpy(slot.header,values,sizeof(values));
            const float pos[]={c.u*d.Width,c.v*d.Height,c.z};
            std::memcpy(slot.header+9,pos,sizeof(pos));
            ctx->CopySubresourceRegion(slot.copy.Get(),0,0,0,0,src.Get(),0,&box);
            ++head_;
        } catch(...) {failed_=true;}
    }
    bool finish(ID3D11DeviceContext* ctx) noexcept {
        bool ok=out_ && !failed_ && drain(ctx,true) && std::fseek(out_,12,SEEK_SET)==0 &&
                std::fwrite(&skip_,4,1,out_)==1 && head_==tail_ && head_>0;
        if(out_ && std::fclose(out_)) ok=false;
        out_=nullptr;
        slots_={};head_=tail_=skip_=0;failed_=false;
        return ok;
    }
};
} // namespace vr::audit
