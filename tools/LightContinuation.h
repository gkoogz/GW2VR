#pragma once
#ifndef GW2VR_TEST_SPARSE_LIGHT
#error "Standalone LightingCost experiment only"
#endif

// GW2VR_COST_CONTINUATION=1 with --gpu --residual. The optional value
// "interior" further requires that the receiver be inside the knot grid.
// "carry" covers all deferred pixels. "carry-general" keeps the general
// writer for both paths, with the actual before-refraction bit checked.
// Keep every original D16=0 terminal discard and fallback pixel. Give just
// the qualifying unresolved pixels a third code. No readback selects work.
namespace light_continuation {
using sparse_light::Target;
enum Arm { Control, Split, Continue, Omit, Trace, Bare };
constexpr const char* names[]{"control","split","continue","omit"};
constexpr uint16_t route=21845; // exactly 65535/3, no half-integer tie

inline size_t locate(const std::string& s,const char* token,size_t from=0) {
    const size_t at=s.find(token,from);
    if(at==std::string::npos)
        throw std::runtime_error(std::string("Lighting continuation source changed: ")+token);
    return at;
}
inline void replaceOnce(std::string& s,const char* token,const char* replacement) {
    const auto at=locate(s,token);
    require(s.find(token,at+1)==std::string::npos,"Ambiguous lighting continuation edit");
    s.replace(at,std::strlen(token),replacement);
}
inline std::string leading(bool interior) {
    std::string s=LitStereo::sparseShaderSource();
    replaceOnce(s,"static float4 areaNow=0;","static bool resumeOpaque=false;\nstatic float4 areaNow=0;");
    // Only the deliberate defer, never an earlier discard. The final pixel
    // here is opaque, with no keep target, no subpixel overlay and no
    // possible water fallback (the latter reaches at most .135 metres).
    // A zero-alpha first result cannot become a color input to the next
    // pass. The native material and Z are independent immutable SRVs.
    replaceOnce(s,"if(needsEstimate && then.a<=0) {discard;return 0;}",R"hlsl(
        if(needsEstimate && then.a<=0) {
            float shore=axisY.w+dot(float3(r.hit.xy,-r.hit.z),worldUp);
            bool noWater=!inside(uv) || !estimateWater() || abs(shore)>.25;
            bool simple=independent && !matched && !measuredSheet && !displacedWater &&
                        z>.08 && areaNow.w==0 && noWater && keepSpare.x==0 && keepSpare.y==0 &&
                        (missing==0 || missing==1);
            if(simple && RESUME_DOMAIN) {resumeOpaque=true;return 0;}
            discard;return 0;
        }
    )hlsl");
    replaceOnce(s,"RESUME_DOMAIN",interior?
        "(inside(uv) && all(r.cell>=0) && all(r.cell<=fieldSize()-1))":"true");
    const auto at=locate(s,"o.depth=1;",locate(s,"LightFirst ps(float4 p:SV_Position)"));
    s.replace(at,std::strlen("o.depth=1;"),"o.depth=resumeOpaque ? (1./3.) : 1.;");
    return s;
}

inline std::string continuation(bool interior) {
    const std::string src=LitStereo::sparseShaderSource();
    // Keep the actual ray, depth gradient, light search, distant bound,
    // measured-join and prior-view arithmetic in source order. Remove only
    // preconditions already proven and the unused color footprint.
    const size_t eye=locate(src,"float4 lightEye(float4 p) {");
    const size_t start=locate(src,"if(!(d>=0 && d<=1)) discard;",eye);
    const size_t gradient=locate(src,"float2 dz=0;",locate(src,"// Evaluate depth at the actual centre",start));
    const size_t footprint=locate(src,"// A single ownership-aware footprint",gradient);
    const size_t search=locate(src,"float supported;",locate(src,"} else if(needsEstimate) {",footprint));
    const size_t endSearch=locate(src,"#endif",locate(src,"extension=saturate(joinMeasured(",search));
    const size_t history=locate(src,"// Apply the same footprint rule",endSearch);
    const size_t water=locate(src,"if(!matched) {",locate(src,"if(known.w>0) {",history));
    std::string s=src.substr(0,start);
    s+=R"hlsl(
    float3 surfacePos=origin+(.08/d)*ray;
    float z=-surfacePos.z;
    float2 uv=.5+map*surfacePos.xy/z;
    float margin=.5-max(abs(uv.x-.5),abs(uv.y-.5));
    float sourceZ=readZ(uv);
    bool matched=agrees(sourceZ,z);
    bool rim=!matched && inside(uv) && sourceZ*zFar>z;
    int2 at=int2(p.xy);
    Receiver r=receiver(at,d,local,origin+ray*(.08/d));
    float coarse=(flags&4u)!=0 ? r.coarse : 0;
    if((flags&4u)==0) r.detail=0;
    const bool carry=true,displacedWater=false,independent=true;
    )hlsl";
    s.append(src,gradient,footprint-gradient);
    // At the defer this independent receiver is provably unmatched.
    // If the footprint ran, a former match had alpha <= 0, or a rim
    // had alpha <= .06. Its normalized alpha cannot exceed .06 since
    // both spans are >= 1. Thus 1-smoothstep(.08,.96,...) equals one.
    // With no footprint, missing is still its initial zero.
    s+=R"hlsl(
    float missing=(matched || rim) ? 1. : 0.;
    matched=false;
    coarse=max(coarse,missing);
    float3 plain=plainAt(r,at);
    float3 extension=0;
    )hlsl";
    s.append(src,search,endSearch-search);
    s+="\n    if(!inside(uv)) return float4(extension,1);\n";
    s.append(src,history,water-history);
    s+=R"hlsl(
    return float4(extension,1);
}
[earlydepthstencil]
float4 ps(float4 p:SV_Position):SV_Target0 {
    loadSkyCurve();
    return lightEye(p);
}
)hlsl";
    // No keep target in this experiment. rememberLight immediately
    // returns lit on this lane, including the case with previous color.
    replaceOnce(s,"independent?rememberLight(r,plain,known.rgb,share,true):known.rgb","known.rgb");
    if(interior) {
        // center == r.cell, so outside, beyond, lod and edge are zero.
        // In particular every level from 2 onward takes the four knots.
        replaceOnce(s,"float2 center=clamp(r.cell,0,fieldSize()-1);","float2 center=r.cell;");
        replaceOnce(s,"float outside=length(r.cell-center);","const float outside=0;");
        replaceOnce(s,"float lod=min(3,log2(1+outside*.20));","const float lod=0;");
        replaceOnce(s,"float beyond=length((r.cell-center)/fieldSize());","const float beyond=0;");
        replaceOnce(s,"float2 edge=smoothstep(0,.18,outsideLens*2*lens);","float2 edge=0;");
    }
    return s;
}

