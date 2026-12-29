#pragma once
#if !defined(GW2VR_MOTION_AUDIT) || !defined(GW2VR_TEST_SHADE_POOL)
#error "Private shading storage is a motion-host experiment"
#endif
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <new>
#include <utility>

namespace vr::audit {
struct ShadeStats {
    using Count=std::atomic<unsigned long long>;
    std::atomic<bool> enabled{},clock{};
    Count requests{},hits{},made{},fallback{},busy{},bytes{},separateUs{},adaptUs{};
    Count saves{},copies{},savedBytes{};
    static void header(FILE* file) noexcept {
        std::fputs(" spRequests spHits spMade spFallback spBusy spBytes spSeparateUs spAdaptUs wrSaved wrCopies wrBytes",file);
    }
    void record(FILE* file) const noexcept {
        for(auto* n:{&requests,&hits,&made,&fallback,&busy,&bytes,&separateUs,&adaptUs,&saves,&copies,&savedBytes})
            std::fprintf(file," %llu",n->load(std::memory_order_relaxed));
    }
    // The clock-only control includes the same allocation calls as the
    // ordinary renderer. No shader, dispatch or readback in these times.
    class Clock {
        using Time=std::chrono::steady_clock;
        Count* counter_{};
        Time::time_point start_{};
    public:
        Clock(bool on,Count& n) noexcept {
            if(on){counter_=&n;start_=Time::now();}
        }
        void stop() noexcept {
            if(!counter_)return;
            const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Time::now()-start_).count();
            counter_->fetch_add((ns+500)/1000,std::memory_order_relaxed);
            counter_=nullptr;
        }
        ~Clock(){stop();}
    };
};
inline ShadeStats shadeStats;

