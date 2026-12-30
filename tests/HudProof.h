#pragma once
#ifndef GW2VR_TEST_HUD_BLANK
#error "Same-frame comparison is confined to the timing host and fixture"
#endif
#include "HudBlankTrial.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <cstring>
#include <new>

namespace vr::audit {
// Only the game thread touches these objects. Never store an incoming
// texture, view, context or callback pointer, even as a weak reference.
struct HudProofGpu {
    using Context=ID3D11DeviceContext;
    using Device=ID3D11Device;
    using Texture=ID3D11Texture2D;
    using Run=HudProofRun;
    template<class T>using Ptr=Microsoft::WRL::ComPtr<T>;
    static constexpr unsigned depth=8;
    static constexpr uint64_t budget=160ull*1024*1024;
    using Record=std::array<UINT,14>;
    static_assert(sizeof(Record)==56);
    struct Plane {
        Ptr<Texture> tex;
        Ptr<ID3D11ShaderResourceView> bits,prior;
        Ptr<ID3D11UnorderedAccessView> out;
        bool make(Device* d,UINT w,UINT h,DXGI_FORMAT raw,DXGI_FORMAT bitsFormat,
                  DXGI_FORMAT write=DXGI_FORMAT_UNKNOWN,bool history=false) noexcept {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=w;desc.Height=h;desc.Format=raw;
            desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
            desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            if(write!=DXGI_FORMAT_UNKNOWN)desc.BindFlags|=D3D11_BIND_UNORDERED_ACCESS;
            D3D11_SHADER_RESOURCE_VIEW_DESC read{};
            read.Format=bitsFormat;read.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
            read.Texture2D.MipLevels=1;
            if(FAILED(d->CreateTexture2D(&desc,nullptr,&tex)) ||
               FAILED(d->CreateShaderResourceView(tex.Get(),&read,&bits)))return false;
            if(write==DXGI_FORMAT_UNKNOWN)return true;
            D3D11_UNORDERED_ACCESS_VIEW_DESC target{};
            target.Format=write;target.ViewDimension=D3D11_UAV_DIMENSION_TEXTURE2D;
            if(FAILED(d->CreateUnorderedAccessView(tex.Get(),&target,&out)))return false;
            read.Format=write;
            return !history || SUCCEEDED(d->CreateShaderResourceView(tex.Get(),&read,&prior));
        }
    };
    struct Ticket {
        Ptr<ID3D11Buffer> read;
        Ptr<ID3D11Query> event;
        UINT flags{};
        bool prior{},marked{};
    };
    std::shared_ptr<Run> run;
    Plane stockInk,stockCells,stockProof,ink,cells,proof[2],marks;
    bool marked{};
    Ptr<ID3D11Buffer> numbers;
    Ptr<ID3D11UnorderedAccessView> sums;
    Ptr<ID3D11ComputeShader> compare;
    std::array<Ticket,depth> tickets{};
    unsigned head{},pending{};
    uint64_t generation{};
    UINT w{},h{},gw{},gh{},inkCount{},cellCount{};
    bool setup(Device* d,UINT width,UINT height,Texture* a,Texture* b,Texture* p,
               const void* code,size_t length) noexcept {
        if(!d || !a || !b || !p || !code || !length || width<64 || height<64 ||
           width>8192 || height>8192 || uint64_t(width)*height>12*1024*1024)return false;
        w=width;h=height;gw=(w+3)/4;gh=(h+3)/4;
        D3D11_TEXTURE2D_DESC color{},grid{},memory{};
        a->GetDesc(&color);b->GetDesc(&grid);p->GetDesc(&memory);
        auto plain=[](const D3D11_TEXTURE2D_DESC& x) {
            return x.MipLevels==1 && x.ArraySize==1 && x.SampleDesc.Count==1 && !x.SampleDesc.Quality;
        };
        if(!plain(color) || !plain(grid) || !plain(memory) ||
           color.Format!=DXGI_FORMAT_R8G8B8A8_UNORM || color.Width!=w || color.Height<h ||
           grid.Format!=DXGI_FORMAT_R32_UINT || grid.Width!=gw ||
           (grid.Height!=gh && grid.Height!=2*gh) ||
           memory.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT || memory.Width!=3*gw || memory.Height!=gh)
            return false;
        inkCount=w*color.Height;
        cellCount=gw*grid.Height;
        const uint64_t bytes=8ull*inkCount+12ull*cellCount+24ull*memory.Width*gh+
                             (depth+1)*sizeof(Record);
        if(bytes>budget)return false;
        // Stock has ordinary typed, UAV-only color and cell allocations.
        // Copy their stored bits into private SRVs in the same format family.
        // Trial ink and proof have typed writes and integer reads.
        constexpr auto rgb=DXGI_FORMAT_R8G8B8A8_UINT;
        constexpr auto gridBits=DXGI_FORMAT_R32_UINT;
        constexpr auto halfBits=DXGI_FORMAT_R16G16B16A16_UINT;
        if(!stockInk.make(d,w,color.Height,rgb,rgb) ||
           !ink.make(d,w,color.Height,DXGI_FORMAT_R8G8B8A8_TYPELESS,rgb,color.Format) ||
           !stockCells.make(d,gw,grid.Height,gridBits,gridBits) ||
           !cells.make(d,gw,grid.Height,gridBits,gridBits,gridBits) ||
           !marks.make(d,gw,grid.Height,gridBits,gridBits,gridBits) ||
           !stockProof.make(d,3*gw,gh,halfBits,halfBits))return false;
        for(auto& m:proof)
            if(!m.make(d,3*gw,gh,DXGI_FORMAT_R16G16B16A16_TYPELESS,halfBits,memory.Format,true))
                return false;

        D3D11_BUFFER_DESC buf{};
        buf.ByteWidth=sizeof(Record);buf.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        D3D11_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;uav.Format=DXGI_FORMAT_R32_UINT;
        uav.Buffer.NumElements=UINT(Record{}.size());
        if(FAILED(d->CreateComputeShader(code,length,nullptr,&compare)) ||
           FAILED(d->CreateBuffer(&buf,nullptr,&numbers)) ||
           FAILED(d->CreateUnorderedAccessView(numbers.Get(),&uav,&sums)))return false;
        buf.BindFlags=0;buf.CPUAccessFlags=D3D11_CPU_ACCESS_READ;buf.Usage=D3D11_USAGE_STAGING;
        const D3D11_QUERY_DESC query{D3D11_QUERY_EVENT,0};
        for(auto& t:tickets) {
            if(FAILED(d->CreateBuffer(&buf,nullptr,&t.read)) ||
               FAILED(d->CreateQuery(&query,&t.event)))return false;
        }
        return true;
    }

