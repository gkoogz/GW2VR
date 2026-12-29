#pragma once
#include "Bridge.h"
#ifdef GW2VR_TEST_MATERIAL_TIMING
#include "MaterialTiming.h"
#endif
#include "../src/LightPatterns.h"
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <algorithm>
#include <array>

namespace vr {
// One mutable attachment per publisher. Only the NT handle and metadata
// travel with the snapshots. GW2's single-threaded device and its COM
// objects always stay on the producer thread.
struct LightHandle {
    HANDLE value{};
    UINT width{},height{};
    bool blockTransport{};  // BC1 stores raw words. It is never sampled.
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
// A shareable BC1 texture can itself carry the raw blocks. Keep the RGBA16
// route on devices without that capability. Scratch is at most 4 or 8 MiB
// per device respectively. No compression or decompression ever takes place.
class AtlasStrips {
    ComPtr<ID3D11Texture2D> words_,blocks_;
    UINT width_{},height_{},rows_{};
public:
    static DXGI_FORMAT shared(DXGI_FORMAT format) noexcept {
        return format==DXGI_FORMAT_R32G32_FLOAT ? DXGI_FORMAT_R16G16B16A16_UINT : format;
    }
    static bool canShareBlocks(ID3D11Device* device) noexcept {
        D3D11_FEATURE_DATA_FORMAT_SUPPORT2 f{DXGI_FORMAT_BC1_UNORM,0};
        return device && device->GetFeatureLevel()>=D3D_FEATURE_LEVEL_11_0 &&
            SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_FORMAT_SUPPORT2,&f,sizeof f)) &&
            (f.OutFormatSupport2&D3D11_FORMAT_SUPPORT2_SHAREABLE)!=0;
    }
    bool prepare(ID3D11Device* device,UINT w,UINT h,bool direct=false) {
        if(!w || !h || w>2048 || h>2048 || device->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0) return false;
        ComPtr<ID3D11Device> owner;
        if(words_) words_->GetDevice(&owner);
        if(owner.Get()==device && (!blocks_)==direct && w==width_ && h==height_) return true;
        D3D11_TEXTURE2D_DESC s{};
        s.Width=w;s.Height=std::min(h,256u);s.ArraySize=s.MipLevels=s.SampleDesc.Count=1;
        s.Format=DXGI_FORMAT_R32G32_UINT;s.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> words,blocks;
        if(FAILED(device->CreateTexture2D(&s,nullptr,&words))) return false;
        const UINT rows=s.Height;
        if(!direct) {
            s.Width*=4;s.Height*=4;s.Format=DXGI_FORMAT_BC1_UNORM;
            if(FAILED(device->CreateTexture2D(&s,nullptr,&blocks))) return false;
        }
        width_=w;height_=h;rows_=rows;
        words_=std::move(words);blocks_=std::move(blocks);
        return true;
    }
    void copy(ID3D11DeviceContext* ctx,ID3D11Texture2D* dst,ID3D11Texture2D* src,bool pack) const noexcept {
        for(UINT y=0;y<height_;y+=rows_) {
            const auto count=std::min(rows_,height_-y);
            const D3D11_BOX from{0,y,0,width_,y+count,1};
            const D3D11_BOX words{0,0,0,width_,count,1};
            const D3D11_BOX blocks{0,0,0,width_*4,count*4,1};
            if(!blocks_) {
                // Coordinates are texels of their respective resources. The
                // shared texture is four times wider and taller, including
                // for odd input sizes and the short last strip.
                if(pack) {
                    ctx->CopySubresourceRegion(words_.Get(),0,0,0,0,src,0,&from);
                    ctx->CopySubresourceRegion(dst,0,0,y*4,0,words_.Get(),0,&words);
                } else {
                    const D3D11_BOX rows{0,y*4,0,width_*4,(y+count)*4,1};
                    ctx->CopySubresourceRegion(words_.Get(),0,0,0,0,src,0,&rows);
                    ctx->CopySubresourceRegion(dst,0,0,y,0,words_.Get(),0,&words);
                }
                continue;
            }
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
    bool rejectBlocks_{};
    bool create(ID3D11Device* device,D3D11_TEXTURE2D_DESC desc,bool direct=false) {
        auto handle=std::make_shared<LightHandle>();
        try { handle->adapter=adapterId(device); }
        catch(...) { return false; }
        handle->width=desc.Width;
        handle->height=desc.Height;
        if(desc.Format!=DXGI_FORMAT_R32G32_FLOAT && desc.Format!=DXGI_FORMAT_R32_FLOAT &&
           desc.Format!=DXGI_FORMAT_R16_UNORM && desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM)
            desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        handle->format=desc.Format;
        if(desc.Format==DXGI_FORMAT_R32G32_FLOAT && !strips_.prepare(device,desc.Width,desc.Height,direct)) return false;
        if(direct) {
            desc.Width*=4;desc.Height*=4;
            desc.Format=DXGI_FORMAT_BC1_UNORM;
            desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            handle->blockTransport=true;
        } else {
            desc.Format=AtlasStrips::shared(desc.Format);
            desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        }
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
    // Single producer. A slow eye import can keep a ticket busy for a
    // frame. Let the caller skip preparation and retry on the next frame.
    bool available() const noexcept {
        if(disabled_)return false;
        if(!active_)return true;
        const auto state=active_->state.load();
        return state==LightTicket::done || (state==LightTicket::fresh && active_.use_count()==1);
    }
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
    // Only the private output of ShadowDepth can use this path.
    static bool scalar(const D3D11_TEXTURE2D_DESC& d) {
        return d.Format==DXGI_FORMAT_R32_FLOAT && d.Width==d.Height && d.Width>=64 && d.Width<=2048 &&
               d.MipLevels==1 && d.ArraySize==1 && d.SampleDesc.Count==1 && !d.SampleDesc.Quality &&
               d.Usage==D3D11_USAGE_DEFAULT && !d.CPUAccessFlags && !d.MiscFlags &&
               d.BindFlags==D3D11_BIND_UNORDERED_ACCESS;
    }
    // Only the private output of SunShadow.
    static bool sunMap(const D3D11_TEXTURE2D_DESC& d) {
        return d.Format==DXGI_FORMAT_R16_UNORM && d.Width>=64 && d.Width<=8192 && d.Height>=64 && d.Height<=8192 &&
               d.MipLevels==1 && d.ArraySize==1 && d.SampleDesc.Count==1 && !d.SampleDesc.Quality &&
               d.Usage==D3D11_USAGE_DEFAULT && !d.CPUAccessFlags && !d.MiscFlags &&
               d.BindFlags==D3D11_BIND_UNORDERED_ACCESS;
    }
    static bool patterns(const D3D11_TEXTURE2D_DESC& d) {
        return d.Format==DXGI_FORMAT_R8G8B8A8_UNORM && LightPatterns::dimensions(d.Width,d.Height) &&
               d.MipLevels==1 && d.ArraySize==1 && d.SampleDesc.Count==1 && !d.SampleDesc.Quality &&
               d.Usage==D3D11_USAGE_DEFAULT && !d.CPUAccessFlags && !d.MiscFlags &&
               d.BindFlags==D3D11_BIND_UNORDERED_ACCESS;
    }
    std::shared_ptr<LightTicket> publish(ID3D11DeviceContext* ctx,ID3D11Texture2D* input,
                                          DXGI_FORMAT requested=DXGI_FORMAT_B8G8R8A8_UNORM) {
        if(disabled_ || !ctx || !input || ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return {};
        D3D11_TEXTURE2D_DESC desc{};
        input->GetDesc(&desc);
        if(requested==DXGI_FORMAT_R32G32_FLOAT ? !atlas(desc) :
           requested==DXGI_FORMAT_R8G8B8A8_UNORM ? !patterns(desc) :
           requested==DXGI_FORMAT_R16_UNORM ? !sunMap(desc) :
           requested==DXGI_FORMAT_R32_FLOAT ? !scalar(desc) : !eligible(14,requested,desc))return {};
        ComPtr<ID3D11Device> device,owner;
        ctx->GetDevice(&device);
        input->GetDevice(&owner);
        if(owner.Get()!=device.Get()) return {};
        UINT64 key=0;
        if(active_) {
            const auto state=active_->state.load();
            // If the importer rejected BC1, create the compatible transfer
            // on the next capture. Do not keep retrying a rejected format.
            if(state==LightTicket::failed) {
                if(!active_->handle->blockTransport)disabled_=true;
                else {
                    rejectBlocks_=true;
                    surface_.Reset();mutex_.Reset();handle_.reset();active_.reset();
                }
            }
            if(disabled_ || state==LightTicket::reading) return {};
            if(state==LightTicket::fresh) {
                // A filtered batch might never use this light at all.
                if(active_.use_count()!=1) return {};
                key=1;
            }
        }
        if(surface_) surface_->GetDevice(owner.ReleaseAndGetAddressOf());
        if(!surface_ || device.Get()!=owner.Get() || handle_->width!=desc.Width || handle_->height!=desc.Height || handle_->format!=requested) {
            const bool direct=requested==DXGI_FORMAT_R32G32_FLOAT && !rejectBlocks_ &&
                AtlasStrips::canShareBlocks(device.Get());
            if(!direct || !create(device.Get(),desc,true)) {
                if(direct)rejectBlocks_=true;
                if(!create(device.Get(),desc)) { disabled_=true; return {}; }
            }
            key=0;
        }
        auto next=std::make_shared<LightTicket>();
        next->handle=handle_;
        // A busy exporter falls back to the ordinary bounded staging path.
#ifdef GW2VR_TEST_MATERIAL_TIMING
        auto transport=MaterialTiming::Span::transport();
#endif
        if(mutex_->AcquireSync(key,0)!=S_OK) return {};
#ifdef GW2VR_TEST_MATERIAL_TIMING
        transport.next(MaterialTiming::Copy);
#endif
        if(requested==DXGI_FORMAT_R32G32_FLOAT) strips_.copy(ctx,surface_.Get(),input,true);
        else ctx->CopyResource(surface_.Get(),input);
#ifdef GW2VR_TEST_MATERIAL_TIMING
        transport.next(MaterialTiming::Release);
#endif
        if(mutex_->ReleaseSync(1)!=S_OK) { disabled_=true; return {}; }
#ifdef GW2VR_TEST_MATERIAL_TIMING
        transport.finish();
#endif
        active_=next;
        return next;
    }
};

// Lease one private copy per in-flight scene. The reader, both eyes and
// every saved angle share the lease. A raw view by itself is a borrow.
struct PrivateLight {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> srv;
};
using LightLease=std::shared_ptr<const PrivateLight>;

class LightPool {
    // Primary, builder, three saved views and one spare. Keep at most
    // one idle allocation after each acquisition. Unusually long-lived
    // references can spill to unpooled, immutable private copies.
    std::array<LightLease,6> slots_{};
    ID3D11Device* device_{};
    UINT width_{},height_{};
    DXGI_FORMAT format_{};
    size_t reuses_{};
public:
    size_t reuses() const noexcept {return reuses_;}
    LightLease acquire(ID3D11Device* device,const D3D11_TEXTURE2D_DESC& d) {
        if(device!=device_ || width_!=d.Width || height_!=d.Height || format_!=d.Format) {
            slots_={};
            device_=device;
            width_=d.Width;height_=d.Height;format_=d.Format;
        }
        LightLease* empty=nullptr;
        LightLease choice;
        bool spare=false;
        for(auto& target:slots_) {
            if(target && target.use_count()==1) {
                if(!choice) choice=target;
                else if(!spare) spare=true;
                else target.reset();
            }
            if(!target && !empty) empty=&target;
        }
        if(choice) {++reuses_;return choice;}
        auto output=std::make_shared<PrivateLight>();
        if(FAILED(device->CreateTexture2D(&d,nullptr,&output->texture)) ||
           FAILED(device->CreateShaderResourceView(output->texture.Get(),nullptr,&output->srv))) return {};
        if(empty) *empty=output;
        return output;
    }
};

class LightReader {
    AtlasStrips strips_;
    std::shared_ptr<LightTicket> ticket_;
    std::shared_ptr<const LightHandle> opened_;
    ComPtr<ID3D11Texture2D> shared_;
    ComPtr<IDXGIKeyedMutex> mutex_;
    LightPool pool_;
    LightLease local_;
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
        mutex_.Reset();local_.reset();shared_.Reset();pool_={};
    }
    // May be called by the private resource builder. No context access here.
    bool open(ID3D11Device* device,const std::shared_ptr<LightTicket>& ticket,UINT w,UINT h,
              DXGI_FORMAT format=DXGI_FORMAT_B8G8R8A8_UNORM) {
        if(held_ || !device || !ticket || !ticket->handle) return false;
        const auto& handle=*ticket->handle;
        if(!handle.value || handle.width!=w || handle.height!=h || handle.format!=format ||
           (format!=DXGI_FORMAT_B8G8R8A8_UNORM && format!=DXGI_FORMAT_R32G32_FLOAT &&
            format!=DXGI_FORMAT_R32_FLOAT && format!=DXGI_FORMAT_R16_UNORM &&
            !(format==DXGI_FORMAT_R8G8B8A8_UNORM && LightPatterns::dimensions(w,h)))) return false;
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
        const bool direct=handle.blockTransport;
        if(direct && (format!=DXGI_FORMAT_R32G32_FLOAT || !w || w!=h || w>2048))return fail();
        if(d.Width!=(direct?4*w:w) || d.Height!=(direct?4*h:h) ||
           d.Format!=(direct?DXGI_FORMAT_BC1_UNORM:AtlasStrips::shared(format)) ||
           d.ArraySize!=1 || d.MipLevels!=1 || d.SampleDesc.Count!=1 ||
           !(d.MiscFlags&D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX)) return fail();
        if(format==DXGI_FORMAT_R32_FLOAT) {
            UINT flags{};
            if(w!=h || w<64 || w>2048 || FAILED(device->CheckFormatSupport(format,&flags)) ||
               !(flags&D3D11_FORMAT_SUPPORT_SHADER_SAMPLE_COMPARISON))return fail();
        }
        if(format==DXGI_FORMAT_R16_UNORM) {
            UINT flags{};
            if(FAILED(device->CheckFormatSupport(format,&flags)) ||
               !(flags&D3D11_FORMAT_SUPPORT_SHADER_SAMPLE_COMPARISON))return fail();
        }
        if(format==DXGI_FORMAT_R32G32_FLOAT && !strips_.prepare(device,w,h,direct)) return fail();
        d.Width=w;d.Height=h;d.Format=format;
        d.MiscFlags=0;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        local_.reset();
        try { local_=pool_.acquire(device,d); }
        catch(const std::bad_alloc&) {return fail();}
        if(!local_ || mutex_->AcquireSync(1,0)!=S_OK) return fail();
        ticket_=ticket;
        held_=true;
        return true;
    }
    LightLease view() const {return local_;}
    size_t reuses() const noexcept {return pool_.reuses();}
    // XR thread only. Both eyes and all later head poses sample the same
    // private copy, even if the game immediately reuses the shared surface.
    bool copy(ID3D11DeviceContext* ctx) {
        if(!held_ || !ctx || ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
        ComPtr<ID3D11Device> a,b;
        ctx->GetDevice(&a);
        local_->texture->GetDevice(&b);
        if(a.Get()!=b.Get()) return false;
        if(ticket_->handle->format==DXGI_FORMAT_R32G32_FLOAT) strips_.copy(ctx,local_->texture.Get(),shared_.Get(),false);
        else ctx->CopyResource(local_->texture.Get(),shared_.Get());
        return release();
    }
};
}