// Private, immediate world queue only. separateSurface and adjustShine
// overwrite every texel before any consumer sees the returned views.
// Slots never keep old views. Each issue has a new ticket pinned by both
// views and by any sRGB alias. LightingHistory, SceneAngles, Reference and
// delayed consumers keep ordinary SRVs, so no frame count implies expiry.
class ShadePool {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Ticket final : IUnknown {
        std::atomic<ULONG> owners{1}; // the pool's one reference
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** result) noexcept override {
            if(!result)return E_POINTER;
            *result=nullptr;
            if(!IsEqualIID(id,__uuidof(IUnknown)))return E_NOINTERFACE;
            *result=static_cast<IUnknown*>(this);AddRef();return S_OK;
        }
        ULONG STDMETHODCALLTYPE AddRef() noexcept override {return ++owners;}
        ULONG STDMETHODCALLTYPE Release() noexcept override {
            const auto n=--owners;
            if(!n)delete this;
            return n;
        }
    };
    static constexpr GUID stamp{0x3de14553,0x4b82,0x4963,{0xaa,0xbf,0xb1,0x8b,0x21,0xea,0x41,0xe6}};
    struct Place {
        Ptr<ID3D11Texture2D> picture;
        Ptr<Ticket> ticket;
        bool free() const noexcept {
            if(!ticket || ticket.Get()->owners.load()!=1)return false;
            // GetResource is temporary in this renderer. As in MatchedFrame,
            // also decline any observable outstanding direct reference.
            picture.Get()->AddRef();
            return picture.Get()->Release()==1;
        }
    };
    static constexpr unsigned worldCount=8;
    std::array<Place,worldCount+4> slots_;
    Ptr<ID3D11DeviceContext> queue_;
    UINT width_{},height_{};
    uint64_t held_{};
    bool issue(ID3D11DeviceContext* ctx,ID3D11Device* device,UINT w,UINT h,unsigned type,
               Ptr<ID3D11ShaderResourceView>& read,Ptr<ID3D11UnorderedAccessView>& write) noexcept {
        if(!ctx || !device || !w || !h || w>8192 || h>8192 || type>Depth || read || write ||
           ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return false;
        Ptr<ID3D11Device> owner;
        ctx->GetDevice(&owner);
        if(owner.Get()!=device)return false;
        Ptr<ID3D11Predicate> pred;
        BOOL value{};
        ctx->GetPredication(&pred,&value);
        if(pred)return false;
        if(queue_.Get()!=ctx || w!=width_ || h!=height_) {
            slots_={};held_=0;
            queue_=ctx;width_=w;height_=h;
        }
        const uint64_t size=4ull*w*h;
        const unsigned first=type==World?0:worldCount+2*(type-1);
        Place* chosen=nullptr;
        for(unsigned i=first;i<first+(type==World?worldCount:2u);++i) {
            auto& s=slots_[i];
            if(!s.picture) {if(!chosen)chosen=&s;continue;}
            if(s.free()) {chosen=&s;break;}
            ++shadeStats.busy;
        }
        if(!chosen)return false;
        const bool reuse=bool(chosen->picture);
        Ptr<ID3D11Texture2D> image=chosen->picture;
        if(!reuse) {
            if(held_+size>limit)return false;
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.Format=type==World?DXGI_FORMAT_R8G8B8A8_TYPELESS:
                     type==Layer?DXGI_FORMAT_R8G8B8A8_UNORM:DXGI_FORMAT_R32_FLOAT;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
            if(FAILED(device->CreateTexture2D(&d,nullptr,&image)))return false;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC sr{};
        sr.Format=type==Depth?DXGI_FORMAT_R32_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;
        sr.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;sr.Texture2D.MipLevels=1;
        D3D11_UNORDERED_ACCESS_VIEW_DESC ua{};
        ua.Format=sr.Format;ua.ViewDimension=D3D11_UAV_DIMENSION_TEXTURE2D;
        Ptr<ID3D11ShaderResourceView> in;
        Ptr<ID3D11UnorderedAccessView> out;
        Ptr<Ticket> ticket;
        ticket.Attach(new(std::nothrow) Ticket);
        if(!ticket || FAILED(device->CreateShaderResourceView(image.Get(),&sr,&in)) ||
           FAILED(device->CreateUnorderedAccessView(image.Get(),&ua,&out)) ||
           FAILED(in->SetPrivateDataInterface(stamp,ticket.Get())) ||
           FAILED(out->SetPrivateDataInterface(stamp,ticket.Get())) || ticket.Get()->owners.load()!=3)return false;
        chosen->picture=std::move(image);chosen->ticket=std::move(ticket);
        read=std::move(in);write=std::move(out);
        if(reuse) {++shadeStats.hits;shadeStats.bytes+=size;}
        else {++shadeStats.made;held_+=size;}
        return true;
    }
public:
    enum Type : unsigned {World,Layer,Depth};
    static constexpr uint64_t limit=192ull<<20;
    ShadePool()=default;
    ShadePool(const ShadePool&)=delete;
    ShadePool& operator=(const ShadePool&)=delete;
    ShadePool(ShadePool&&)=default;
    ShadePool& operator=(ShadePool&&)=default;
    bool acquire(ID3D11DeviceContext* ctx,ID3D11Device* device,UINT w,UINT h,unsigned type,
                 Ptr<ID3D11ShaderResourceView>& read,Ptr<ID3D11UnorderedAccessView>& write) noexcept {
        if(!shadeStats.enabled.load(std::memory_order_relaxed))return false;
        ++shadeStats.requests;
        if(issue(ctx,device,w,h,type,read,write))return true;
        ++shadeStats.fallback;
        return false;
    }
    // The one new view made outside the pool. Include the same lifetime
    // ticket, or permanently forget this slot. Never discard the view.
    void alias(ID3D11Texture2D* image,ID3D11ShaderResourceView* decoded) noexcept {
        if(!queue_ || !image || !decoded)return;
        Ptr<IUnknown> key;
        if(FAILED(image->QueryInterface(IID_PPV_ARGS(&key)))){slots_={};held_=0;return;}
        for(auto& s:slots_)if(s.picture) {
            Ptr<IUnknown> id;
            if(FAILED(s.picture.As(&id)) || (key.Get()==id.Get() &&
               FAILED(decoded->SetPrivateDataInterface(stamp,s.ticket.Get())))) {
                s={};held_-=4ull*width_*height_;
            }
        }
    }
};
} // namespace vr::audit
