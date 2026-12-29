#pragma once
// Attribute on-screen scenery to the game's actual opaque draw calls.
// Only enabled by a separate marker in the guarded simulator. Read back a
// single scanline through the top of the world image once. No pixel values,
// shader bytes, process addresses or desktop UI leave this probe.
#if !defined(GW2VR_MOTION_AUDIT) || !defined(GW2VR_CAPTURE_ROOT)
#error "Motion host only"
#endif
#include "WorldLedger.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <wrl/client.h>
#include <d3d11.h>
namespace vr::audit::motion {
class Coverage {
    static constexpr unsigned rows=3072,bins=16;
    struct Draw {
        ledger::Counters receipt;
        ledger::Route route{};
        unsigned copies{},cost{},spent{},bytes{},calls{},test{},accepted{};
        unsigned count{},vs{},ps{},layout{},stride{},instances{},flags{},touched[bins]{};
    };
    template<class T>using Ptr=Microsoft::WRL::ComPtr<T>;
    std::array<Draw,rows> draws_{};
    unsigned id_{},width_{},row_{},used_{},wait_{},programs_{},pending_{};
    // The lookup table lives only for this one frame.
    std::array<const void*,rows> keys_{};
    unsigned key(const void* object) noexcept {
        if(!object)return 0;
        for(unsigned i=0;i<programs_;++i)if(keys_[i]==object)return i+1;
        if(programs_>=keys_.size())return 0;
        keys_[programs_++]=object;
        return programs_;
    }
    Ptr<ID3D11Texture2D> source_,changes_;
    void sample(ID3D11DeviceContext* c,unsigned scan) noexcept {
        const D3D11_BOX crop{0,row_,0,width_,row_+1,1};
        c->CopySubresourceRegion(changes_.Get(),0,0,scan,0,source_.Get(),0,&crop);
    }
    void save() const noexcept {
        char path[MAX_PATH]{};FILE* out=nullptr;
        if(sprintf_s(path,GW2VR_AUDIT_DIR "coverage-%02u.tsv",id_)<0 ||
           fopen_s(&out,path,"wx") || !out)return;
        std::fprintf(out,"draw n vertex pixel layout stride instances flags route resolved material prepared left right both");
        for(unsigned k=0;k<bins;++k)std::fprintf(out," bin%u",k);
        std::fprintf(out," copies cost spent bytes calls test accepted");
        for(unsigned i=0;i<used_;++i) {
            const auto& r=draws_[i];
            std::fprintf(out,"\n%u %u %u %u %u %u %u %u %u",i,r.count,r.vs,r.ps,r.layout,r.stride,r.instances,r.flags,unsigned(r.route));
            for(unsigned k=0;k<=ledger::Both;++k)std::fprintf(out," %u",r.receipt.counts[k].load());
            for(auto n:r.touched)std::fprintf(out," %u",n);
            std::fprintf(out," %u %u %u %u %u %u %u",r.copies,r.cost,r.spent,r.bytes,r.calls,r.test,r.accepted);
        }
        std::fputc('\n',out);std::fclose(out);
    }
public:

