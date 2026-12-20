#pragma once
#ifdef GW2VR_FRAME_AUDIT
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <cstdio>

namespace vr {
// Test-only. Identify when the game's scene colour changes between transparent
// draws. Hash the same scanlines in both textures. Never write pixels, device
// pointers, program identifiers or shader code to the journal.
class SurfaceLineage {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    static constexpr unsigned lines=8, capacity=256, block=lines*2;
    struct Event {
        unsigned ordinal{}, elements{}, sample{}, resource{};
    };
    std::array<Event,capacity> events_{};
    Ptr<ID3D11Texture2D> rows_;
    Ptr<ID3D11Resource> last_;
    unsigned seq_{}, count_{}, width_{}, height_{}, version_{};
    bool active_{};
    static bool color(DXGI_FORMAT f) {
        return f==DXGI_FORMAT_B8G8R8A8_TYPELESS || f==DXGI_FORMAT_B8G8R8A8_UNORM ||
               f==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    }
    static uint64_t checksum(const D3D11_MAPPED_SUBRESOURCE& m,unsigned row,unsigned width) {
        uint64_t value=14695981039346656037ull;
        for(unsigned k=0;k<lines;++k) {
            auto* p=reinterpret_cast<const unsigned char*>(m.pData)+size_t(row+k)*m.RowPitch;
            for(unsigned x=0;x<width*4;x+=4)
                for(unsigned c=0;c<3;++c) value=(value^p[x+c])*1099511628211ull;
        }
        return value;
    }
    void collect(ID3D11DeviceContext* ctx,ID3D11Texture2D* input,unsigned offset) {
        for(unsigned k=0;k<lines;++k) {
            unsigned y=height_*(2*k+1)/(2*lines);
            D3D11_BOX box{0,y,0,width_,y+1,1};
            ctx->CopySubresourceRegion(rows_.Get(),0,0,count_*block+offset+k,0,input,0,&box);
        }
    }
public:
    void reset() {
        active_=false;count_=version_=0;
        last_.Reset();rows_.Reset();
    }
    void record(ID3D11DeviceContext* ctx,ID3D11Texture2D* target,unsigned sequence,
                unsigned ordinal,unsigned elements,bool sample) {
        // Two bounded probes in a warmed-up capture. Ignore other frames.
        if(sequence!=55 && sequence!=181) return;
        if(!active_ || sequence!=seq_) {
            reset();seq_=sequence;active_=true;
            if(GetFileAttributesA(GW2VR_AUDIT_DIR "background-trace")==INVALID_FILE_ATTRIBUTES) return;
            D3D11_TEXTURE2D_DESC d{};target->GetDesc(&d);
            if(!color(d.Format) || d.Width>4096 || d.Height>4096 || d.SampleDesc.Count!=1 ||
               d.ArraySize!=1 || d.MipLevels!=1) return;
            width_=d.Width;height_=d.Height;
            d.Height=block*capacity;d.Usage=D3D11_USAGE_STAGING;
            d.BindFlags=d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            Ptr<ID3D11Device> dev;ctx->GetDevice(&dev);
            if(FAILED(dev->CreateTexture2D(&d,nullptr,&rows_))) return;
        }
        if(!rows_ || count_==capacity) return;
        D3D11_TEXTURE2D_DESC d{};target->GetDesc(&d);
        if(d.Width!=width_ || d.Height!=height_ || !color(d.Format) || d.ArraySize!=1 ||
           d.MipLevels!=1 || d.SampleDesc.Count!=1) return;
        auto& event=events_[count_];
        event={ordinal,elements,sample?1u:0u,0u};
        collect(ctx,target,0);
        Ptr<ID3D11ShaderResourceView> srv;
        ctx->PSGetShaderResources(14,1,&srv);
        if(srv) {
            Ptr<ID3D11Resource> r;srv->GetResource(&r);
            Ptr<ID3D11Texture2D> source;
            if(r && SUCCEEDED(r.As(&source))) {
                source->GetDesc(&d);
                if(color(d.Format) && d.Width==width_ && d.Height==height_ && d.ArraySize==1 &&
                   d.MipLevels==1 && d.SampleDesc.Count==1) {
                    if(last_!=r) {last_=r;++version_;}
                    event.resource=version_;
                    collect(ctx,source.Get(),lines);
                }
            }
        }
        ++count_;
    }
    void finish(ID3D11DeviceContext* ctx,unsigned sequence) {
        if(!rows_ || !count_ || sequence!=seq_) return;
        D3D11_MAPPED_SUBRESOURCE m{};
        if(SUCCEEDED(ctx->Map(rows_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m))) {
            FILE* f=nullptr;
            if(!fopen_s(&f,GW2VR_AUDIT_DIR "background.tsv","a") && f) {
                for(unsigned i=0;i<count_;++i) {
                    const auto& e=events_[i];
                    std::fprintf(f,"%u %u %u %u %u %016llx %016llx\n",seq_,e.ordinal,e.elements,
                        e.sample,e.resource,static_cast<unsigned long long>(checksum(m,i*block,width_)),
                        static_cast<unsigned long long>(e.resource?checksum(m,i*block+lines,width_):0));
                }
                std::fclose(f);
            }
            ctx->Unmap(rows_.Get(),0);
        }
        reset();
    }
};
}
#endif
