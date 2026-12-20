#pragma once
#include "Bridge.h"
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <algorithm>

namespace vr {
// One mutable attachment per publisher. Only the NT handle and metadata
// travel with the snapshots. GW2's single-threaded device and its COM
// objects always stay on the producer thread.
struct LightHandle {
    HANDLE value{};
    UINT width{},height{};
    DXGI_FORMAT format=DXGI_FORMAT_B8G8R8A8_UNORM;
    LUID adapter{};
    LightHandle()=default;
    LightHandle(const LightHandle&)=delete;
    LightHandle& operator=(const LightHandle&)=delete;
    ~LightHandle() { if(value) CloseHandle(value); }
};
struct LightTicket {
    enum State { fresh, reading, done, failed };
    std::atomic<State> state{fresh};
    std::shared_ptr<const LightHandle> handle;
};

// An RG32F atlas cannot portably be shared as RG32F. Carry each
// 64-bit texel as RGBA16_UINT through a keyed texture. Copy operations
// reinterpret bits only, with no sampling, quantisation or game state
// changes. The allowed integer <-> BC1 pairings are documented under
// "Format Conversion Using Direct3D 10.1" on Microsoft Learn.
// Two short strips bound scratch memory to 8 MiB per D3D device.
class AtlasStrips {
    ComPtr<ID3D11Texture2D> words_,blocks_;
    UINT width_{},height_{},rows_{};
public:
    static DXGI_FORMAT shared(DXGI_FORMAT format) noexcept {
        return format==DXGI_FORMAT_R32G32_FLOAT ? DXGI_FORMAT_R16G16B16A16_UINT : format;
    }
    bool prepare(ID3D11Device* device,UINT w,UINT h) {
        if(!w || !h || w>2048 || h>2048 || device->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0) return false;
        ComPtr<ID3D11Device> owner;
        if(words_) words_->GetDevice(&owner);
        if(owner.Get()==device && blocks_ && w==width_ && h==height_) return true;
        D3D11_TEXTURE2D_DESC s{};
        s.Width=w;s.Height=std::min(h,256u);s.ArraySize=s.MipLevels=s.SampleDesc.Count=1;
        s.Format=DXGI_FORMAT_R32G32_UINT;s.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> words,blocks;
        if(FAILED(device->CreateTexture2D(&s,nullptr,&words))) return false;
        s.Width*=4;s.Height*=4;s.Format=DXGI_FORMAT_BC1_UNORM;
        if(FAILED(device->CreateTexture2D(&s,nullptr,&blocks))) return false;
        width_=w;height_=h;rows_=s.Height/4;
        words_=std::move(words);blocks_=std::move(blocks);
        return true;
    }
    void copy(ID3D11DeviceContext* ctx,ID3D11Texture2D* dst,ID3D11Texture2D* src,bool pack) const noexcept {
        for(UINT y=0;y<height_;y+=rows_) {
            const auto count=std::min(rows_,height_-y);
            const D3D11_BOX from{0,y,0,width_,y+count,1};
            const D3D11_BOX words{0,0,0,width_,count,1};
            const D3D11_BOX blocks{0,0,0,width_*4,count*4,1};
            if(pack) {
                ctx->CopySubresourceRegion(words_.Get(),0,0,0,0,src,0,&from);
                ctx->CopySubresourceRegion(blocks_.Get(),0,0,0,0,words_.Get(),0,&words);
                ctx->CopySubresourceRegion(dst,0,0,y,0,blocks_.Get(),0,&blocks);
            } else {
                ctx->CopySubresourceRegion(blocks_.Get(),0,0,0,0,src,0,&from);
                ctx->CopySubresourceRegion(words_.Get(),0,0,0,0,blocks_.Get(),0,&blocks);
                ctx->CopySubresourceRegion(dst,0,0,y,0,words_.Get(),0,&words);
            }
        }
    }
};

class LightPublisher {
    AtlasStrips strips_;
    ComPtr<ID3D11Texture2D> surface_;
    ComPtr<IDXGIKeyedMutex> mutex_;
    std::shared_ptr<LightHandle> handle_;
    std::shared_ptr<LightTicket> active_;
    bool disabled_{};
    bool create(ID3D11Device* device,D3D11_TEXTURE2D_DESC desc) {
        auto handle=std::make_shared<LightHandle>();
        try { handle->adapter=adapterId(device); }
        catch(...) { return false; }
        handle->width=desc.Width;
        handle->height=desc.Height;
        if(desc.Format!=DXGI_FORMAT_R32G32_FLOAT) desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        handle->format=desc.Format;
        if(desc.Format==DXGI_FORMAT_R32G32_FLOAT && !strips_.prepare(device,desc.Width,desc.Height)) return false;
        desc.Format=AtlasStrips::shared(desc.Format);
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        desc.MiscFlags=D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX|D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
        ComPtr<IDXGIResource1> share;
        ComPtr<ID3D11Texture2D> surface;
        ComPtr<IDXGIKeyedMutex> mutex;
        if(FAILED(device->CreateTexture2D(&desc,nullptr,&surface)) || FAILED(surface.As(&mutex)) ||
           FAILED(surface.As(&share)) || FAILED(share->CreateSharedHandle(nullptr,
               DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,nullptr,&handle->value)) ||
           !handle->value) return false;
        handle_=std::move(handle);
        surface_=std::move(surface);
        mutex_=std::move(mutex);
        active_.reset();
        return true;
    }
public:
    static bool viewImage(DXGI_FORMAT view,const D3D11_TEXTURE2D_DESC& d) {
        return view==DXGI_FORMAT_B8G8R8A8_UNORM &&
               (d.Format==view || d.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS) &&
               d.Width<=4096 && d.Height<=4096 && d.Width*d.Height>=512u*512u &&
               d.MipLevels==1 && d.ArraySize==1 && d.SampleDesc.Count==1 && !d.SampleDesc.Quality &&
               d.Usage==D3D11_USAGE_DEFAULT && !d.CPUAccessFlags && !d.MiscFlags &&
               (d.BindFlags&D3D11_BIND_SHADER_RESOURCE) &&
               !(d.BindFlags&~(D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET));
    }
    static bool eligible(UINT index,DXGI_FORMAT view,const D3D11_TEXTURE2D_DESC& d) {
        return index==14 && viewImage(view,d);
    }
    static bool atlas(const D3D11_TEXTURE2D_DESC& d) {
        return d.Format==DXGI_FORMAT_R32G32_FLOAT && d.Width==d.Height && d.Width && d.Width<=2048 &&
               d.MipLevels==1 && d.ArraySize==1 && d.SampleDesc.Count==1 && !d.SampleDesc.Quality &&
               d.Usage==D3D11_USAGE_DEFAULT && !d.CPUAccessFlags && !d.MiscFlags &&
               d.BindFlags==D3D11_BIND_SHADER_RESOURCE;
    }
    std::shared_ptr<LightTicket> publish(ID3D11DeviceContext* ctx,ID3D11Texture2D* input,
                                          DXGI_FORMAT requested=DXGI_FORMAT_B8G8R8A8_UNORM) {
        if(disabled_ || !ctx || !input || ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return {};
        D3D11_TEXTURE2D_DESC desc{};
        input->GetDesc(&desc);
        if(requested==DXGI_FORMAT_R32G32_FLOAT ? !atlas(desc) : !eligible(14,requested,desc)) return {};
        ComPtr<ID3D11Device> device,owner;
        ctx->GetDevice(&device);
        input->GetDevice(&owner);
        if(owner.Get()!=device.Get()) return {};
        UINT64 key=0;
        if(active_) {
            const auto state=active_->state.load();
            if(state==LightTicket::failed) disabled_=true;
            if(disabled_ || state==LightTicket::reading) return {};
            if(state==LightTicket::fresh) {
                // A filtered batch might never use this light at all.
                if(active_.use_count()!=1) return {};
                key=1;
            }
        }
        if(surface_) surface_->GetDevice(owner.ReleaseAndGetAddressOf());
        if(!surface_ || device.Get()!=owner.Get() || handle_->width!=desc.Width || handle_->height!=desc.Height || handle_->format!=requested) {
            if(!create(device.Get(),desc)) { disabled_=true; return {}; }
            key=0;
        }
        auto next=std::make_shared<LightTicket>();
        next->handle=handle_;
        // A busy exporter falls back to the ordinary bounded staging path.
        if(mutex_->AcquireSync(key,0)!=S_OK) return {};
        if(requested==DXGI_FORMAT_R32G32_FLOAT) strips_.copy(ctx,surface_.Get(),input,true);
        else ctx->CopyResource(surface_.Get(),input);
        if(mutex_->ReleaseSync(1)!=S_OK) { disabled_=true; return {}; }
        active_=next;
        return next;
    }
};

class LightReader {
    AtlasStrips strips_;
    std::shared_ptr<LightTicket> ticket_;
    std::shared_ptr<const LightHandle> opened_;
    ComPtr<ID3D11Texture2D> shared_,local_;
    ComPtr<IDXGIKeyedMutex> mutex_;
    ComPtr<ID3D11ShaderResourceView> view_;
    bool held_{};
    bool release() {
        if(!held_) return true;
        held_=false;
        const bool ok=mutex_->ReleaseSync(0)==S_OK;
        ticket_->state.store(ok?LightTicket::done:LightTicket::failed);
        ticket_.reset();
        return ok;
    }
public:
    LightReader()=default;
    LightReader(const LightReader&)=delete;
    LightReader& operator=(const LightReader&)=delete;
    ~LightReader() { release(); }
    void reset() {
        release();
        ticket_.reset();opened_.reset();strips_={};
        view_.Reset();mutex_.Reset();local_.Reset();shared_.Reset();
    }
    // May be called by the private resource builder. No context access here.
    bool open(ID3D11Device* device,const std::shared_ptr<LightTicket>& ticket,UINT w,UINT h,
              DXGI_FORMAT format=DXGI_FORMAT_B8G8R8A8_UNORM) {
        if(held_ || !device || !ticket || !ticket->handle) return false;
        const auto& handle=*ticket->handle;
        if(!handle.value || handle.width!=w || handle.height!=h || handle.format!=format ||
           (format!=DXGI_FORMAT_B8G8R8A8_UNORM && format!=DXGI_FORMAT_R32G32_FLOAT)) return false;
        auto expected=LightTicket::fresh;
        if(!ticket->state.compare_exchange_strong(expected,LightTicket::reading)) return false;
        auto fail=[&]{ticket->state.store(LightTicket::failed);return false;};
        ComPtr<ID3D11Device> owner;
        if(shared_) shared_->GetDevice(&owner);
        if(opened_!=ticket->handle || owner.Get()!=device) {
            try { if(!sameAdapter(handle.adapter,adapterId(device))) return fail(); }
            catch(...) { return fail(); }
            ComPtr<ID3D11Device1> newer;
            ComPtr<ID3D11Texture2D> shared;
            ComPtr<IDXGIKeyedMutex> mutex;
            if(FAILED(device->QueryInterface(IID_PPV_ARGS(&newer))) ||
               FAILED(newer->OpenSharedResource1(handle.value,IID_PPV_ARGS(&shared))) ||
               FAILED(shared.As(&mutex))) return fail();
            shared_=shared;
            mutex_=mutex;
            opened_=ticket->handle;
        }
        D3D11_TEXTURE2D_DESC d{};
        shared_->GetDesc(&d);
        if(d.Width!=w || d.Height!=h || d.Format!=AtlasStrips::shared(format) ||
           d.ArraySize!=1 || d.MipLevels!=1 || d.SampleDesc.Count!=1 ||
           !(d.MiscFlags&D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX)) return fail();
        if(format==DXGI_FORMAT_R32G32_FLOAT && !strips_.prepare(device,w,h)) return fail();
        d.Format=format;
        d.MiscFlags=0;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        view_.Reset();
        local_.Reset();
        if(FAILED(device->CreateTexture2D(&d,nullptr,&local_)) ||
           FAILED(device->CreateShaderResourceView(local_.Get(),nullptr,&view_)) ||
           mutex_->AcquireSync(1,0)!=S_OK) return fail();
        ticket_=ticket;
        held_=true;
        return true;
    }
    ID3D11ShaderResourceView* view() const { return view_.Get(); }
    // XR thread only. Both eyes and all later head poses sample the same
    // private copy, even if the game immediately reuses the shared surface.
    bool copy(ID3D11DeviceContext* ctx) {
        if(!held_ || !ctx || ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
        ComPtr<ID3D11Device> a,b;
        ctx->GetDevice(&a);
        local_->GetDevice(&b);
        if(a.Get()!=b.Get()) return false;
        if(ticket_->handle->format==DXGI_FORMAT_R32G32_FLOAT) strips_.copy(ctx,local_.Get(),shared_.Get(),false);
        else ctx->CopyResource(local_.Get(),shared_.Get());
        return release();
    }
};
}
