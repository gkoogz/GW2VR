#pragma once
#include "StabilityTrace.h"

namespace vr::audit {
// Record a small, synchronised strip of evidence for every new scene.
// One eye only. A rare one-update defect need not coincide with any of
// the detailed snapshots. Store the pass name independently of order,
// since e.g. a missing water submission is itself important evidence.
class PassTrace {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11ComputeShader> shaders_[2];
    Ptr<ID3D11UnorderedAccessView> output_;
    StabilityTrace trace_{StabilityTrace::Data::Pass};
    static constexpr UINT side=192;
    UINT pair_{~0u},seq_{};
    bool error_{};
    bool prepare(ID3D11Device* dev) {
        constexpr char src[]=R"(
Texture2D<float4> scene:register(t0);
RWTexture2D<uint> target:register(u0);
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID) {
    uint w,h,x,y;
    scene.GetDimensions(w,h);
    target.GetDimensions(x,y);
    float2 scale=float2(w,h)/float2(x,y);
    float3 group=0;
    // Identical stratified footprint for all eye stages. A camera image
    // goes on its own normalised grid and is never assumed eye-aligned.
    [unroll] for(uint j=0;j<4;j++) [unroll] for(uint i=0;i<4;i++) {
        uint2 p=(id.xy+(float2(i,j)+.5)*.25)*scale;
        group+=scene[p].rgb;
    }
    group/=16;
#ifdef LINEAR
    group=lerp(group*12.92,1.055*pow(saturate(group),1./2.4)-.055,step(.0031308,group));
#endif
    uint3 rgb=round(saturate(group)*255);
    target[id.xy]=rgb.r|(rgb.g<<8)|(rgb.b<<16);
}
)";
        D3D_SHADER_MACRO sRGB[]={{"LINEAR","1"},{nullptr,nullptr}};
        for(UINT i=0;i<2;++i) {
            Ptr<ID3DBlob> code;
            if(FAILED(D3DCompile(src,sizeof(src)-1,nullptr,i?sRGB:nullptr,nullptr,
                                 "main","cs_5_0",0,0,&code,nullptr)) ||
               FAILED(dev->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&shaders_[i])))
                return false;
        }
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=side;
        d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R32_UINT;d.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        Ptr<ID3D11Texture2D> tex;
        return SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&tex)) &&
               SUCCEEDED(dev->CreateUnorderedAccessView(tex.Get(),nullptr,&output_));
    }
public:
    enum Stage:UINT {Desktop,Separated,Opaque,Relit,Refracted,Effects,Composed,Graded};
    void begin(UINT pair,UINT seq) noexcept {
        if(seq!=seq_) {pair_=pair;seq_=seq;}
    }
    void sample(ID3D11DeviceContext* ctx,ID3D11View* target,UINT pair,Stage stage,
                const std::string& path) noexcept {
        if(pair!=pair_ || !target || error_) return;
        Ptr<ID3D11Device> dev;ctx->GetDevice(&dev);
        Ptr<ID3D11ShaderResourceView> read;
        if(!output_ && !prepare(dev.Get())) {error_=true;return;}
        if(FAILED(target->QueryInterface(IID_PPV_ARGS(&read)))) {
            Ptr<ID3D11Resource> tex;target->GetResource(&tex);
            if(!tex || FAILED(dev->CreateShaderResourceView(tex.Get(),nullptr,&read))) {error_=true;return;}
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC d{};read->GetDesc(&d);
        const bool linear=d.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || d.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        if(d.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D ||
           (!linear && d.Format!=DXGI_FORMAT_R8G8B8A8_UNORM && d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM)) {
            error_=true;return;
        }
        // Only called between passes on the simulator's private context.
        // Preserve the worker's bindings even when the eye is still an RTV.
        Ptr<ID3D11DepthStencilView> depth;
        ID3D11RenderTargetView* rt[8]{};
        Ptr<ID3D11ComputeShader> cs;
        Ptr<ID3D11ShaderResourceView> srv;
        Ptr<ID3D11UnorderedAccessView> uav;
        ctx->OMGetRenderTargets(8,rt,&depth);
        ctx->CSGetShader(&cs,nullptr,nullptr);
        ctx->CSGetShaderResources(0,1,&srv);
        ctx->CSGetUnorderedAccessViews(0,1,&uav);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CSSetShaderResources(0,1,read.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(0,1,output_.GetAddressOf(),nullptr);
        ctx->CSSetShader(shaders_[linear].Get(),nullptr,0);
        ctx->Dispatch(side/8,side/8,1);
        ctx->CSSetShaderResources(0,1,srv.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(0,1,uav.GetAddressOf(),nullptr);
        ctx->CSSetShader(cs.Get(),nullptr,0);
        UINT len=8;while(len && !rt[len-1]) --len;
        ctx->OMSetRenderTargets(len,rt,depth.Get());
        for(auto* view:rt) if(view) view->Release();
        trace_.sample(ctx,output_.Get(),pair,stage,seq_,path);
    }
    bool finish(ID3D11DeviceContext* ctx) noexcept {
        const bool ok=trace_.finish(ctx) && !error_;
        error_=false;pair_=~0u;seq_=0;
        output_.Reset();for(auto& cs:shaders_) cs.Reset();
        return ok;
    }
};
} // namespace vr::audit
