#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <d3d11.h>
#include <wrl/client.h>

namespace vr::audit {
// Sampled equivalence check, only in the diagnostic target. No recorded
// pictures, GPU waits, file handles or changes to game resources. Read full
// rows so the neutral colour comparison works even on sRGB views. Disregard
// only the X24 padding of a tagged D32 + S8 depth pixel.
class SourceComparison {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Plane {
        Ptr<ID3D11Texture2D> image;
        DXGI_FORMAT format{};
        unsigned w{},h{};
        bool save(ID3D11DeviceContext* ctx,ID3D11View* src) noexcept {
            Ptr<ID3D11Resource> resource;
            Ptr<ID3D11Texture2D> texture;
            if(!ctx || !src)return false;
            src->GetResource(&resource);
            if(!resource || FAILED(resource.As(&texture)))return false;
            D3D11_TEXTURE2D_DESC d{};
            texture->GetDesc(&d);
            if(!supported(d.Format) || !d.Width || !d.Height || d.Width>2048 || d.Height>2048 ||
               d.ArraySize!=1 || d.MipLevels!=1 || d.SampleDesc.Count!=1)return false;
            if(!image || w!=d.Width || h!=d.Height || format!=d.Format) {
                Ptr<ID3D11Device> device;ctx->GetDevice(&device);
                d.Usage=D3D11_USAGE_STAGING;
                d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.BindFlags=d.MiscFlags=0;
                Ptr<ID3D11Texture2D> next;
                if(FAILED(device->CreateTexture2D(&d,nullptr,&next)))return false;
                w=d.Width;h=d.Height;format=d.Format;image.Swap(next);
            }
            ctx->CopyResource(image.Get(),texture.Get());
            return true;
        }
    };
    std::array<Plane,3> prior_,current_;
    unsigned pending_{},plane_{};
    bool saved_{},normals_{};
public:
    static constexpr bool supported(DXGI_FORMAT f) noexcept {
        return f==DXGI_FORMAT_R32G8X24_TYPELESS || f==DXGI_FORMAT_R32_TYPELESS || f==DXGI_FORMAT_R32_FLOAT ||
               f==DXGI_FORMAT_R8G8B8A8_TYPELESS || f==DXGI_FORMAT_B8G8R8A8_TYPELESS ||
               f==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
               f==DXGI_FORMAT_R8G8B8A8_UNORM || f==DXGI_FORMAT_B8G8R8A8_UNORM;
    }
    struct Result {
        uint64_t pixels{},different{},tags{};
        bool error{};
    };
    static Result compare(unsigned w,unsigned h,DXGI_FORMAT f,const D3D11_MAPPED_SUBRESOURCE& x,
                          const D3D11_MAPPED_SUBRESOURCE& y) noexcept {
        Result out{};
        const bool tags=f==DXGI_FORMAT_R32G8X24_TYPELESS;
        const size_t stride=tags?8u:4u;
        if(!w || !h || w>2048 || h>2048 || !supported(f) || !x.pData || !y.pData ||
           x.RowPitch<w*stride || y.RowPitch<w*stride) {out.error=true;return out;}
        out.pixels=uint64_t(w)*h;
        for(size_t j=0;j<h;++j) {
            const auto* a=static_cast<const uint8_t*>(x.pData)+j*x.RowPitch;
            const auto* b=static_cast<const uint8_t*>(y.pData)+j*y.RowPitch;
            if(!std::memcmp(a,b,w*stride))continue;
            for(size_t i=0;i<w*stride;i+=stride) {
                out.different+=std::memcmp(a+i,b+i,4)!=0;
                if(tags)out.tags+=a[i+4]!=b[i+4];
            }
        }
        return out;
    }
    bool busy() const noexcept {return pending_!=0;}
    bool saved() const noexcept {return saved_;}
    bool capture(ID3D11DeviceContext* ctx,bool first,ID3D11RenderTargetView* color,
                 ID3D11ShaderResourceView* depth,ID3D11ShaderResourceView* normals) noexcept {
        if(busy())return false;
        const bool ok=first || (saved_ && normals_==bool(normals));
        saved_=false;
        auto& dst=first?prior_:current_;
        if(!ok || !dst[0].save(ctx,color) || !dst[1].save(ctx,depth) ||
           (normals && !dst[2].save(ctx,normals)))return false;
        if(first){saved_=true;normals_=bool(normals);}
        else {pending_=normals?3:2;plane_=0;}
        return true;
    }
    void cancel() noexcept {saved_=false;}
    // Retire at most one plane each call. Busy storage stays private.
    template<class Done>
    void poll(ID3D11DeviceContext* ctx,Done done) noexcept {
        if(!busy() || !ctx)return;
        auto& a=prior_[plane_];auto& b=current_[plane_];
        Result r{};
        r.error=true;
        if(a.w==b.w && a.h==b.h && a.format==b.format) {
            D3D11_MAPPED_SUBRESOURCE x{},y{};
            constexpr auto flags=D3D11_MAP_FLAG_DO_NOT_WAIT;
            const auto hr=ctx->Map(a.image.Get(),0,D3D11_MAP_READ,flags,&x);
            if(hr==DXGI_ERROR_WAS_STILL_DRAWING)return;
            if(SUCCEEDED(hr)) {
                const auto other=ctx->Map(b.image.Get(),0,D3D11_MAP_READ,flags,&y);
                if(SUCCEEDED(other)) {
                    r=compare(a.w,a.h,a.format,x,y);
                    ctx->Unmap(b.image.Get(),0);
                }
                ctx->Unmap(a.image.Get(),0);
                if(other==DXGI_ERROR_WAS_STILL_DRAWING)return;
            }
        }
        done(plane_,r);
        ++plane_;--pending_;
    }
};
} // namespace vr::audit