    static inline std::atomic<unsigned> reused{},eligible{},saved{};
    static inline std::atomic<unsigned> request{};
    void consent(UINT copies,uint64_t cost,UINT spent,size_t bytes,size_t queued,unsigned pass,bool valid) noexcept {
        if(!used_ || !ledger::current.counters || ledger::current.counters!=&draws_[used_-1].receipt)return;
        auto& r=draws_[used_-1];
        if(r.test && pass>r.test)return;
        r.copies=copies;r.cost=UINT(std::min<uint64_t>(cost,UINT_MAX));r.spent=spent;
        r.bytes=UINT(bytes);r.calls=UINT(queued);r.test=pass;r.accepted=valid;
    }
    bool start(ID3D11DeviceContext* c,UINT n,UINT w,UINT h,bool indexed,bool instanced) noexcept {
        if(wait_ || used_>=rows || ledger::current.counters || w<128 || w>4096 || !h || (!id_ && !pending_))return false;
        Ptr<ID3D11RenderTargetView> target;Ptr<ID3D11DepthStencilView> depth;
        c->OMGetRenderTargets(1,&target,&depth);
        if(!target || !depth)return false;
        Ptr<ID3D11Resource> resource;
        target->GetResource(&resource);
        Ptr<ID3D11Texture2D> texture;
        {
            D3D11_TEXTURE2D_DESC desc{};
            if(FAILED(resource.As(&texture)))return false;
            texture->GetDesc(&desc);
            if(desc.Width!=w || desc.Height!=h || desc.MipLevels!=1 || desc.ArraySize!=1 || desc.SampleDesc.Count!=1 ||
               (desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB &&
                desc.Format!=DXGI_FORMAT_B8G8R8A8_TYPELESS))return false;
        }
        if(!id_) {
            id_=pending_;
            D3D11_TEXTURE2D_DESC desc{};
            texture->GetDesc(&desc);
            Ptr<ID3D11Device> d;c->GetDevice(&d);
            desc.Height=2*rows;desc.Format=DXGI_FORMAT_B8G8R8A8_TYPELESS;desc.BindFlags=desc.MiscFlags=0;
            desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(FAILED(d->CreateTexture2D(&desc,nullptr,&changes_))) {wait_=1;return false;}
            width_=w;row_=h/12;
        }
        if(w!=width_ || h<=row_)return false;
        source_=texture;sample(c,2*used_);
        auto& r=draws_[used_++];
        r.count=n;
        Ptr<ID3D11VertexShader> vs;Ptr<ID3D11PixelShader> ps;Ptr<ID3D11InputLayout> input;
        c->VSGetShader(&vs,nullptr,nullptr);c->PSGetShader(&ps,nullptr,nullptr);c->IAGetInputLayout(&input);
        r.vs=key(vs.Get());r.ps=key(ps.Get());r.layout=key(input.Get());
        Ptr<ID3D11Buffer> a,b;UINT offset{};
        c->IAGetVertexBuffers(0,1,&a,&r.stride,&offset);
        c->IAGetVertexBuffers(1,1,&b,&r.instances,&offset);
        D3D11_PRIMITIVE_TOPOLOGY topology{};c->IAGetPrimitiveTopology(&topology);
        r.flags=unsigned(indexed)+2*unsigned(instanced)+4*unsigned(topology);
        ledger::current={&r.receipt};ledger::drawRoute=ledger::State;
        return true;
    }
    void submitted(ID3D11DeviceContext* c) noexcept {
        draws_[used_-1].route=ledger::drawRoute;
        ledger::current={};ledger::drawRoute=ledger::State;
        sample(c,2*used_-1);source_.Reset();
    }
    void post(ID3D11DeviceContext* c) noexcept {
        if(!id_) {if(!pending_)pending_=request.exchange(0);return;}
        if(wait_) {if(wait_<=40 && ++wait_==41)save();return;}
        wait_=1;
        source_.Reset();keys_.fill(nullptr);
        D3D11_MAPPED_SUBRESOURCE data{};
        if(changes_ && SUCCEEDED(c->Map(changes_.Get(),0,D3D11_MAP_READ,0,&data))) {
            const auto* prev=static_cast<const unsigned char*>(data.pData);
            for(unsigned i=0;i<used_;++i) {
                const auto* now=prev+data.RowPitch;
                for(unsigned j=0;j<width_;++j)
                    if(std::memcmp(now+4*j,prev+4*j,3))++draws_[i].touched[j*bins/width_];
                prev=now+data.RowPitch;
            }
            c->Unmap(changes_.Get(),0);
        }
        changes_.Reset();
    }
};
class CoverageSeries {
    std::array<Coverage,6> trace_{};
    unsigned active_{};
public:
    Coverage& current() noexcept {return trace_[active_];}
    void post(ID3D11DeviceContext* context) noexcept {
        const unsigned take=Coverage::request.load();
        if(take && take<=trace_.size()) active_=take-1;
        current().post(context);
    }
};
inline CoverageSeries coverageSeries;
} // namespace vr::audit::motion
