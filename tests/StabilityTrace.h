#pragma once
#include "CaptureStorage.h"
// Optional simulator-only high-cadence image witness. A sparse set of
// screenshots hides corrections that last just one or two display periods.
// Reduce the finished private eye on the GPU. Never wait for a busy slot
// during the motion sweep, never sample a desktop window or a game device.
#include <d3d11.h>
#include <d3dcompiler.h>
#include <cstring>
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
    std::vector<Row> ring_;
    unsigned written_{},read_{},skipped_{};
    unsigned width_{},height_{};
    std::vector<uint8_t> data_;
    FILE* out_{};
    bool error_{},depth_{},passes_{};

    bool init(ID3D11Texture2D* eye,D3D11_TEXTURE2D_DESC d,const std::string& path) {
        if(!d.Width || !d.Height || d.Width>3072 || d.Height>3072 ||
           d.SampleDesc.Count!=1 || d.ArraySize!=1 ||
           (depth_ ? d.Format!=(passes_?DXGI_FORMAT_R32_UINT:DXGI_FORMAT_R32_FLOAT) :
            d.Width<128 || d.Height<128 ||
            (d.Format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB && d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)))
            return false;
        Ptr<ID3D11Device> dev;
        eye->GetDevice(&dev);
        if(!depth_) {
            d.Usage=D3D11_USAGE_DEFAULT;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
            d.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;d.CPUAccessFlags=0;d.MipLevels=3;
            if(FAILED(dev->CreateTexture2D(&d,nullptr,&image_)) ||
               FAILED(dev->CreateShaderResourceView(image_.Get(),nullptr,&view_))) return false;
            d.Width/=4;d.Height/=4;
        }
        d.MipLevels=1;
        width_=d.Width;height_=d.Height;
        d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        d.BindFlags=d.MiscFlags=0;
        // At eight pass samples per eye a 12-slot ring loses part of
        // every second view, even when the GPU is only one pair behind.
        // Allow four complete sets for the small pass tiles only. Keep
        // the original bound on larger images and on total file output.
        ring_.resize(passes_ && width_==192 && height_==192 ? 32 : 12);
        for(auto& r:ring_) if(FAILED(dev->CreateTexture2D(&d,nullptr,&r.copy))) return false;
        data_.resize(size_t(width_)*height_*(depth_?4:1));
        if(!storage::reserve(4096) ||
           fopen_s(&out_,(path+(passes_?"passes.bin":depth_?"surface.bin":"steady.bin")).c_str(),"wb") || !out_) return false;
        uint32_t header[]={passes_?0x31505647u:depth_?0x31534647u:0x31525647u,width_,height_,0};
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
            if(depth_) {
                for(unsigned y=0;y<height_;++y)
                    std::memcpy(data_.data()+size_t(y)*width_*4,
                                static_cast<const uint8_t*>(m.pData)+size_t(y)*m.RowPitch,width_*4);
            } else unpack(m);
            ctx->Unmap(r.copy.Get(),0);
            const uint32_t record[]={r.pair,r.eye,r.scene};
            if(!storage::reserve(sizeof record+data_.size()) ||
               std::fwrite(record,sizeof record,1,out_)!=1 ||
               std::fwrite(data_.data(),data_.size(),1,out_)!=1) return false;
            ++read_;
        }
        return true;
    }