// In "carry" the first program marks *every* deliberate defer, leaving
// only terminal discards at 0. The second draw replaces the old one.
// A float4 surface is reserved but only deferred pixels write or read a
// record. No clear is needed because D16 is cleared before each lighting.
// Write through a uint view so no positive float bits are rounded.
inline std::string broad(bool first,bool trace) {
    // These exact two programs are also baked for the opt-in motion host.
    // Only the untimed diagnostic uses a modified copy of the shader.
    if(!trace)return LitStereo::carryShaderSource(first);
    require(first,"Only the writer can emit a branch census");
    std::string s=LitStereo::sparseShaderSource();
    replaceOnce(s,"static float4 areaNow=0;","static float4 areaNow=0;\nstatic uint why=0;");
    replaceOnce(s,"if(needsEstimate && then.a<=0) {discard;return 0;}",R"hlsl(
        {
            bool pending=needsEstimate && then.a<=0;
            why=(pending?1u:16384u) | (then.a>0?32768u:0u) |
                (matched?2u:0u) | (independent?4u:0u) | (missing>0?8u:0u) |
                (missing>=1?16u:0u) | (rim?32u:0u) | (areaNow.w>0?64u:0u) |
                (!inside(uv)?128u:0u) | (sourceZ*zFar<centerZ?256u:0u) |
                (r.coarse>0?512u:0u) | (margin<.035?1024u:0u) |
                (previous[0].projection.w>0?2048u:0u) | (displacedWater?4096u:0u) |
                (independent && inside(uv) && !matched && sourceZ*zFar<centerZ?8192u:0u);
            if(pending)return 0;
        }
        )hlsl");
    const auto at=locate(s,"o.depth=1;",locate(s,"LightFirst ps(float4 p:SV_Position)"));
    s.replace(at,std::strlen("o.depth=1;"),"o.depth=why ? float(why)/65535. : 1.;");
    return s;
}

