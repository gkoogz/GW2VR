#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <cstring>
#ifdef GW2VR_FRAME_AUDIT
#include <cstdio>
#endif

// Distinguish rewrites of the SAME shader resource. The game can refresh
// its copy of scene colour in the middle of a transparent pass, while the
// pointer, view, format and binding stay identical. A blended material
// can also read the earlier light buffer through the same slot. Only
// the input role and ordering travel to stereo, never the sampled pixels.
namespace vr {
class SceneColorVersions {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    // At 2560 pixels a sample is 80 KiB. Bound the whole slab to 16 MiB
    // even at the maximum supported width. Never wait for the GPU.
    static constexpr UINT lines=8, capacity=128;
    // Repeated alternation between unrelated views must never turn into
    // hundreds of full-resolution eye copies. Keep the last transition
    // even on an unusually busy pass.
    static constexpr UINT maxSnapshots=4;
    Ptr<ID3D11Texture2D> rows_;
    Ptr<ID3D11Texture2D> lighting_;
    UINT width_{},height_{},count_{};
    std::array<unsigned,capacity> version_{};
    std::array<bool,capacity> sameResource_{},isLight_{};
    bool failed_{};
    static bool valid(const D3D11_TEXTURE2D_DESC& d) noexcept {
        return d.Width && d.Width<=4096 && d.Height && d.Height<=4096 &&
               d.MipLevels==1 && d.ArraySize==1 && d.SampleDesc.Count==1 &&
               (d.Format==DXGI_FORMAT_B8G8R8A8_UNORM || d.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS ||
                d.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB);
    }
    bool prepare(ID3D11DeviceContext* ctx,UINT width) noexcept {
        if(rows_ && width_==width) return true;
        D3D11_TEXTURE2D_DESC target{};
        target.Width=width;target.Height=lines*capacity;
        target.MipLevels=target.ArraySize=target.SampleDesc.Count=1;
        target.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        target.Usage=D3D11_USAGE_STAGING;target.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        Ptr<ID3D11Device> device;ctx->GetDevice(&device);
        if(FAILED(device->CreateTexture2D(&target,nullptr,rows_.ReleaseAndGetAddressOf()))) return false;
        width_=width;
        return true;
    }
    void capture(ID3D11DeviceContext* ctx,ID3D11Texture2D* src,UINT index) noexcept {
        for(UINT i=0;i<lines;++i) {
            const UINT y=(2*i+1)*height_/(2*lines);
            const D3D11_BOX box{0,y,0,width_,y+1,1};
            ctx->CopySubresourceRegion(rows_.Get(),0,0,index*lines+i,0,src,0,&box);
        }
    }
public:
    // Reserve the last row group for the light witnessed on an opaque
    // draw. A render target may be overwritten in place. The pointer on
    // its own cannot distinguish a lit decal from a background reader.
    void illumination(ID3D11DeviceContext* ctx,ID3D11Texture2D* src,
                      const D3D11_TEXTURE2D_DESC& d) noexcept {
        if(count_ || lighting_ || failed_ || !ctx || !src || !valid(d)) return;
        if(!prepare(ctx,d.Width)) return;
        lighting_=src;
        height_=d.Height;
        capture(ctx,src,capacity-1);
    }
    // A nonzero ticket is valid for this pass only. The first slot is
    // reserved for the current target immediately before the first reader.
    UINT sample(ID3D11DeviceContext* ctx,ID3D11Texture2D* src,
                const D3D11_TEXTURE2D_DESC& d) noexcept {
        if(!ctx || !src || failed_ || !valid(d)) return 0;
        if(!count_) {
            if(width_!=d.Width || height_!=d.Height) lighting_.Reset();
            if(!prepare(ctx,d.Width)) {failed_=true;return 0;}
            height_=d.Height;
            Ptr<ID3D11RenderTargetView> rt;
            Ptr<ID3D11Resource> r;
            Ptr<ID3D11Texture2D> color;
            ctx->OMGetRenderTargets(1,&rt,nullptr);
            if(rt) rt->GetResource(&r);
            D3D11_TEXTURE2D_DESC t{};
            if(r && SUCCEEDED(r.As(&color))) color->GetDesc(&t);
            if(valid(t) && t.Width==width_ && t.Height==height_) capture(ctx,color.Get(),count_++);
            else {failed_=true;return 0;}
        }
        if(d.Width!=width_ || d.Height!=height_) return 0;
        // If the probe budget is exhausted stay on the last verified
        // version. Reverting to the initial background would erase effects.
        if(count_<capacity-unsigned(bool(lighting_))) {
            sameResource_[count_]=src==lighting_.Get();
            capture(ctx,src,count_++);
        } else return capacity; // no proof for overflow, even after a light
        return count_-1;
    }
    void resolve(ID3D11DeviceContext* ctx) noexcept {
        if(count_<2 || !rows_) return;
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(ctx->Map(rows_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m))) return;
        if(m.pData && m.RowPitch>=width_*4) {
            auto equal=[&](UINT a,UINT b) {
                const auto* p=static_cast<const unsigned char*>(m.pData);
                for(UINT k=0;k<lines;++k)
                    if(std::memcmp(p+size_t(a*lines+k)*m.RowPitch,p+size_t(b*lines+k)*m.RowPitch,width_*4)) return false;
                return true;
            };
            // Require a byte match on all rows and a different colour
            // target. Light reads do not advance scene-colour ordering.
            const bool separate=lighting_ && !equal(0,capacity-1);
            UINT snapshots=0,last=0,previous=0;
            for(UINT i=1;i<count_;++i) {
                if(separate && sameResource_[i] && equal(i,capacity-1)) {
                    isLight_[i]=true;
                    version_[i]=version_[previous];
                    continue;
                }
                if(!previous) {
                    version_[i]=equal(0,i)?i:0u;
                    snapshots=1;
                } else {
                    version_[i]=version_[previous];
                    if(!equal(previous,i)) {
                        last=i;
                        if(++snapshots<maxSnapshots) version_[i]=i;
                    }
                }
                previous=i;
            }
            if(snapshots>=maxSnapshots)
                for(UINT i=last;i<count_;++i) version_[i]=last;
#ifdef GW2VR_FRAME_AUDIT
            static const bool inspect=GetFileAttributesA(GW2VR_AUDIT_DIR "light-roles")!=INVALID_FILE_ATTRIBUTES;
            if(inspect) {
                FILE* log=nullptr;
                if(!fopen_s(&log,GW2VR_AUDIT_DIR "light-roles.tsv","a") && log) {
                    const auto now=GetTickCount64();
                    auto report=[&](UINT i) {
                        unsigned values[4]{},count=0;
                        for(unsigned l=0;l<lines;++l) {
                            auto* row=static_cast<const unsigned char*>(m.pData)+size_t(i*lines+l)*m.RowPitch;
                            for(unsigned x=0;x<width_;x+=13) {
                                for(unsigned ch=0;ch<4;++ch) values[ch]+=row[4*x+ch];
                                ++count;
                            }
                        }
                        std::fprintf(log,"%llu %u %u %u %u %u %u %u %u %u\n",now,i,
                            unsigned(sameResource_[i]),unsigned(separate && equal(i,capacity-1)),
                            version_[i],unsigned(equal(i,0)),values[2]/count,values[1]/count,values[0]/count,values[3]/count);
                    };
                    if(lighting_) report(capacity-1);
                    for(UINT i=0;i<count_;++i) report(i);
                    std::fclose(log);
                }
            }
#endif
        }
        ctx->Unmap(rows_.Get(),0);
    }
    unsigned version(UINT ticket) const noexcept {
        if(ticket==capacity && count_) ticket=count_-1;
        return ticket<count_ ? version_[ticket]:0;
    }
    bool light(UINT ticket) const noexcept {return ticket<count_ && isLight_[ticket];}
    void reset() noexcept {
        count_=0;failed_=false;version_.fill(0);
        lighting_.Reset();sameResource_.fill(false);isLight_.fill(false);
    }
    void clear() noexcept {reset();rows_.Reset();width_=height_=0;}
};
}
