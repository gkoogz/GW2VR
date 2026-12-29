#pragma once
#include "StabilityTrace.h"
#include "MatchedTrace.h"

namespace vr::audit {
// Record a small, synchronised strip of evidence for every new scene.
// One or both eyes. A one-update defect need not coincide with any of
// the detailed snapshots. Store the pass name independently of order,
// since e.g. a missing water submission is itself important evidence.
class PassTrace {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    // Steam's left and right frusta can be displaced by several
    // entire windows. The optional right-eye centres move the sample
    // sites, while the file format and per-take budget stay unchanged.
    struct Sites {
        TraceWindows windows;
        MatchedTrace matched;
        Ptr<ID3D11ComputeShader> shaders[2];
    };
    Sites sites_[2];
    Sites& sites() noexcept {
        return sites_[eyeOffset_ && sites_[1].windows.active()?1:0];
    }
    Ptr<ID3D11UnorderedAccessView> output_;
    StabilityTrace trace_{StabilityTrace::Data::Pass};
    static constexpr UINT side=192;
    // 8 private inputs and 10 displayed fields at most per sample. Keep
    // the whole take inside StabilityTrace's 4,096-record allocation.
    static constexpr UINT groundLimit=200;
    static_assert(groundLimit*(8+10)<=StabilityTrace::passLimit);
    UINT pair_{~0u},seq_{};
    bool error_{},eachPair_{},stereo_{},opaqueSource_{},ground_{};
    unsigned inputs_{};
    UINT eyeOffset_{};
    UINT recorded_{};
    bool prepare(ID3D11Device* dev) {
        constexpr char src[]=
#include "TraceWindows.hlsli"
R"(
Texture2D<float4> scene:register(t0);
RWTexture2D<uint> target:register(u0);
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID) {
    uint w,h,x,y;
    scene.GetDimensions(w,h);
    target.GetDimensions(x,y);
    float2 scale=float2(w,h)/float2(x,y);
#ifdef TRACE_CENTRES
    uint2 centre=windowPixel(id.xy,x,int2(w,h));
    float3 group=scene[centre].rgb;
#else
    float3 group=0;
    // Identical stratified footprint for all eye stages. A camera image
    // goes on its own normalised grid and is never assumed eye-aligned.
    [unroll] for(uint j=0;j<4;j++) [unroll] for(uint i=0;i<4;i++) {
        uint2 p=(id.xy+(float2(i,j)+.5)*.25)*scale;
        group+=scene[p].rgb;
    }
    group/=16;
    // The three colour channels average away subpixel changes. Preserve
    // one native sample as well, with no increase in transfer size.
    uint2 centre=min(uint2(w,h)-1,uint2((id.xy+.5)*scale));
#endif
    float detail=scene[centre].g;
#ifdef LINEAR
    group=lerp(group*12.92,1.055*pow(saturate(group),1./2.4)-.055,step(.0031308,group));
    detail=detail<=.0031308?detail*12.92:1.055*pow(saturate(detail),1./2.4)-.055;
#endif
    uint3 rgb=round(saturate(group)*255);
    target[id.xy]=rgb.r|(rgb.g<<8)|(rgb.b<<16)|(uint(round(saturate(detail)*255))<<24);
}
)";
        for(auto& s:sites_) {
            if(&s==&sites_[1] && !s.windows.active()) continue;
            for(UINT i=0;i<2;++i) {
                D3D_SHADER_MACRO defs[]{s.windows.define(),{i?"LINEAR":"PLAIN","1"},{nullptr,nullptr}};
                Ptr<ID3DBlob> code;
                if(FAILED(D3DCompile(src,sizeof(src)-1,nullptr,defs,nullptr,
                                     "main","cs_5_0",0,0,&code,nullptr)) ||
                   FAILED(dev->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&s.shaders[i])))
                    return false;
            }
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
    enum Stage:UINT {Desktop,Separated,Opaque,Relit,Refracted,Effects,Composed,Graded,Projected,Hits,BeforeEdges,Normals,SourceOpaque};
    void configure(const std::string& directory) {
        error_=!sites_[0].windows.load(directory) || !sites_[1].windows.load(directory,true);
        eachPair_=GetFileAttributesA((directory+"trace-pairs").c_str())!=INVALID_FILE_ATTRIBUTES;
        stereo_=GetFileAttributesA((directory+"trace-stereo").c_str())!=INVALID_FILE_ATTRIBUTES;
        opaqueSource_=GetFileAttributesA((directory+"trace-opaque-source").c_str())!=INVALID_FILE_ATTRIBUTES;
        // One row per adopted scene at the point the private before/after
        // images are still valid. Read both eyes even on a repeated scene.
        ground_=GetFileAttributesA((directory+"ground-trace").c_str())!=INVALID_FILE_ATTRIBUTES;
        if(ground_) {
            if(windows() || opaqueSource_ || eachPair_ ||
               GetFileAttributesA((directory+"compare-hits").c_str())!=INVALID_FILE_ATTRIBUTES) error_=true;
            stereo_=true;
        }
        inputs_=0;
        if(opaqueSource_ && !windows()) error_=true;
        if((stereo_ && !eachPair_ && !ground_) || (sites_[1].windows.active() && !stereo_)) error_=true;
        eyeOffset_=0;
        // This mode samples eight fields per image in four native tiles.
        // Keep the same staging and storage limits even at high frame rates.
        if(eachPair_ && !windows()) error_=true;
        pair_=~0u;seq_=recorded_=0;
    }
    bool windows() const noexcept {return sites_[0].windows.active();}
    bool stereo() const noexcept {return stereo_;}
    // Both sets share the camera row and trace budget. Stage IDs 0..11
    // remain readable as before. Bit 4 identifies a right-eye sample.
    void begin(UINT pair,UINT seq,double elapsedMs,UINT eye=0) noexcept {
        eyeOffset_=eye ? 16u : 0u;
        if(eye) {
            if(eye!=1 || !stereo_ || pair!=pair_ || seq!=seq_) pair_=~0u;
            return;
        }
        if(ground_) {
            if(error_ || elapsedMs<1200 || recorded_>=groundLimit) {pair_=~0u;return;}
            ++recorded_;
        } else if(eachPair_) {
            // Wait through warm-up. Include every intermediate projection of
            // the same game scene. A re-used scene can have a new eye pose.
            if(elapsedMs<3000 || recorded_>=(stereo_?250u:500u) || error_) {pair_=~0u;return;}
            ++recorded_;
        } else if(seq==seq_) return;
        pair_=pair;seq_=seq;
    }
    void compare(ID3D11DeviceContext* ctx,UINT pair,ID3D11ShaderResourceView* world,
                 ID3D11ShaderResourceView* sourceZ,ID3D11ShaderResourceView* eyeZ,
                 const Eye& eye,Lens lens,float farZ,const std::string& path,
                 ID3D11ShaderResourceView* opaque=nullptr) noexcept {
        if(pair!=pair_ || !world || !sourceZ || !eyeZ || error_) return;
        auto& s=sites();
        if(!s.matched.run(ctx,side,world,sourceZ,eyeZ,eye,lens,farZ,s.windows)) {error_=true;return;}
        // Same staging queue, record cap and reservation as the pass images.
        trace_.sample(ctx,s.matched.light(),pair,eyeOffset_+Projected,seq_,path);
        trace_.sample(ctx,s.matched.hits(),pair,eyeOffset_+Hits,seq_,path);
        // The game's final image and its lit opaque image are different
        // references. Measure both *on the same rays*. Reuse the probe and
        // the slot normally devoted to normals. No extra files, storage or
        // staging buffers. Never substitute a final view for a missing pass.
        if(opaqueSource_ && opaque && opaque!=world) {
            if(!s.matched.run(ctx,side,opaque,sourceZ,eyeZ,eye,lens,farZ,s.windows)) {error_=true;return;}
            trace_.sample(ctx,s.matched.light(),pair,eyeOffset_+SourceOpaque,seq_,path);
        }
    }
    void sample(ID3D11DeviceContext* ctx,ID3D11View* target,UINT pair,Stage stage,
                const std::string& path) noexcept {
        if(pair!=pair_ || !target || error_ || (stage==Normals && opaqueSource_)) return;
        if(windows() && (stage==Desktop || stage==Separated || stage==Refracted || stage==Effects)) return;
        if(ground_) {
            const bool source=!eyeOffset_ && (stage==Desktop || stage==Separated);
            if(!source && stage!=Opaque && stage!=Relit && stage!=Composed && stage!=Graded) return;
        }
        put(ctx,target,pair,eyeOffset_+stage,seq_,path);
    }
    bool ground() const noexcept {return ground_;}
    template<class Frame> void inputs(ID3D11DeviceContext* ctx,UINT pair,UINT seq,
                                      const Frame& f,const std::string& path) noexcept {
        if(!ground_ || error_ || inputs_>=groundLimit || recorded_>=groundLimit) return;
        ++inputs_;
        // IDs 32/33 bound the whole late pass, 34..39 its isolated runs.
        // Up to eight inputs per source plus ten fields per displayed pair
        // (3,600 rows maximum). All use the original staging and file cap.
        put(ctx,f.opaqueColor.Get(),pair,32,seq,path);
        put(ctx,f.surfaceColor.Get(),pair,33,seq,path);
        for(unsigned i=0;i<f.marks && i<3;++i) {
            put(ctx,f.markBefore[i].Get(),pair,34+2*i,seq,path);
            put(ctx,f.markAfter[i].Get(),pair,35+2*i,seq,path);
        }
    }
private:
    void put(ID3D11DeviceContext* ctx,ID3D11View* target,UINT pair,UINT field,UINT seq,
             const std::string& path) noexcept {
        if(!target || error_) return;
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
        ctx->CSSetShader(sites().shaders[linear].Get(),nullptr,0);
        ctx->Dispatch(side/8,side/8,1);
        ctx->CSSetShaderResources(0,1,srv.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(0,1,uav.GetAddressOf(),nullptr);
        ctx->CSSetShader(cs.Get(),nullptr,0);
        UINT len=8;while(len && !rt[len-1]) --len;
        ctx->OMSetRenderTargets(len,rt,depth.Get());
        for(auto* view:rt) if(view) view->Release();
        trace_.sample(ctx,output_.Get(),pair,field,seq,path);
    }
public:
    bool finish(ID3D11DeviceContext* ctx) noexcept {
        const bool ok=trace_.finish(ctx) && !error_;
        error_=false;pair_=~0u;seq_=0;
        for(auto& s:sites_) s={};
        output_.Reset();
        return ok;
    }
};
} // namespace vr::audit
