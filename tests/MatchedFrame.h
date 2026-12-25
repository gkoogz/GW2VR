#pragma once
#include "Bridge.h"
#include <array>

namespace vr {
// The game owns the export resources for the entire handoff. The worker
// receives only borrowed DXGI handles and creates private local copies.
// A new capture cannot begin until both surfaces are private or retired.
struct MatchedFrame {
    FrameInfo info;
    HANDLE color{},depth{};
    // Tag changes when the producer recreates a shared surface. DXGI
    // handles alone can be recycled. The cached objects belong to the
    // consumer device and never skip the per-publication key acquisition.
    using Tag=std::shared_ptr<const int>;
    Tag colorTag,depthTag;
    bool colorPair{};
    struct Import {
        Tag tag;
        HANDLE handle{};
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11Texture2D> src;
        ComPtr<IDXGIKeyedMutex> mutex;
        // Only for a reader that lets go of its private picture before the
        // next read (ground marks: the separation drops them). The picture
        // of the last read is written again once nobody else holds it,
        // instead of a new one of the whole size for every scene.
        bool reuse{};
        unsigned made{};
        ComPtr<ID3D11Texture2D> spare;
        ComPtr<ID3D11ShaderResourceView> spareView;
    };
    struct Imports {
        Import color,depth;
        void reuse(bool on) {
            for(auto* i:{&color,&depth}) {
                i->reuse=on;
                if(!on) {i->spare.Reset();i->spareView.Reset();}
            }
        }
    };
    bool read(ID3D11Device* dev,ID3D11DeviceContext* ctx,Sample& result,Imports* cache=nullptr) const {
        if(!dev || !ctx || !color || !depth || !info.lens.valid() || !info.width || !info.height) return false;
        ComPtr<ID3D11Device> owner;
        ctx->GetDevice(&owner);
        if(owner.Get()!=dev) return false;
        Sample next;
        next.info=info;
        struct Lease {
            ComPtr<IDXGIKeyedMutex> mutex;
            ComPtr<ID3D11Texture2D> src,dst;
            bool held{};
            UINT releaseKey=1;
            ~Lease(){if(held) mutex->ReleaseSync(releaseKey);}
        } a,b;
        auto open=[&](HANDLE h,ComPtr<ID3D11ShaderResourceView>& view,bool z,Lease& key) {
            auto& src=key.src;
            auto& dst=key.dst;
            const auto& tag=z?depthTag:colorTag;
            auto* entry=cache ? (z?&cache->depth:&cache->color) : nullptr;
            if(tag && entry && entry->tag==tag && entry->handle==h && entry->device.Get()==dev) {
                src=entry->src;
                key.mutex=entry->mutex;
            } else {
                if(FAILED(dev->OpenSharedResource(h,IID_PPV_ARGS(&src))) || FAILED(src.As(&key.mutex))) return false;
                if(tag && entry) {
                    entry->tag=tag;entry->handle=h;entry->device=dev;
                    entry->src=src;entry->mutex=key.mutex;
                }
            }
            D3D11_TEXTURE2D_DESC d{};
            src->GetDesc(&d);
            if(d.Width!=info.width || d.Height!=info.height || d.ArraySize!=1 || d.MipLevels!=1 ||
               d.SampleDesc.Count!=1 || (z && !colorPair ? d.Format!=DXGI_FORMAT_R32_FLOAT :
                   d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && d.Format!=DXGI_FORMAT_R8G8B8A8_UNORM)) return false;
            d.MiscFlags=0;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            if(entry && entry->reuse && entry->spare && entry->spareView) {
                D3D11_TEXTURE2D_DESC old{};
                entry->spare->GetDesc(&old);
                ComPtr<ID3D11Device> maker;
                entry->spare->GetDevice(&maker);
                entry->spareView->AddRef();
                // One reference is this cache's own: then no scene shows it.
                if(entry->spareView->Release()==1 && maker.Get()==dev && old.Width==d.Width &&
                   old.Height==d.Height && old.Format==d.Format) {
                    dst=entry->spare;
                    view=entry->spareView;
                }
            }
            if(!dst) {
                if(FAILED(dev->CreateTexture2D(&d,nullptr,&dst)) ||
                   FAILED(dev->CreateShaderResourceView(dst.Get(),nullptr,&view))) return false;
                if(entry) {
                    ++entry->made;
                    if(entry->reuse) {entry->spare=dst;entry->spareView=view;}
                }
            }
            if(key.mutex->AcquireSync(1,0)!=S_OK) {view.Reset();return false;}
            key.held=true;
            return true;
        };
        if(!open(color,colorPair?next.opaqueColor:next.world,false,a) ||
           !open(depth,colorPair?next.surfaceColor:next.depth,true,b)) return false;
        ctx->CopyResource(a.dst.Get(),a.src.Get());
        ctx->CopyResource(b.dst.Get(),b.src.Get());
        a.releaseKey=b.releaseKey=0;
        result=std::move(next);
        return true;
    }
};

class FramePublisher {
    struct Surface {
        ComPtr<ID3D11Texture2D> target;
        ComPtr<IDXGIKeyedMutex> mutex;
        HANDLE handle{};
        MatchedFrame::Tag tag;
        bool enter(ID3D11Device* dev,D3D11_TEXTURE2D_DESC d) {
            if(target) {
                D3D11_TEXTURE2D_DESC old{};
                target->GetDesc(&old);
                ComPtr<ID3D11Device> owner;
                target->GetDevice(&owner);
                if(owner.Get()==dev && old.Width==d.Width && old.Height==d.Height && old.Format==d.Format &&
                   mutex && handle && (mutex->AcquireSync(0,0)==S_OK ||
                   // A frame that nobody read still holds the reader's key. Take it
                   // back instead of creating two full-size textures again.
                   mutex->AcquireSync(1,0)==S_OK)) return true;
            }
            *this={};
            tag=std::make_shared<const int>(0);
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
            d.Usage=D3D11_USAGE_DEFAULT;d.CPUAccessFlags=0;
            d.MiscFlags=D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
            ComPtr<IDXGIResource> resource;
            return SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&target)) && SUCCEEDED(target.As(&mutex)) &&
                   SUCCEEDED(target.As(&resource)) && SUCCEEDED(resource->GetSharedHandle(&handle)) &&
                   handle && mutex->AcquireSync(0,0)==S_OK;
        }
    } color_,depth_;
    bool open_{};
    static bool plain(DXGI_FORMAT& f) noexcept {
        switch(f) {
        case DXGI_FORMAT_B8G8R8A8_TYPELESS:case DXGI_FORMAT_B8G8R8A8_UNORM:case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
            f=DXGI_FORMAT_B8G8R8A8_UNORM;return true;
        case DXGI_FORMAT_R8G8B8A8_TYPELESS:case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
            f=DXGI_FORMAT_R8G8B8A8_UNORM;return true;
        default:return false;
        }
    }