inline ComPtr<ID3D11PixelShader> shader(ID3D11Device* device,bool first,bool opaque,bool interior,
                                        bool carry=false,bool trace=false) {
    static ComPtr<ID3DBlob> cache[2][2][4];
    auto& code=cache[first][opaque][trace?3:carry?2:interior?1:0];
    if(!code) {
        const auto src=(carry || trace)?broad(first,trace):first?leading(interior):continuation(interior);
        const D3D_SHADER_MACRO macros[]={{"BEFORE_REFRACTION","1"},{"LIGHT_FIRST","1"},{nullptr,nullptr}};
        D3D_SHADER_MACRO use[3]{};
        unsigned n=0;
        if(opaque)use[n++]=macros[0];
        if(first)use[n++]=macros[1];
        ComPtr<ID3DBlob> errors;
        if(FAILED(vr::cache::exact(src.data(),src.size(),"LightContinuation",n?use:nullptr,nullptr,"ps","ps_5_0",
                    D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors)))
            throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"Continuation PS");
    }
    ComPtr<ID3D11PixelShader> ps;
    check(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps),"Continuation PS");
    return ps;
}

struct Probe final : LitStereo::SparseProbe {
    ComPtr<ID3D11PixelShader> first,resume,whole,trace;
    ComPtr<ID3D11BlendState> blend;
    // Diagnostic replays only. Both pointers stay null in every timing.
    ID3D11RenderTargetView* floatTarget{};
    ID3D11PixelShader* inspect{};
    ID3D11UnorderedAccessView* stages{};
    ID3D11ShaderResourceView* pixel{};
    sparse_light::recover::Image taps;
    ComPtr<ID3D11Query> split,ordinary,routed;
    ComPtr<ID3D11Resource> marks,owners;
    std::array<unsigned char,576> constants{};
    ID3D11Query* stamps[3]{};
    D3D11_VIEWPORT full{};
    UINT path{},calls{};
    bool armed{},ready{},done{},census{},carry{};
    Arm arm{};
    template<class Harness>
    void init(Harness& cost,UINT w,UINT h,bool interior,bool saved,bool diagnose,bool general) {
        auto* device=cost.device.Get();
        require(ready && whole,"Missing whole-light program");
        full={0,0,float(w),float(h),0,1};
        carry=saved;
        UINT flags{};
        std::memcpy(&flags,constants.data()+72,sizeof flags);
        // BEFORE_REFRACTION specializes estimateWater() to false. A
        // general writer on this path must get exactly that result via b0.
        if(general)require(((path&1u)!=0)==((flags&4096u)!=0),"Writer refraction flag mismatch");
        D3D11_BLEND_DESC desc{};
        if(blend)blend->GetDesc(&desc);
        const auto& b=desc.RenderTarget[0];
        require(b.BlendEnable && b.SrcBlend==D3D11_BLEND_SRC_ALPHA && b.DestBlend==D3D11_BLEND_INV_SRC_ALPHA &&
                b.BlendOp==D3D11_BLEND_OP_ADD && b.SrcBlendAlpha==D3D11_BLEND_ONE &&
                b.DestBlendAlpha==D3D11_BLEND_INV_SRC_ALPHA && b.BlendOpAlpha==D3D11_BLEND_OP_ADD &&
                b.RenderTargetWriteMask==D3D11_COLOR_WRITE_ENABLE_ALL,"Continuation requires transparent edge blend");
        first=shader(device,true,!general && (path&1)!=0,interior,carry);
        resume=shader(device,false,(path&1)!=0,interior,carry);
        if(carry)taps.make(cost,w,h,DXGI_FORMAT_R32G32B32A32_UINT,DXGI_FORMAT_R32G32B32A32_UINT,true);
        if(diagnose)trace=shader(device,true,(path&1)!=0,false,false,true);
        D3D11_QUERY_DESC d{D3D11_QUERY_TIMESTAMP};
        check(device->CreateQuery(&d,&split),"Continuation timestamp");
        d.Query=D3D11_QUERY_OCCLUSION;
        check(device->CreateQuery(&d,&ordinary),"Whole pixel count");
        check(device->CreateQuery(&d,&routed),"Continuation pixel count");
    }
    void begin(Arm a,bool observe=false,ID3D11Query* b=nullptr,ID3D11Query* c=nullptr,ID3D11Query* d=nullptr) {
        arm=a;calls=0;armed=done=false;census=observe;
        stamps[0]=b;stamps[1]=c;stamps[2]=d;
    }
    void recovered(ID3D11DeviceContext*,ID3D11ShaderResourceView* winners,bool,const void* data,UINT bytes) override {
        require(winners && data && bytes==constants.size(),"Missing continuation recovery inputs");
        UINT flags{};
        std::memcpy(&flags,static_cast<const uint8_t*>(data)+72,sizeof flags);
        constexpr UINT required=16u|256u|512u|1024u|8192u;
        require((flags&required)==required && !(flags&8u),"Unexpected continuation lighting flags");
        if(!ready)std::memcpy(constants.data(),data,bytes);
        else require(!std::memcmp(constants.data(),data,bytes),"Lighting constants changed during continuation");
        if(census)winners->GetResource(owners.ReleaseAndGetAddressOf());
        armed=true;
    }
    bool shade(ID3D11DeviceContext* ctx) noexcept override {
        if(!armed || calls>=2)return false;
        if(stamps[calls])ctx->End(stamps[calls]);
        if(++calls==1) {
            if(!ready) {
                float factor[4]{};
                UINT samples{};
                ctx->OMGetBlendState(blend.GetAddressOf(),factor,&samples);
            }
            if(arm==Bare) {ctx->Draw(3,0);return true;}
            if(arm==Trace)ctx->PSSetShader(trace.Get(),nullptr,0);
            else if(arm!=Control)ctx->PSSetShader(first.Get(),nullptr,0);
            const bool write=carry && arm!=Control && arm!=Trace;
            if(write)ctx->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL,
                                    nullptr,nullptr,4,1,taps.write.GetAddressOf(),nullptr);
            ctx->Draw(3,0);
            if(write) {
                ID3D11UnorderedAccessView* empty=nullptr;
                ctx->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL,
                                    nullptr,nullptr,4,1,&empty,nullptr);
            }
            return true;
        }
        if(arm==Trace || arm==Bare)return true;
        if(!ready)ctx->PSGetShader(whole.GetAddressOf(),nullptr,nullptr);
        if(!carry || arm==Control) {
            if(census)ctx->Begin(ordinary.Get());
            ctx->Draw(3,0); // unmodified whole program, read-only D16 EQUAL zero
            if(census)ctx->End(ordinary.Get());
        }
        if(arm==Split || arm==Continue) {
            if(stamps[2])ctx->End(split.Get());
            // The fullscreen VS emits z=0. Viewport mapping changes only
            // the D16 equality test. No texture or eye coordinates change.
            auto third=full;third.MinDepth=float(route)/65535.f;
            ctx->RSSetViewports(1,&third);
            if(carry && arm==Continue)ctx->PSSetShaderResources(124,1,taps.view.GetAddressOf());
            if(arm==Continue)ctx->PSSetShader(resume.Get(),nullptr,0);
            ComPtr<ID3D11RenderTargetView> old;
            ComPtr<ID3D11DepthStencilView> dsv;
            if(floatTarget) {
                ctx->OMGetRenderTargets(1,&old,&dsv);
                ctx->OMSetRenderTargets(1,&floatTarget,dsv.Get());
            }
            if(inspect) {
                ctx->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL,
                                    nullptr,nullptr,4,1,&stages,nullptr);
                ctx->PSSetShaderResources(123,1,&pixel);
                ctx->PSSetShader(inspect,nullptr,0);
            }
            if(census)ctx->Begin(routed.Get());
            ctx->Draw(3,0);
            if(census)ctx->End(routed.Get());
            if(floatTarget)ctx->OMSetRenderTargets(1,old.GetAddressOf(),dsv.Get());
            if(inspect) {
                ID3D11UnorderedAccessView* empty=nullptr;
                ID3D11ShaderResourceView* clear=nullptr;
                ctx->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL,
                                    nullptr,nullptr,4,1,&empty,nullptr);
                ctx->PSSetShaderResources(123,1,&clear);
                ctx->PSSetShader(whole.Get(),nullptr,0);
            }
            ctx->RSSetViewports(1,&full);
            if(arm==Continue)ctx->PSSetShader(whole.Get(),nullptr,0);
            if(carry && arm==Continue) {
                ID3D11ShaderResourceView* clear=nullptr;
                ctx->PSSetShaderResources(124,1,&clear);
            }
        }
        if(stamps[2])ctx->End(stamps[2]);
        return true;
    }
    void lit(ID3D11DeviceContext*,ID3D11DepthStencilView* rest,UINT current,bool valid) override {
        require(valid && armed && rest && calls==2 && (current&128u),"Expected warmed direct two-pass lighting");
        require(!ready || path==current,"Continuation path changed during replay");
        ComPtr<ID3D11Resource> next;
        rest->GetResource(&next);
        require(!marks || next.Get()==marks.Get(),"Continuation mask storage changed");
        marks=std::move(next);
        path=current;armed=false;ready=done=true;
    }
};