    // The current stock dispatch has already populated its own outputs.
    // Keep t0..9, s0, b0..1 unchanged. Only the proof input at t10 varies.
    void initialize(Context* c,Plane& metadata,UINT side) noexcept {
        const float zero[4]{};
        c->ClearUnorderedAccessViewFloat(ink.out.Get(),zero);
        // Cells and proof sums must be written even on a blank block. A
        // clear to the normal value would hide a missing shader store.
        const UINT poison[4]{0xdeadbeefu};
        const float active[4]{0,0,0,2};
        c->ClearUnorderedAccessViewUint(metadata.out.Get(),poison);
        c->ClearUnorderedAccessViewFloat(proof[side].out.Get(),active);
    }
    void trial(Context* c,ID3D11ComputeShader* blank,UINT side,bool history,
               ID3D11ComputeShader* witness=nullptr) noexcept {
        auto* prev=history?proof[side^1].prior.Get():nullptr;
        c->CSSetShaderResources(10,1,&prev);
        const auto draw=[&](ID3D11ComputeShader* shader,Plane& metadata) {
            initialize(c,metadata,side);
            ID3D11UnorderedAccessView* out[]{ink.out.Get(),metadata.out.Get(),proof[side].out.Get()};
            c->CSSetShader(shader,nullptr,0);
            c->CSSetUnorderedAccessViews(0,3,out,nullptr);
            c->Dispatch((w+63)/64,(h+63)/64,1);
        };
        // The witness sees the same read-only inputs, including t10.
        // Overwrite all scratch before the actual candidate executes.
        marked=witness!=nullptr;
        if(marked)draw(witness,marks);
        draw(blank,cells);
    }
    static void unbind(Context* c) noexcept {
        ID3D11ShaderResourceView* in[11]{};
        ID3D11UnorderedAccessView* out[3]{};
        c->CSSetShaderResources(0,11,in);
        c->CSSetUnorderedAccessViews(0,3,out,nullptr);
    }
    // Called inside ComputeBindings. Preserve only counts, never pixels.
    void issue(Context* c,Texture* a,Texture* b,Texture* p,UINT side,UINT flags,bool history) noexcept {
        unbind(c);
        c->CopyResource(stockInk.tex.Get(),a);
        c->CopyResource(stockCells.tex.Get(),b);
        c->CopyResource(stockProof.tex.Get(),p);
        const UINT zero[4]{};
        c->ClearUnorderedAccessViewUint(sums.Get(),zero);
        ID3D11ShaderResourceView* in[]{stockInk.bits.Get(),ink.bits.Get(),
            stockCells.bits.Get(),cells.bits.Get(),stockProof.bits.Get(),proof[side].bits.Get(),
            marked?marks.bits.Get():nullptr};
        c->CSSetShader(compare.Get(),nullptr,0);
        c->CSSetShaderResources(0,7,in);
        c->CSSetUnorderedAccessViews(0,1,sums.GetAddressOf(),nullptr);
        c->Dispatch((gw+7)/8,(gh+7)/8,1);
        unbind(c);
        auto& job=tickets[(head+pending)%depth];
        job.flags=flags;job.prior=history;job.marked=marked;
        marked=false;
        c->CopyResource(job.read.Get(),numbers.Get());
        c->End(job.event.Get());
        ++pending;
        ++run->issued;
    }
    bool poll(Context* c) noexcept {
        // FIFO, at most eight fixed-size results, never flush or wait.
        while(pending) {
            auto& job=tickets[head];
            BOOL ready=FALSE;
            HRESULT hr=c->GetData(job.event.Get(),&ready,sizeof(ready),D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if(hr==S_FALSE || (hr==S_OK && !ready))return true;
            if(hr!=S_OK)return false;
            D3D11_MAPPED_SUBRESOURCE mapped{};
            hr=c->Map(job.read.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
            if(hr==DXGI_ERROR_WAS_STILL_DRAWING)return true;
            if(hr!=S_OK)return false;
            Record data{};
            if(mapped.pData)std::memcpy(data.data(),mapped.pData,sizeof(data));
            c->Unmap(job.read.Get(),0);
            // A lost dispatch, a partial dispatch or an unbound comparator
            // cannot be interpreted as zero disagreements.
            if(data[4]!=inkCount || data[5]!=cellCount || data[7]!=gw*gh ||
               data[3]>data[7] || data[6]!=data[7]+2*data[3] ||
               data[0]>data[4] || data[1]>data[5] || data[2]>data[6] ||
               data[8]>inkCount || data[9]>(job.marked?gw*gh:0u) ||
               data[10]>(job.marked?gw*gh:0u) || data[11]>gw*gh || data[12]>gw*gh || data[13]>gw*gh)return false;
            Run::Totals t{};
            t[Run::InkBad]=data[0];t[Run::CellBad]=data[1];t[Run::ProofBad]=data[2];
            t[Run::Scaled]=(job.flags&1)==0;
            t[Run::Mask]=(job.flags&2)!=0;
            t[Run::Windows]=(job.flags&4)!=0;
            t[Run::Names]=(job.flags&8)!=0;
            t[Run::Resume]=(job.flags&16)!=0;
            t[Run::Compass]=(job.flags&32)!=0;
            t[Run::Letters]=(job.flags>>8)!=0;
            t[Run::History]=job.prior;
            t[Run::InkNonzero]=data[8];
            t[Run::Witness]=job.marked;
            t[Run::Skipped]=data[9];
            t[Run::Contradictions]=data[10];
            t[Run::WindowCells]=data[11];t[Run::NameCells]=data[12];t[Run::VeilCells]=data[13];
            t[Run::Active]=data[3];
            t[Run::InkSeen]=data[4];t[Run::CellsSeen]=data[5];t[Run::ProofSeen]=data[6];
            run->complete(t);
            head=(head+1)%depth;--pending;
        }
        return true;
    }
};

// One proof burst per take. The proof starts with no previous frame on
// either path, and never crosses a size, generation, device or take change.
struct HudProof {
    using Gpu=HudProofGpu;
    using Run=HudProofRun;
    std::unique_ptr<Gpu> pool;
    Gpu* prepare(const std::shared_ptr<Run>& run,Gpu::Device* d,Gpu::Context* ctx,
                 uint64_t generation,UINT w,UINT h,Gpu::Texture* color,Gpu::Texture* cells,
                 Gpu::Texture* proof,ID3D11ComputeShader* blank,const void* code,size_t size) noexcept {
        if(pool && pool->run!=run)pool.reset();
        if(!run)return nullptr;
        const auto abort=[&](unsigned why)->Gpu* {
            run->reject(why);
            pool.reset();
            return nullptr;
        };
        if(run->failed.load()) {pool.reset();return nullptr;}
        if(pool) {
            if(pool->generation!=generation || pool->w!=w || pool->h!=h)return abort(Run::Invalid);
            if(!pool->poll(ctx))return abort(Run::Read);
        }
        const auto count=run->issued.load();
        if(count>=Run::limit) {
            if(pool && !pool->pending)pool.reset();
            return nullptr;
        }
        if(!run->collect.load())return nullptr;
        if(!blank)return abort(Run::Setup);
        if(!pool) {
            // A lost HudExtract (including a context reset) must never
            // restart at frame zero and validate only the new suffix.
            if(count || run->claimed.exchange(true))return abort(Run::Invalid);
            pool.reset(new(std::nothrow) Gpu);
            if(!pool || !pool->setup(d,w,h,color,cells,proof,code,size))return abort(Run::Setup);
            pool->run=run;
            pool->generation=generation;
            run->width=w;run->height=h;
        }
        if(pool->pending>=Gpu::depth)return abort(Run::Full);
        return pool.get();
    }
};
} // namespace vr::audit
