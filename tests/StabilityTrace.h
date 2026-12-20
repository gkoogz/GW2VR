#pragma once
// Optional simulator-only high-cadence image witness. A sparse set of
// screenshots hides corrections that last just one or two display periods.
// Reduce the finished private eye on the GPU. Never wait for a busy slot
// during the motion sweep, never sample a desktop window or a game device.
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <vector>
#include <cstdio>
#include <cstdint>
#include <string>
#include <emmintrin.h>

namespace vr::audit {
class StabilityTrace {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11Texture2D> image_;
    Ptr<ID3D11ShaderResourceView> view_;
    struct Row {
        Ptr<ID3D11Texture2D> copy;
        uint32_t pair{},eye{},scene{};
    };
    std::array<Row,12> ring_;
    unsigned written_{},read_{},skipped_{};
    unsigned width_{},height_{};
    std::vector<uint8_t> data_;
    FILE* out_{};
    bool error_{};
    static constexpr unsigned cap=2400;

    bool init(ID3D11Texture2D* eye,D3D11_TEXTURE2D_DESC d,const std::string& path) {
        if(d.Width<128 || d.Height<128 || d.Width>3072 || d.Height>3072 ||
           d.SampleDesc.Count!=1 || d.ArraySize!=1 ||
           (d.Format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB && d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB))
            return false;
        Ptr<ID3D11Device> dev;
        eye->GetDevice(&dev);
        d.Usage=D3D11_USAGE_DEFAULT;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        d.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;d.CPUAccessFlags=0;d.MipLevels=3;
        if(FAILED(dev->CreateTexture2D(&d,nullptr,&image_)) ||
           FAILED(dev->CreateShaderResourceView(image_.Get(),nullptr,&view_))) return false;
        d.Width/=4;d.Height/=4;d.MipLevels=1;
        width_=d.Width;height_=d.Height;
        d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        d.BindFlags=d.MiscFlags=0;
        for(auto& r:ring_) if(FAILED(dev->CreateTexture2D(&d,nullptr,&r.copy))) return false;
        data_.resize(size_t(width_)*height_);
        if(fopen_s(&out_,(path+"steady.bin").c_str(),"wb") || !out_) return false;
        uint32_t header[]={0x31525647u,width_,height_,0};
        return std::fwrite(header,sizeof header,1,out_)==1;
    }
    // Green is in byte one of both supported swapchain formats. Leave
    // the image in display space. It is for optical flow, not grading.
    void unpack(const D3D11_MAPPED_SUBRESOURCE& m) noexcept {
        const auto mask=_mm_set1_epi32(255);
        for(unsigned y=0;y<height_;++y) {
            const auto* src=static_cast<const uint8_t*>(m.pData)+size_t(y)*m.RowPitch;
            auto* dst=data_.data()+size_t(y)*width_;
            unsigned x=0;
            for(;x+16<=width_;x+=16) {
                const auto green=[&](unsigned dx) {
                    const auto v=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src+4*(x+dx)));
                    return _mm_and_si128(_mm_srli_epi32(v,8),mask);
                };
                const auto a=_mm_packs_epi32(green(0),green(4));
                const auto b=_mm_packs_epi32(green(8),green(12));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(dst+x),_mm_packus_epi16(a,b));
            }
            for(;x<width_;++x) dst[x]=src[4*x+1];
        }
    }
    bool drain(ID3D11DeviceContext* ctx,bool finish) noexcept {
        while(read_<written_) {
            auto& r=ring_[read_%ring_.size()];
            D3D11_MAPPED_SUBRESOURCE m{};
            const auto hr=ctx->Map(r.copy.Get(),0,D3D11_MAP_READ,finish?0:D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
            if(!finish && hr==DXGI_ERROR_WAS_STILL_DRAWING) break;
            if(FAILED(hr)) return false;
            unpack(m);ctx->Unmap(r.copy.Get(),0);
            const uint32_t record[]={r.pair,r.eye,r.scene};
            if(std::fwrite(record,sizeof record,1,out_)!=1 ||
               std::fwrite(data_.data(),data_.size(),1,out_)!=1) return false;
            ++read_;
        }
        return true;
    }
public:
    StabilityTrace()=default;
    StabilityTrace(const StabilityTrace&)=delete;
    StabilityTrace& operator=(const StabilityTrace&)=delete;
    ~StabilityTrace(){if(out_) std::fclose(out_);}
    void sample(ID3D11DeviceContext* ctx,ID3D11View* target,unsigned pair,unsigned eye,
                unsigned sequence,const std::string& path) noexcept {
        if(error_ || !target) return;
        if(written_>=cap) {++skipped_;return;}
        try {
            Ptr<ID3D11Resource> res;
            Ptr<ID3D11Texture2D> tex;
            target->GetResource(&res);
            if(!res || FAILED(res.As(&tex))) {error_=true;return;}
            D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
            if(!out_ && !init(tex.Get(),d,path)) {error_=true;return;}
            D3D11_TEXTURE2D_DESC actual{};image_->GetDesc(&actual);
            if(d.Width!=actual.Width || d.Height!=actual.Height || d.Format!=actual.Format ||
               !drain(ctx,false)) {error_=true;return;}
            if(written_-read_>=ring_.size()) {++skipped_;return;}
            auto& r=ring_[written_%ring_.size()];
            r.pair=pair;r.eye=eye;r.scene=sequence;
            ctx->CopySubresourceRegion(image_.Get(),0,0,0,0,tex.Get(),0,nullptr);
            ctx->GenerateMips(view_.Get());
            ctx->CopySubresourceRegion(r.copy.Get(),0,0,0,0,image_.Get(),2,nullptr);
            ++written_;
        } catch(...) {error_=true;}
    }
    bool finish(ID3D11DeviceContext* ctx) noexcept {
        bool ok=out_ && !error_ && drain(ctx,true) && std::fseek(out_,12,SEEK_SET)==0 &&
                std::fwrite(&skipped_,4,1,out_)==1 && read_==written_ && written_>0;
        if(out_ && std::fclose(out_)) ok=false;
        out_=nullptr;
        image_.Reset();view_.Reset();
        for(auto& slot:ring_) slot.copy.Reset();
        written_=read_=skipped_=0;error_=false;
        return ok;
    }
};
} // namespace vr::audit