struct ColorDifference {
    UINT count{},peak[4]{};
    void add(uint32_t from,uint32_t to) {
        if(from==to)return;
        ++count;
        for(unsigned k=0;k<4;++k) {
            const UINT a=(from>>(8*k))&255u,b=(to>>(8*k))&255u;
            peak[k]=std::max(peak[k],a>b?a-b:b-a);
        }
    }
};

#include "LightContinuationInspect.h"
// Completion of the timing event does not authorize treating S_FALSE
// from a separate occlusion query as a failed image. Outside all timed
// intervals, wait for that query itself. Never accept an absent count.
inline UINT64 readCoverage(ID3D11DeviceContext* ctx,ID3D11Query* query,unsigned pose,
                           const char* arm,const char* part) {
    UINT64 value{};
    const auto deadline=Clock::now()+std::chrono::seconds(3);
    unsigned retries=0;
    for(;;) {
        const HRESULT hr=ctx->GetData(query,&value,sizeof value,retries?D3D11_ASYNC_GETDATA_DONOTFLUSH:0);
        if(hr==S_OK) {
            if(retries)std::fprintf(stderr,"Pose %u %s %s coverage available after %u retries\n",pose,arm,part,retries);
            return value;
        }
        if(hr!=S_FALSE || Clock::now()>=deadline) {
            std::fprintf(stderr,"Pose %u %s %s coverage HRESULT 0x%08x after %u retries\n",
                         pose,arm,part,unsigned(hr),retries);
            throw std::runtime_error("Continuation coverage unavailable");
        }
        if(!retries++)ctx->Flush();
        SwitchToThread();
    }
}
inline void header() {
    std::puts("pose,w,h,path,domain,arm,rounds,full_ms,first_ms,whole_ms,continue_ms,residual_ms,cpu_ms,p90_ms,"
              "speedup,pending_px,routed_px,routed_quads_px,whole_passed,routed_passed,omit_changed,"
              "bad_rgba,bad_z,bad_owner,bad_mask,bad_class,bad_passes,bad_omit,"
              "max_r,max_g,max_b,max_a,bad_completed,bad_deferred,bad_foreground,bad_first_background,"
              "vs_split_rgba,vs_split_max_r,vs_split_max_g,vs_split_max_b,vs_split_max_a,"
              "vs_split_z,vs_split_owner,vs_split_mask");
}
template<class Harness>
bool run(Harness& cost,unsigned id,unsigned count,UINT w,UINT h,const Sample& scene,const Eye& eye,
         LitStereo::Layer layer,const sparse_light::Pixels& base) {
    const char* setting=std::getenv("GW2VR_COST_CONTINUATION");
    const bool interior=setting && !std::strcmp(setting,"interior");
    const bool general=setting && !std::strcmp(setting,"carry-general");
    const bool carry=general || (setting && !std::strcmp(setting,"carry"));
    const bool trace=std::getenv("GW2VR_COST_CONTINUATION_TRACE")!=nullptr;
    require(carry || interior || (setting && !std::strcmp(setting,"1")),
            "Use GW2VR_COST_CONTINUATION=1, interior, carry or carry-general");
    require(w && h && cost.interval.Get() && count && count<=200 && base.c.size()==size_t(w)*h &&
            base.z.size()==base.c.size() && (base.n.empty() || base.n.size()==base.c.size()),
            "Continuation needs original attachments, GPU timing and 1-200 rounds");
    auto* ctx=cost.ctx.Get();
    auto& light=cost.candidate;
    Target target(cost,w,h,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    sparse_light::recover::Upload source(cost,w,h,base);
    Probe probe;
    auto draw=[&](bool hooked=true) {
        light.selectCover(0,nullptr);
        light.sparseProbe=hooked?&probe:nullptr;
        struct Reset {LitStereo& light;~Reset(){light.sparseProbe=nullptr;}} reset{light};
        require(light.draw(ctx,target.rt.Get(),w,h,eye,scene,target.readZ.Get(),true,false,true,false,true,
                           target.depth.Get(),true,0,layer,{},{},source.direction.Get()) &&
                light.denseActive() && (!hooked || probe.done),"Failed continuation draw");
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    };
    source.reset(ctx,target);draw(false);cost.finish(); // seed the half grid
    source.reset(ctx,target);draw(false);cost.finish();
    const auto color=cost.image(target.color.Get()),z=cost.image(target.z.Get());
    source.reset(ctx,target);probe.begin(Control);draw();cost.finish();
    probe.init(cost,w,h,interior,carry,trace,general);
    residual_light::Probe depthRead(cost.device.Get());
    depthRead.marks=probe.marks;
    const auto binary=depthRead.readDepth(cost,w,h);
    const auto pending=UINT(std::count(binary.begin(),binary.end(),uint16_t(0)));
    std::vector<uint16_t> why;
    if(trace) {
        source.reset(ctx,target);probe.begin(Trace);draw();cost.finish();
        why=depthRead.readDepth(cost,w,h);
        UINT countByBit[14]{},notDeferred=0;
        for(UINT i=0;i<w*h;++i)if(!binary[i]) {
            if(!(why[i]&1u) || why[i]==65535) {++notDeferred;continue;}
            for(UINT k=0;k<14;++k)countByBit[k]+=(why[i]>>k)&1u;
        }
        std::fprintf(stderr,"Pose %u untimed trace, 0x1 deferred %u, 2 matched %u, 4 independent %u, "
                     "8 missing %u, 10 all missing %u, 20 rim %u, 40 area %u, 80 outside %u, "
                     "100 nearer %u, 200 coarse %u, 400 margin %u, 800 prior %u, 1000 water %u, "
                     "2000 join candidate %u, skipped %u; completed 4000, recalled 8000\n",
                     id,countByBit[0],countByBit[1],countByBit[2],
                     countByBit[3],countByBit[4],countByBit[5],countByBit[6],countByBit[7],countByBit[8],
                     countByBit[9],countByBit[10],countByBit[11],countByBit[12],countByBit[13],notDeferred);
    }
    struct Timing {std::vector<double> full,first,whole,extra,residual,issue;};
    Timing times[3];
    for(UINT r=0;r<count+2;++r)for(UINT j=0;j<3;++j) {
        const Arm a=Arm((j+r)%3);
        source.reset(ctx,target);cost.finish();
        probe.begin(a,false,cost.stamp[1].Get(),cost.stamp[2].Get(),cost.stamp[3].Get());
        ctx->Begin(cost.interval.Get());ctx->End(cost.stamp[0].Get());
        const auto begin=Clock::now();
        draw();
        const auto end=Clock::now();
        ctx->End(cost.stamp[4].Get());ctx->End(cost.interval.Get());cost.finish();
        if(r<2)continue;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq{};
        require(ctx->GetData(cost.interval.Get(),&freq,sizeof freq,0)==S_OK && !freq.Disjoint && freq.Frequency,
                "Invalid continuation frequency");
        UINT64 ticks[5]{};
        for(UINT k=0;k<5;++k)
            require(ctx->GetData(cost.stamp[k].Get(),&ticks[k],sizeof(UINT64),0)==S_OK &&
                    (!k || ticks[k]>=ticks[k-1]),"Invalid continuation timestamp");
        UINT64 split=ticks[3];
        if(a!=Control)require(ctx->GetData(probe.split.Get(),&split,sizeof split,0)==S_OK &&
                              split>=ticks[2] && split<=ticks[3],"Invalid split timestamp");
        const double ms=1000./double(freq.Frequency);
        auto& t=times[a];
        t.full.push_back((ticks[4]-ticks[0])*ms);t.first.push_back((ticks[2]-ticks[1])*ms);
        t.whole.push_back((split-ticks[2])*ms);t.extra.push_back((ticks[3]-split)*ms);
        t.residual.push_back((ticks[3]-ticks[2])*ms);
        t.issue.push_back(std::chrono::duration<double,std::milli>(end-begin).count());
    }
    auto quantile=[](std::vector<double>& v,unsigned p=50) {
        std::sort(v.begin(),v.end());return v[(v.size()-1)*p/100];
    };
    const auto reference=quantile(times[Control].full);
    auto owners=[&] {
        ComPtr<ID3D11Texture2D> tex;
        check(probe.owners.As(&tex),"Continuation owner texture");
        return cost.image(tex.Get());
    };
    // Compare the ordinary first pass before any later draw can hide
    // an overwrite. Every marked pixel must still have its original RGBA.
    source.reset(ctx,target);probe.begin(Bare);draw();cost.finish();
    const auto untouched=cost.image(target.color.Get());
    require(depthRead.readDepth(cost,w,h)==binary,"Original first-pass mask was unstable");
    // An untimed omission verifies sensitivity. Its differences from the
    // final image must all lie on classified pixels.
    source.reset(ctx,target);probe.begin(Omit,true);draw();cost.finish();
    const auto omitted=cost.image(target.color.Get()),omitZ=cost.image(target.z.Get()),omitOwner=owners();
    const auto classified=depthRead.readDepth(cost,w,h);
    residual_light::Footprint coverage(w,h);
    UINT changed=0,badOmit=0,badClass=0,badBackground=0;
    for(UINT i=0;i<w*h;++i) {
        const bool selected=classified[i]==route;
        if(selected)coverage.add(i%w,i/w,w);
        if(selected && untouched[i]!=omitted[i]) {
            if(!badBackground)std::fprintf(stderr,"Pose %u provisional color changed (%u,%u) %08x/%08x\n",
                                             id,i%w,i/w,untouched[i],omitted[i]);
            ++badBackground;
        }
        if(omitted[i]!=color[i]) {++changed;badOmit+=!selected;}
        badOmit+=omitZ[i]!=z[i];
        badClass+=(binary[i]!=0 && binary[i]!=65535) ||
                  (selected?binary[i]!=0 || omitOwner[i] || !z[i] || z[i]>0x3f800000u:classified[i]!=binary[i]);
    }
    bool ok=!badOmit && !badClass && !badBackground;
    std::vector<uint32_t> splitColor,splitZ,splitOwner;
    std::vector<uint16_t> splitMask;
    UINT64 control{};
    for(unsigned a=0;a<3;++a) {
        source.reset(ctx,target);probe.begin(Arm(a),true);draw();cost.finish();
        const UINT64 passed=(carry && a)?0:readCoverage(ctx,probe.ordinary.Get(),id,names[a],"whole");
        const UINT64 resumed=a?readCoverage(ctx,probe.routed.Get(),id,names[a],"routed"):0;
        if(!a)control=passed;
        auto rgba=cost.image(target.color.Get()),depth=cost.image(target.z.Get()),owner=owners();
        auto mask=depthRead.readDepth(cost,w,h);
        UINT badColor=0,badZ=0,badOwner=0,badMask=0;
        UINT completed=0,deferred=0,foreground=0,versusZ=0,versusOwner=0,versusMask=0;
        ColorDifference original,versusSplit;
        for(UINT i=0;i<w*h;++i) {
            // The third code is deliberately private, read only here and
            // cleared unconditionally before the next eye. Check *both*
            // exact code identity and the original binary mask (route=0).
            const bool wrongMask=mask[i]!=(a?classified[i]:binary[i]) ||
                                 (mask[i]==route?0:mask[i])!=binary[i];
            if(!badColor && !badZ && !badOwner && !badMask && (rgba[i]!=color[i] || depth[i]!=z[i] ||
                    owner[i]!=omitOwner[i] || wrongMask))
                std::fprintf(stderr,"Pose %u %s first mismatch (%u,%u) RGBA %08x/%08x Z %08x/%08x "
                             "owner %08x/%08x D16 %u/%u\n",id,names[a],i%w,i/w,color[i],rgba[i],z[i],depth[i],
                             omitOwner[i],owner[i],unsigned(binary[i]),unsigned(mask[i]));
            if(trace && rgba[i]!=color[i] && badColor<16)
                std::fprintf(stderr,"Pose %u %s mismatch (%u,%u) RGBA %08x/%08x branch 0x%04x\n",
                             id,names[a],i%w,i/w,color[i],rgba[i],unsigned(why[i]));
            if(rgba[i]!=color[i]) {
                original.add(color[i],rgba[i]);
                completed+=binary[i]==65535;
                deferred+=classified[i]==route;
                foreground+=trace && why[i]!=65535 && (why[i]&8192u)!=0;
            }
            if(a==Continue) {
                if(!versusSplit.count && rgba[i]!=splitColor[i])
                    std::fprintf(stderr,"Pose %u split/continue mismatch (%u,%u) %08x/%08x D16 %u\n",
                                 id,i%w,i/w,splitColor[i],rgba[i],unsigned(mask[i]));
                versusSplit.add(splitColor[i],rgba[i]);
                versusZ+=splitZ[i]!=depth[i];versusOwner+=splitOwner[i]!=owner[i];versusMask+=splitMask[i]!=mask[i];
            }
            badColor+=rgba[i]!=color[i];badZ+=depth[i]!=z[i];badOwner+=owner[i]!=omitOwner[i];badMask+=wrongMask;
        }
        if(a==Split) {
            splitColor=std::move(rgba);splitZ=std::move(depth);splitOwner=std::move(owner);splitMask=std::move(mask);
        }
        if(a==Continue && carry && versusSplit.count && std::getenv("GW2VR_COST_CONTINUATION_INSPECT")) {
            const auto it=std::mismatch(splitColor.begin(),splitColor.end(),rgba.begin());
            const UINT index=UINT(it.first-splitColor.begin());
            inspectDifference(cost,id,w,h,index,splitColor[index],rgba[index],probe,source,target,draw);
        }
        // A non-independent water defer may itself discard in the whole
        // shader. With all defers routed, count accepted samples in both
        // whole and continuation against the actual ordinary pass.
        const unsigned badPasses=passed+resumed!=control || resumed>(a?coverage.count:0u) ||
                                  (!carry && a && resumed!=coverage.count) || control>pending;
        auto& t=times[a];
        const double median=quantile(t.full),p90=quantile(t.full,90);
        std::printf("%u,%u,%u,%u,%s,%s,%u,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.4f,"
                    "%u,%u,%u,%llu,%llu,%u,%u,%u,%u,%u,%u,%u,%u",
                    id,w,h,probe.path,general?"carry-general":carry?"carry":interior?"interior":"all",
                    names[a],count,median,quantile(t.first),
                    quantile(t.whole),quantile(t.extra),quantile(t.residual),quantile(t.issue),p90,
                    median>0?reference/median:0.,pending,coverage.count,coverage.quads*4,passed,resumed,changed,
                    badColor,badZ,badOwner,badMask,badClass,badPasses,badOmit);
        std::printf(",%u,%u,%u,%u,%u,%u,%d,%u",original.peak[0],original.peak[1],original.peak[2],original.peak[3],
                    completed,deferred,trace?int(foreground):-1,badBackground);
        if(a==Continue)
            std::printf(",%u,%u,%u,%u,%u,%u,%u,%u\n",versusSplit.count,versusSplit.peak[0],versusSplit.peak[1],
                        versusSplit.peak[2],versusSplit.peak[3],versusZ,versusOwner,versusMask);
        else std::puts(",,,,,,,,");
        ok&=!badColor && !badZ && !badOwner && !badMask && !badPasses &&
            !versusSplit.count && !versusZ && !versusOwner && !versusMask;
    }
    if(carry && std::getenv("GW2VR_COST_CONTINUATION_MATERIALS"))
        ok&=varyMaterials(cost,id,w,h,base,probe,source,target,depthRead,draw);
    return ok;
}
} // namespace light_continuation