public:
    // A colour pair whose first picture is gone before the second exists,
    // such as a render target before and after a few draws. The first goes
    // straight into the shared surface and both stay with the producer until
    // the second arrives: two whole-picture copies, not three, and no
    // private picture to keep. Nothing here waits.
    bool begin(ID3D11DeviceContext* ctx,ID3D11Texture2D* first) {
        abandon();
        if(!ctx || !first) return false;
        D3D11_TEXTURE2D_DESC d{};
        first->GetDesc(&d);
        if(d.ArraySize!=1 || d.MipLevels!=1 || d.SampleDesc.Count!=1 || !plain(d.Format)) return false;
        ComPtr<ID3D11Device> device,owner;
        ctx->GetDevice(&device);
        first->GetDevice(&owner);
        if(owner!=device || !color_.enter(device.Get(),d)) return false;
        if(!depth_.enter(device.Get(),d)) {color_.mutex->ReleaseSync(0);return false;}
        ctx->CopyResource(color_.target.Get(),first);
        return open_=true;
    }
    bool finish(ID3D11DeviceContext* ctx,ID3D11Texture2D* second,FrameInfo info,MatchedFrame& frame) {
        frame={};
        if(!open_) return false;
        D3D11_TEXTURE2D_DESC d{},z{};
        color_.target->GetDesc(&d);
        ComPtr<ID3D11Device> device,owner;
        color_.target->GetDevice(&device);
        if(second) {second->GetDesc(&z);second->GetDevice(&owner);}
        if(!ctx || owner!=device || !info.lens.valid() || !(info.zFar>0) || d.Width!=info.width || d.Height!=info.height ||
           z.Width!=d.Width || z.Height!=d.Height || z.ArraySize!=1 || z.MipLevels!=1 || z.SampleDesc.Count!=1 ||
           !plain(z.Format) || z.Format!=d.Format) {abandon();return false;}
        ctx->CopyResource(depth_.target.Get(),second);
        open_=false;
        auto a=color_.mutex->ReleaseSync(1);
        auto b=depth_.mutex->ReleaseSync(1);
        if(a!=S_OK || b!=S_OK) return false;
        frame={info,color_.handle,depth_.handle,color_.tag,depth_.tag,true};
        return true;
    }
    // The second picture never came. The surfaces go back unpublished.
    void abandon() noexcept {
        if(!open_) return;
        open_=false;
        color_.mutex->ReleaseSync(0);
        depth_.mutex->ReleaseSync(0);
    }
    bool capture(ID3D11DeviceContext* ctx,ID3D11Texture2D* color,ID3D11Texture2D* depth,
                 FrameInfo info,MatchedFrame& frame,bool colors=false) {
        frame={};
        if(!ctx || !color || !depth || !info.lens.valid() || !(info.zFar>0)) return false;
        D3D11_TEXTURE2D_DESC d{},z{};
        color->GetDesc(&d);
        depth->GetDesc(&z);
        if(d.Width!=info.width || d.Height!=info.height || z.Width!=info.width || z.Height!=info.height ||
           d.ArraySize!=1 || d.MipLevels!=1 || d.SampleDesc.Count!=1 ||
           z.ArraySize!=1 || z.MipLevels!=1 || z.SampleDesc.Count!=1 ||
           (colors ? z.Format!=d.Format : z.Format!=DXGI_FORMAT_R32_FLOAT && z.Format!=DXGI_FORMAT_R32_TYPELESS)) return false;
        if(!plain(d.Format)) return false;
        z.Format=colors?d.Format:DXGI_FORMAT_R32_FLOAT;
        ComPtr<ID3D11Device> device;
        ctx->GetDevice(&device);
        ComPtr<ID3D11Device> aDevice,bDevice;
        color->GetDevice(&aDevice); depth->GetDevice(&bDevice);
        if(aDevice!=device || bDevice!=device) return false;
        if(!color_.enter(device.Get(),d)) return false;
        if(!depth_.enter(device.Get(),z)) {color_.mutex->ReleaseSync(0);return false;}
        ctx->CopyResource(color_.target.Get(),color);
        ctx->CopyResource(depth_.target.Get(),depth);
        auto a=color_.mutex->ReleaseSync(1);
        auto b=depth_.mutex->ReleaseSync(1);
        if(a!=S_OK || b!=S_OK) return false;
        frame={info,color_.handle,depth_.handle,color_.tag,depth_.tag,colors};
        return true;
    }
};
} // namespace vr
