#pragma once
#include "../PoseStreams.h"
#include <cmath>
#include <cstring>

// Exact takes only. Follow the same two patches inside each body draw
// submitted to the left eye, including when something hides part of it.
// Record a centre for each patch. No textures, vertices, keys or object
// addresses leave the renderer. A tag is comparable only inside one scene.
namespace rig {
struct BodySample {
    static constexpr unsigned parts=16, patches=2, points=96;
    struct Centre {float x{},y{},z{};}; // metres, eye right, up, forward
    struct Entry {
        unsigned tag{},size{};
        Centre patch[patches];
    };
    Entry part[parts]{};
    unsigned count{};
};
class BodyRead {
    static constexpr UINT width=BodySample::points*16;
    static constexpr UINT budget=BodySample::parts*BodySample::patches*width;
    Microsoft::WRL::ComPtr<ID3D11Buffer> staging_;
    struct Range {unsigned tag{},size{},n{};};
    Range ranges_[BodySample::parts]{};
    unsigned count_{};
public:
    // Clip X and Y have not undergone a perspective divide. Recover
    // metres first, then average. Keep both asymmetric eye tangents.
    static bool centre(const void* data,unsigned n,const float* lens,BodySample::Centre& result) noexcept {
        if(!n || !(lens[0]<lens[1] && lens[2]<lens[3])) return false;
        double sum[3]{};
        for(unsigned i=0;i<n;++i) {
            float p[4];
            std::memcpy(p,static_cast<const unsigned char*>(data)+i*16,sizeof p);
            if(!(p[2]>0 && p[3]>0)) return false;
            const double scale=.08/p[2];
            const double z=p[3]*scale;
            if(!(z>.08 && z<128)) return false;
            sum[0]+=.5*((lens[1]-lens[0])*p[0]*scale+(lens[0]+lens[1])*z);
            sum[1]+=.5*((lens[3]-lens[2])*p[1]*scale+(lens[2]+lens[3])*z);
            sum[2]+=z;
        }
        if(!(std::abs(sum[0])<128.*n && std::abs(sum[1])<128.*n)) return false;
        result={float(sum[0]/n),float(sum[1]/n),float(sum[2]/n)};
        return true;
    }
    void begin() noexcept {count_=0;}
    void issue(ID3D11DeviceContext* ctx,ID3D11Buffer* stream,unsigned tag,unsigned first,unsigned size) noexcept {
        if(!stream || count_>=BodySample::parts || !tag || tag>255 || size<24 || size%3) return;
        D3D11_BUFFER_DESC desc{};
        stream->GetDesc(&desc);
        const UINT limit=desc.ByteWidth/16;
        if(first>limit || size>limit-first) return;
        if(!staging_) {
            Microsoft::WRL::ComPtr<ID3D11Device> device;
            ctx->GetDevice(&device);
            D3D11_BUFFER_DESC copy{};
            copy.ByteWidth=budget;
            copy.Usage=D3D11_USAGE_STAGING;copy.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(FAILED(device->CreateBuffer(&copy,nullptr,&staging_))) return;
        }
        const auto n=std::min(BodySample::points,3*(size/6));
        // One central run of whole triangles in each half. At most 48 KiB
        // per pair even on a mount or in an especially complex outfit.
        for(unsigned k=0;k<BodySample::patches;++k) {
            const auto start=first+3*((size/6-n/3)/2+k*(size/6));
            const D3D11_BOX box{start*16,0,0,(start+n)*16,1,1};
            ctx->CopySubresourceRegion(staging_.Get(),0,(count_*2+k)*width,0,0,stream,0,&box);
        }
        ranges_[count_++]={tag,size,n};
    }
    void record(ID3D11DeviceContext* ctx,const vr::PoseStreams* stream) noexcept {
        begin();
        if(stream) stream->playerRanges([&](ID3D11Buffer* data,unsigned tag,unsigned first,unsigned size){
            issue(ctx,data,tag,first,size);
        });
    }
    // Called after the normal picture event. A delayed staging buffer
    // loses the measurement only. It must never delay or drop a picture.
    void finish(ID3D11DeviceContext* ctx,const float* lens,BodySample& out) noexcept {
        out={};
        if(!count_ || !staging_) return;
        D3D11_MAPPED_SUBRESOURCE map{};
        if(FAILED(ctx->Map(staging_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&map))) return;
        for(unsigned i=0;i<count_;++i) {
            const auto& r=ranges_[i];
            BodySample::Entry entry{r.tag,r.size};
            bool ok=true;
            for(unsigned k=0;k<BodySample::patches;++k)
                ok&=centre(static_cast<const unsigned char*>(map.pData)+(2*i+k)*width,r.n,lens,entry.patch[k]);
            if(ok) out.part[out.count++]=entry;
        }
        ctx->Unmap(staging_.Get(),0);
    }
};
}
