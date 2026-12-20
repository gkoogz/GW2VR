#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <cstring>

// Distinguish rewrites of the SAME shader resource. The game can refresh
// its copy of scene colour in the middle of a transparent pass, while the
// pointer, view, format and binding stay identical. Only the ordering is
// useful to stereo. No game colour goes into either eye via this path.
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
    UINT width_{},height_{},count_{};
    std::array<unsigned,capacity> version_{};
    bool failed_{};
    static bool valid(const D3D11_TEXTURE2D_DESC& d) noexcept {
        return d.Width && d.Width<=4096 && d.Height && d.Height<=4096 &&
               d.MipLevels==1 && d.ArraySize==1 && d.SampleDesc.Count==1 &&
               (d.Format==DXGI_FORMAT_B8G8R8A8_UNORM || d.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS ||
                d.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB);
    }
    void capture(ID3D11DeviceContext* ctx,ID3D11Texture2D* src) noexcept {
        for(UINT i=0;i<lines;++i) {
            const UINT y=(2*i+1)*height_/(2*lines);
            const D3D11_BOX box{0,y,0,width_,y+1,1};
            ctx->CopySubresourceRegion(rows_.Get(),0,0,count_*lines+i,0,src,0,&box);
        }
        ++count_;
    }
public:
    // A nonzero ticket is valid for this pass only. The first slot is
    // reserved for the current target immediately before the first reader.
    UINT sample(ID3D11DeviceContext* ctx,ID3D11Texture2D* src,
                const D3D11_TEXTURE2D_DESC& d) noexcept {
        if(!ctx || !src || failed_ || !valid(d)) return 0;
        if(!count_) {
            if(!rows_ || width_!=d.Width) {
                D3D11_TEXTURE2D_DESC target{};
                target.Width=d.Width;target.Height=lines*capacity;
                target.MipLevels=target.ArraySize=target.SampleDesc.Count=1;
                target.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
                target.Usage=D3D11_USAGE_STAGING;target.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                Ptr<ID3D11Device> device;ctx->GetDevice(&device);
                if(FAILED(device->CreateTexture2D(&target,nullptr,rows_.ReleaseAndGetAddressOf()))) {
                    failed_=true;return 0;
                }
                width_=d.Width;
            }
            height_=d.Height;
            Ptr<ID3D11RenderTargetView> rt;
            Ptr<ID3D11Resource> r;
            Ptr<ID3D11Texture2D> color;
            ctx->OMGetRenderTargets(1,&rt,nullptr);
            if(rt) rt->GetResource(&r);
            D3D11_TEXTURE2D_DESC t{};
            if(r && SUCCEEDED(r.As(&color))) color->GetDesc(&t);
            if(valid(t) && t.Width==width_ && t.Height==height_) capture(ctx,color.Get());
            else {failed_=true;return 0;}
        }
        if(d.Width!=width_ || d.Height!=height_) return 0;
        // If the probe budget is exhausted stay on the last verified
        // version. Reverting to the initial background would erase effects.
        if(count_<capacity) capture(ctx,src);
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
            // Only promote an initial copy when witnessed on the target.
            // Later changes identify a new snapshot, even across different
            // materials or draws which do not read scene colour themselves.
            version_[1]=equal(0,1)?1u:0u;
            UINT snapshots=1,last=0;
            for(UINT i=2;i<count_;++i) {
                version_[i]=version_[i-1];
                if(equal(i-1,i)) continue;
                last=i;
                if(++snapshots<maxSnapshots) version_[i]=i;
            }
            if(snapshots>=maxSnapshots)
                for(UINT i=last;i<count_;++i) version_[i]=last;
        }
        ctx->Unmap(rows_.Get(),0);
    }
    unsigned version(UINT ticket) const noexcept {return ticket<count_ ? version_[ticket]:0;}
    void reset() noexcept {count_=0;failed_=false;version_.fill(0);}
    void clear() noexcept {reset();rows_.Reset();width_=height_=0;}
};
}