public:
    static constexpr unsigned passLimit=4096;
    enum class Data {Green,Depth,Pass};
    explicit StabilityTrace(Data kind=Data::Green):depth_(kind!=Data::Green),passes_(kind==Data::Pass){}
    StabilityTrace(const StabilityTrace&)=delete;
    StabilityTrace& operator=(const StabilityTrace&)=delete;
    ~StabilityTrace(){if(out_) std::fclose(out_);}
    void sample(ID3D11DeviceContext* ctx,ID3D11View* target,unsigned pair,unsigned eye,
                unsigned sequence,const std::string& path) noexcept {
        if(error_ || !target) return;
        if(written_>=(passes_?passLimit:2400u)) {++skipped_;return;}
        try {
            Ptr<ID3D11Resource> res;
            Ptr<ID3D11Texture2D> tex;
            target->GetResource(&res);
            if(!res || FAILED(res.As(&tex))) {error_=true;return;}
            D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
            if(!out_ && !init(tex.Get(),d,path)) {error_=true;return;}
            D3D11_TEXTURE2D_DESC actual{};
            (depth_?ring_.front().copy:image_)->GetDesc(&actual);
            if(d.Width!=actual.Width || d.Height!=actual.Height || d.Format!=actual.Format ||
               !drain(ctx,false)) {error_=true;return;}
            if(written_-read_>=ring_.size()) {++skipped_;return;}
            auto& r=ring_[written_%ring_.size()];
            r.pair=pair;r.eye=eye;r.scene=sequence;
            if(depth_) ctx->CopyResource(r.copy.Get(),tex.Get());
            else {
                ctx->CopySubresourceRegion(image_.Get(),0,0,0,0,tex.Get(),0,nullptr);
                ctx->GenerateMips(view_.Get());
                ctx->CopySubresourceRegion(r.copy.Get(),0,0,0,0,image_.Get(),2,nullptr);
            }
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

// Survey one ray per 16x16 cell after the early scene readers. Signed
// metres, negative when a nearer refractive surface has taken ownership.
// Compare against pre-water depth in the reader's camera basis at the same texel.
// No projection of the desktop or matching by colour enters this test.
class SurfaceTrace {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11ComputeShader> shader_;
    Ptr<ID3D11UnorderedAccessView> output_;
    Ptr<ID3D11Buffer> constants_;
    UINT width_{},height_{};
    bool error_{};
    StabilityTrace trace_{StabilityTrace::Data::Depth};
    bool init(ID3D11DeviceContext* ctx,UINT w,UINT h) noexcept {
        if(w<16 || h<16 || w>3072 || h>3072) return false;
        Ptr<ID3D11Device> dev;ctx->GetDevice(&dev);
        static constexpr char src[]=R"(
cbuffer C:register(b0) {float4 axisZ;float rangeZ;};
Texture2D<float> opaque:register(t0);
Texture2D<float> painted:register(t1);
RWTexture2D<float> surface:register(u0);
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID) {
    uint w,h;surface.GetDimensions(w,h);
    if(id.x>=w || id.y>=h) return;
    uint2 pixel=id.xy*16+8;
    float v=painted[pixel];
    float z=v>0 ? .08/v : 0;
    float before=opaque[pixel]*rangeZ;
    float slope=dot(float2(pixel)+.5,axisZ.xy)+axisZ.z;
    float after=z*slope+axisZ.w;
    surface[id.xy]=before>0 && slope>0 && after+max(.002,z*.00002)<before ? -z : z;
}
)";
        Ptr<ID3DBlob> code;
        if(FAILED(D3DCompile(src,sizeof(src)-1,nullptr,nullptr,nullptr,"main","cs_5_0",0,0,&code,nullptr)) ||
           FAILED(dev->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&shader_))) return false;
        D3D11_BUFFER_DESC b{};b.ByteWidth=32;b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w/16;d.Height=h/16;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R32_FLOAT;d.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        Ptr<ID3D11Texture2D> texture;
        if(FAILED(dev->CreateBuffer(&b,nullptr,&constants_)) ||
           FAILED(dev->CreateTexture2D(&d,nullptr,&texture)) ||
           FAILED(dev->CreateUnorderedAccessView(texture.Get(),nullptr,&output_))) return false;
        width_=w;height_=h;
        return true;
    }
public:
    void sample(ID3D11DeviceContext* ctx,ID3D11ShaderResourceView* before,ID3D11ShaderResourceView* painted,
                float farZ,UINT w,UINT h,UINT pair,UINT eye,UINT seq,const std::string& path,
                const float (&axis)[4]) noexcept {
        if(error_) return;
        if(!painted || (!output_ && !init(ctx,w,h)) || w!=width_ || h!=height_) {error_=true;return;}
        const float data[8]={axis[0],axis[1],axis[2],axis[3],farZ};
        ID3D11ShaderResourceView* reads[]={before,painted};
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,data,0,0);
        ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->CSSetShaderResources(0,2,reads);
        ctx->CSSetUnorderedAccessViews(0,1,output_.GetAddressOf(),nullptr);
        ctx->CSSetShader(shader_.Get(),nullptr,0);
        ctx->Dispatch((w/16+7)/8,(h/16+7)/8,1);
        ID3D11ShaderResourceView* clear[2]{};
        ID3D11UnorderedAccessView* empty=nullptr;
        ID3D11Buffer* cb=nullptr;
        ctx->CSSetShaderResources(0,2,clear);
        ctx->CSSetUnorderedAccessViews(0,1,&empty,nullptr);
        ctx->CSSetConstantBuffers(0,1,&cb);
        ctx->CSSetShader(nullptr,nullptr,0);
        trace_.sample(ctx,output_.Get(),pair,eye,seq,path);
    }
    bool finish(ID3D11DeviceContext* ctx) noexcept {
        const bool ok=trace_.finish(ctx) && !error_;
        shader_.Reset();output_.Reset();constants_.Reset();error_=false;
        return ok;
    }
};
} // namespace vr::audit
