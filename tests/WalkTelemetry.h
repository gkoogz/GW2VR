#pragma once
// GW2VRSim WALK + EYE_PAIRS only. Queues a matched stereo sample at
// successive 30-degree crossings. Both depth planes belong to the same
// rendered eye. No waits on the GPU, and never map on the game's device.
#include "FakeXR.h"
#include "CaptureStorage.h"
#include "CapturedBatch.h"
#include "NativeStereo.h"
#include "WalkAnchor.h"
#include <array>
#include <bitset>
#include <cstring>
#include <fstream>
#include <future>
#include <iomanip>
#include <sstream>
#include <vector>

namespace vr {
class WalkTelemetry {
    using Tex=Microsoft::WRL::ComPtr<ID3D11Texture2D>;
    using Plane=std::vector<uint32_t>;
#ifdef GW2VR_SIM_FASTWALK
    static constexpr unsigned planes=8;
#else
    static constexpr unsigned planes=6;
#endif
    using Readings=std::array<Plane,planes>;
    struct Slot {
        std::array<Tex,planes> stage{};
        UINT width{},height{};
        DXGI_FORMAT color{};
        int id{-1};
        unsigned next{};
        Readings data;
        std::future<bool> writer;
        bool allocate(ID3D11DeviceContext* ctx,UINT w,UINT h,DXGI_FORMAT fmt) {
            if(width==w && height==h && color==fmt && stage.back()) return true;
            stage={};
            if(!w || !h || w>2048 || h>2048 ||
               (fmt!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB && fmt!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)) return false;
            Microsoft::WRL::ComPtr<ID3D11Device> dev;
            ctx->GetDevice(&dev);
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            for(size_t i=0;i<stage.size();++i) {
                d.Format=(i==2 || i==5) ? fmt : DXGI_FORMAT_R32_TYPELESS;
                if(FAILED(dev->CreateTexture2D(&d,nullptr,&stage[i]))) return false;
            }
            width=w;height=h;color=fmt;
            return true;
        }
        static bool output(Readings pixels,UINT w,UINT h,DXGI_FORMAT fmt,int key) {
            if(!audit::storage::reserve(32768+32ULL*w*h)) return false;
            const bool bgra=fmt==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
            std::vector<uint8_t> rgb(size_t(w)*h*3);
            for(unsigned eye=0;eye<2;++eye) {
                const auto suffix=std::to_string(key)+(eye?"-R":"-L");
                std::ofstream ppm(std::string(GW2VR_SIM_EYE_PAIRS)+"pose"+suffix+".ppm",std::ios::binary);
                std::ofstream depth(std::string(GW2VR_SIM_EYE_PAIRS)+"depth"+suffix+".bin",std::ios::binary);
                for(unsigned j=0;j<2;++j) {
                    const auto& a=pixels[3*eye+j];
                    depth.write(reinterpret_cast<const char*>(a.data()),std::streamsize(a.size()*4));
                }
                const auto& plane=pixels[3*eye+2];
                for(size_t i=0;i<plane.size();++i) {
                    const auto p=plane[i];
                    rgb[3*i]=uint8_t(p>>(bgra?16:0));
                    rgb[3*i+1]=uint8_t(p>>8);
                    rgb[3*i+2]=uint8_t(p>>(bgra?0:16));
                }
                ppm<<"P6\n"<<w<<" "<<h<<"\n255\n";
                ppm.write(reinterpret_cast<const char*>(rgb.data()),std::streamsize(rgb.size()));
                ppm.close();depth.close();
                if(!ppm || !depth) return false;
#ifdef GW2VR_SIM_FASTWALK
                std::ofstream tier(std::string(GW2VR_SIM_EYE_PAIRS)+"tier"+suffix+".bin",std::ios::binary);
                const auto& a=pixels[6+eye];
                tier.write(reinterpret_cast<const char*>(a.data()),std::streamsize(a.size()*4));
                tier.close();
                if(!tier) return false;
#endif
            }
            return true;
        }
        void poll(ID3D11DeviceContext* ctx,std::string& log) {
            if(id<0) return;
            if(writer.valid()) {
                if(writer.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
                    bool ok=false;
                    try {ok=writer.get();} catch(...) {}
                    log+="\nWalk files "+std::to_string(id)+(ok?" | complete":" | failed");
                    id=-1;
                }
                return;
            }
            // Copy one packed plane per stereo frame. Limit both memory
            // churn and command delays even if the disk falls behind.
            auto& bytes=data[next];
            bytes.resize(size_t(width)*height);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            const HRESULT hr=ctx->Map(stage[next].Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
            if(hr==DXGI_ERROR_WAS_STILL_DRAWING) return;
            const bool ok=SUCCEEDED(hr) && mapped.RowPitch>=4*width;
            if(ok) for(UINT y=0;y<height;++y)
                std::memcpy(bytes.data()+size_t(y)*width,
                    static_cast<const uint8_t*>(mapped.pData)+size_t(y)*mapped.RowPitch,4*width);
            if(SUCCEEDED(hr)) ctx->Unmap(stage[next].Get(),0);
            if(!ok) {
                log+="\nWalk readback failed "+std::to_string(id);id=-1;return;
            }
            if(++next==stage.size()) {
                try {writer=std::async(std::launch::async,output,std::move(data),width,height,color,id);}
                catch(...) {log+="\nWalk writer failed "+std::to_string(id);id=-1;}
            }
        }
    };
    std::array<Slot,2> slots_;
    Slot* active_{};
    std::bitset<140> queued_;
    WalkObserver origin_{};
    double began_{};
public:
    static int number(int pose,float degrees) {
        if((pose>=26 && pose<=30) || (pose>=42 && pose<=66)) return pose;
        if(pose<31 || pose>40 || !(degrees>=0 && degrees<361)) return -1;
        const int sector=std::min(12,int((degrees+.001f)/30.f));
        if(degrees>30.f*sector+7.5f) return -1;
        return (pose<36?100:120)+sector;
    }
    void start(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT w,UINT h,
               NativeStereo& scene,int pose,unsigned eye,std::string& log) {
        scene.diagnosticPrimaryDepth=nullptr;
        if(!eye) {
            active_=nullptr;
            for(auto& slot:slots_) slot.poll(ctx,log);
            const double now=monotonicMs();
            if(!began_ && pose>=31 && pose<=40) began_=now;
            const int key=number(pose,fake::currentYaw()*57.2957795f);
            if(key<0 || queued_[key]) return;
            D3D11_RENDER_TARGET_VIEW_DESC view{};rt->GetDesc(&view);
            if(view.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D || view.Texture2D.MipSlice) return;
            for(auto& slot:slots_) if(slot.id<0 && slot.allocate(ctx,w,h,view.Format)) {
                active_=&slot;slot.id=key;slot.next=0;break;
            }
        }
        if(active_) scene.diagnosticPrimaryDepth=active_->stage[3*eye].Get();
    }
#ifdef GW2VR_SIM_FASTWALK
    bool comparing() const noexcept { return active_!=nullptr; }
    void afterFirstTier(ID3D11DeviceContext* ctx,NativeStereo& scene,unsigned eye) {
        if(!active_) return;
        Microsoft::WRL::ComPtr<ID3D11Resource> depth;
        scene.depthView()->GetResource(&depth);
        ctx->CopyResource(active_->stage[6+eye].Get(),depth.Get());
    }
    // Fast caster trial compares the normal replay (including rolling
    // geometry) to the same scene plus the separately calibrated layer.
    void beforeCasters(ID3D11DeviceContext* ctx,NativeStereo& scene,unsigned eye) {
        if(!active_) return;
        Microsoft::WRL::ComPtr<ID3D11Resource> depth;
        scene.depthView()->GetResource(&depth);
        ctx->CopyResource(active_->stage[3*eye].Get(),depth.Get());
    }
#endif
    void finish(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,NativeStereo& scene,
                unsigned eye,unsigned sequence,bool lit,const WalkObserver& observer,
                double start,uint64_t capture,int pose,std::string& log) {
        scene.diagnosticPrimaryDepth=nullptr;
        if(!active_) return;
        Microsoft::WRL::ComPtr<ID3D11Resource> depth,color;
        scene.depthView()->GetResource(&depth);rt->GetResource(&color);
        ctx->CopyResource(active_->stage[3*eye+1].Get(),depth.Get());
        ctx->CopySubresourceRegion(active_->stage[3*eye+2].Get(),0,0,0,0,color.Get(),0,nullptr);
        if(!eye) return;
        const double now=monotonicMs();
        if(observer.valid && !origin_.valid) origin_=observer;
        const auto& p=observer.avatar;
        const auto& q=origin_.avatar;
        const auto& submitted=scene.submission();
        const auto tick=GetTickCount64();
        const auto oldest=submitted.merged?scene.oldestVisibleTime(capture):capture;
        std::ostringstream line;
        line<<std::fixed<<std::setprecision(3)<<"\nWalk sample "<<active_->id
            <<" | pose "<<pose<<" | yaw "<<fake::currentYaw()*57.2957795f
            <<" | elapsed ms "<<(began_?now-began_:-1.)<<" | sequence "<<sequence
            <<" | primary age ms "<<now-start<<" | oldest geometry ms "<<(tick>=oldest?tick-oldest:0)
            <<" | anchored "<<observer.valid
            <<" | travel m "<<(observer.valid?std::hypot(p[0]-q[0],p[1]-q[1],p[2]-q[2]):-1.f)
            <<" | advance m "<<observer.advance<<" | margin m "<<observer.margin
            <<" | composite "<<lit<<" | draws "<<submitted.draws<<" | retained draws "<<submitted.merged;
        log+=line.str();
        queued_.set(active_->id);active_=nullptr;
    }
};
}

