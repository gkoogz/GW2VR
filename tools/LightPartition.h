#pragma once
#ifndef GW2VR_TEST_SPARSE_LIGHT
#error "For the offline LightingCost harness only"
#endif

// --partition repeats pose ...  Split only LIGHT_FIRST, at the *actual*
// post-recovery D32 value. Keep the original D16 ALWAYS completion mark,
// EQUAL residual draw, viewport, blend, history, winner and source resources.
// Both first programs write 1 only on success. An early discard leaves the
// original residual program to decide. Neither shader can write the other's
// pixels. The half-grid solver and pose transport are outside this trial.
namespace light_partition {
using sparse_light::Target;
using sparse_light::recover::Upload;
// Deliberately wrong output in a local timing fixture only. Ask how
// much could be saved if a class of unfinished pixels cost nothing.
enum class Bound { None, Matched, All, Fine };
inline Bound omit{};

inline size_t where(const std::string& s,const char* text,size_t from) {
    const auto at=s.find(text,from);
    if(at==std::string::npos)throw std::runtime_error(std::string("First-light source changed: ")+text);
    return at;
}
inline ID3DBlob* program(bool sky,bool before) {
    // The recorded-pose harness creates a new device for each input. Only
    // the process-local, device-independent shader bytecode is reusable.
    static ComPtr<ID3DBlob> cache[2][2];
    auto& code=cache[sky][before];
    if(code)return code.Get();
    std::string s=LitStereo::sparseShaderSource();
    const auto eye=where(s,"float4 lightEye(float4 p)",0);
    constexpr auto sample="float d=nativeDepth.Load(int3(int2(p.xy),0));";
    const auto start=where(s,sample,eye);
    const auto entry=where(s,"LightFirst ps(float4 p:",start);
    const auto load=where(s,"loadSkyCurve();",entry);
    if(sky) {
        // Preserve the complete clear-ray logic. A replay hole can be
        // covered by a source surface, an angular sky or neither.
        s.insert(load,"if(nativeDepth.Load(int3(int2(p.xy),0))!=0) {discard;return (LightFirst)0;}\n    ");
        s.replace(start,std::strlen(sample),"const float d=0;");
    } else {
        // With holesOnly and separation, a positive d can never run
        // resolveScene or the d==0 sky branches. Keep water in the general
        // permutation. In opaque-before-refraction the distant horizon is
        // the only remaining user of the seven display curve coefficients.
        if(before) {
            s.erase(load,std::strlen("loadSkyCurve();"));
            const auto horizon=where(s,"float3 rgb=skyScene(lerp(",where(s,"float4 distantLight(",0));
            require(horizon<eye,"unexpected distant-light placement");
            s.insert(horizon,"loadSkyCurve();\n            ");
        }
        const auto d=where(s,sample,where(s,"float4 lightEye(float4 p)",0));
        const auto body=where(s,"float3 surfacePos=origin+(.08/d)*ray;",d);
        const auto air=where(s,"if((flags&8u)!=0)",body);
        const auto behind=where(s,"behindCamera=z<=.01",air);
        // No aerial tint when holesOnly. Discard at the wrapper boundary
        // too so the general program never fetches the curve on sky.
        s.erase(air,behind-air);
        s.replace(d,body-d,R"hlsl(
    float d=nativeDepth.Load(int3(int2(p.xy),0));
    if(!(d>0 && d<=1)) {discard;return 0;}
    float2 uv=0;
    float z=0;
    const bool reconstructed=false;
    bool behindCamera=false;
    {
        )hlsl");
        if(!before) {
            const auto wrapper=where(s,"LightFirst ps(float4 p:",0);
            const auto curve=where(s,"loadSkyCurve();",wrapper);
            s.insert(curve,"float solidZ=nativeDepth.Load(int3(int2(p.xy),0));\n    "
                "if(!(solidZ>0 && solidZ<=1)) {discard;return (LightFirst)0;}\n    ");
        }
    }
    const D3D_SHADER_MACRO macros[]={{"BEFORE_REFRACTION","1"},{"LIGHT_FIRST","1"},{nullptr,nullptr}};
    ComPtr<ID3DBlob> errors;
    if(FAILED(vr::cache::exact(s.data(),s.size(),"LitStereo",macros+(before?0:1),nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors)))
        throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"Partition PS");
    return code.Get();
}

// For measured receivers the first archive lookup happens at level 2.
// If level 0 completes with no reserve, level 1 exits before that lookup.
// Reuse the exact loop and finishing math from the reference shader.
inline void fineCandidate(std::string& s) {
    const auto eye=where(s,"float4 lightEye(float4 p)",0);
    const auto relight=where(s,"float3 relight(Receiver",0);
    const auto row=where(s,"int2 corner=int2(floor(center))-1;",relight);
    const auto done=where(s,"} else {",row);
    const auto finish=where(s,"float3 residual=exposure-knownPoint.rgb;",done);
    const auto tail=where(s,"\n}",finish);
    const auto test=where(s,"if(needsEstimate && then.a<=0) {discard;return 0;}",eye);
    const auto path=where(s,"#ifndef LIGHT_FIRST",test);
    std::string helper=R"hlsl(
bool fineLight(Receiver r,float3 raw,out float3 estimate,out float supported) {
    estimate=0;
    supported=0;
    float2 boundary=lightBoundary(r.hit);
    if(boundary.x>=1 || smoothstep(.08,.18,r.incidence)!=1) return false;
    float2 center=clamp(r.cell,0,fieldSize()-1);
    if(any(r.cell!=center)) return false;
    const float angleTolerance=.024;
    float4 sum=0,extra=0,knownPoint=0;
    )hlsl"+s.substr(row,done-row)+R"hlsl(
    float confidence=smoothstep(0,.62,sum.w);
    float remaining=1-confidence;
    if(!(remaining<.001)) return false;
    supported=1-remaining;
    float normalizer=confidence/max(sum.w,1.e-6);
    float3 exposure=sum.rgb*normalizer;
    float4 ambient=extra*normalizer;
    )hlsl";
    const auto result=where(s,"return saturate(exposed",finish);
    require(result<tail,"Missing local lighting tail");
    helper+=s.substr(finish,result-finish)+"estimate="+s.substr(result+7,tail-result-7)+"\n    return true;\n}\n";
    s.insert(path,R"hlsl(
#ifdef LIGHT_FIRST
            float supported;
            if(!fineLight(r,plain,extension,supported)) {discard;return 0;}
            coarse=max(missing,coarse*supported);
#endif
)hlsl");
    s.replace(test,sizeof("if(needsEstimate && then.a<=0) {discard;return 0;}")-1,R"hlsl(
        if(needsEstimate && then.a<=0 &&
           !(matched && independent && !measuredSheet && inside(uv) && z>.08 &&
             dot(r.hit,r.hit)<=.0196*zFar*zFar)) {discard;return 0;}
)hlsl");
    s.insert(relight,helper);
}
inline ComPtr<ID3D11PixelShader> firstProgram(ID3D11Device* device,bool before) {
    std::string s=LitStereo::sparseShaderSource();
    constexpr char test[]="if(needsEstimate && then.a<=0) {discard;return 0;}";
    const auto at=where(s,test,where(s,"float4 lightEye(float4 p)",0));
    if(omit==Bound::Fine)fineCandidate(s);
    else s.replace(at,sizeof(test)-1,omit==Bound::All ?
        "if(needsEstimate && then.a<=0) return 0;" :
        "if(needsEstimate && then.a<=0) {if(matched && independent) return 0; discard;return 0;}");
    const D3D_SHADER_MACRO macros[]={{"BEFORE_REFRACTION","1"},{"LIGHT_FIRST","1"},{nullptr,nullptr}};
    ComPtr<ID3DBlob> code,errors;
    if(FAILED(vr::cache::exact(s.data(),s.size(),"LitStereo",macros+(before?0:1),nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors)))
        throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"Omission PS");
    ComPtr<ID3D11PixelShader> ps;
    check(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps),"Omission PS");
    return ps;
}

// Restrict the full and residual programs to the same detail experiment.
// The no-detail arm measures a cost bound only, never a fallback for play.
enum class Detail { Native, None, Unroll, SkipZero, Surface };
inline Detail detail=Detail::Native;
inline const char* detailName() {
    switch(detail) {
        case Detail::None:return "omit";
        case Detail::Unroll:return "unroll";
        case Detail::SkipZero:return "zero";
        case Detail::Surface:return "surface";
        default:return "native";
    }
}
inline ComPtr<ID3D11PixelShader> detailProgram(ID3D11Device* device,bool before,bool first) {
    std::string s=LitStereo::sparseShaderSource();
    const auto begin=where(s,"float3 fineTexture(int2 at,",0);
    const auto end=where(s,"\n}",begin);
    auto edit=[&](const char* old,const char* replacement){
        const auto at=where(s,old,begin);
        require(at<end,"Detail edit outside function");
        s.replace(at,std::strlen(old),replacement);
    };
    if(detail==Detail::None) {
        const auto body=where(s,"{",begin)+1;
        s.replace(body,end-body,"return 1;");
    } else if(detail==Detail::Unroll) {
        edit("const bool fewer=(flags&67108864u)!=0;","const bool fewer=true;");
        edit("[loop] for(int i=0;i<(fewer?2:3);++i)","[unroll] for(int i=0;i<2;++i)");
    } else if(detail==Detail::SkipZero) {
        edit("mean+=w*eyeMaterial.SampleLevel","[branch] if(w>0) mean+=w*eyeMaterial.SampleLevel");
    }
    D3D_SHADER_MACRO macros[3]{};
    unsigned n=0;
    if(before)macros[n++]={"BEFORE_REFRACTION","1"};
    if(first)macros[n++]={"LIGHT_FIRST","1"};
    ComPtr<ID3DBlob> code,errors;
    if(FAILED(vr::cache::exact(s.data(),s.size(),"LitStereo",n?macros:nullptr,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors)))
        throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"Detail PS");
    ComPtr<ID3D11PixelShader> ps;
    check(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps),"Detail program");
    return ps;
}

struct Probe final : LitStereo::SparseProbe {
    ComPtr<ID3D11PixelShader> sky,solid;
    ComPtr<ID3D11PixelShader> residual;
    ComPtr<ID3D11Resource> marks,owners;
    ID3D11Query* start{},*middle{},*second{},*end{};
    std::array<uint8_t,576> constants{};
    bool ready{},split{},capture{},armed{},complete{};
    UINT path{},calls{};
    void prepare(ID3D11Device* device) {
        require(ready,"Missing stock lighting path");
        if(detail==Detail::Surface)return; // Exercise the renderer's actual dispatch and baked programs.
        if(detail!=Detail::Native) {
            solid=detailProgram(device,(path&1u)!=0,true);
            residual=detailProgram(device,(path&1u)!=0,false);
            return;
        }
        if(omit!=Bound::None) {
            solid=firstProgram(device,(path&1u)!=0);
            return;
        }
        auto make=[&](bool clear,ComPtr<ID3D11PixelShader>& ps) {
            auto* blob=program(clear,(path&1u)!=0);
            check(device->CreatePixelShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&ps),"Partition PS");
        };
        make(true,sky);make(false,solid);
    }
    void begin(bool candidate,bool snapshot) {
        split=candidate;capture=snapshot;armed=complete=false;calls=0;
    }
    void recovered(ID3D11DeviceContext*,ID3D11ShaderResourceView* winners,bool,
                   const void* data,UINT bytes) override {
        require(data && bytes==constants.size() && winners,"Partition needs dense recovery");
        UINT flags{};
        std::memcpy(&flags,static_cast<const uint8_t*>(data)+72,sizeof flags);
        constexpr UINT needed=16u|256u|512u|1024u|8192u;
        require((flags&needed)==needed && !(flags&(8u|128u)),"Unexpected partition lighting flags");
        if(detail!=Detail::Native && detail!=Detail::Surface)
            require((flags&4u) && (flags&67108864u),"Need softened eight-tap material");
        if(!ready)std::memcpy(constants.data(),data,bytes);
        else require(!std::memcmp(constants.data(),data,bytes),"Lighting parameters changed during comparison");
        if(capture)winners->GetResource(owners.ReleaseAndGetAddressOf());
        armed=true;
    }
    bool shade(ID3D11DeviceContext* ctx) noexcept override {
        if(!armed || calls>=2)return false;
        if(++calls==1) {
            if(start)ctx->End(start);
            if(split && detail!=Detail::Surface) {
                if(sky) {
                    ctx->PSSetShader(sky.Get(),nullptr,0);
                    ctx->Draw(3,0);
                }
                if(middle)ctx->End(middle);
                ctx->PSSetShader(solid.Get(),nullptr,0);
            } else if(middle)ctx->End(middle);
            ctx->Draw(3,0);
        } else {
            if(second)ctx->End(second);
            if(split && residual)ctx->PSSetShader(residual.Get(),nullptr,0);
            // The renderer has already installed the ordinary residual
            // program and set EQUAL against the same completion buffer.
            ctx->Draw(3,0);
            if(end)ctx->End(end);
        }
        return true;
    }
    void lit(ID3D11DeviceContext*,ID3D11DepthStencilView* rest,UINT current,bool valid) override {
        require(valid && armed && calls==2 && rest && (current&128u),"Expected warmed two-pass direct light");
        require(!ready || path==current,"Lighting path or history changed");
        path=current;ready=true;armed=false;complete=true;
        if(capture)rest->GetResource(marks.ReleaseAndGetAddressOf());
    }
};

struct Images {
    std::vector<uint32_t> color,depth,owners;
    std::vector<uint16_t> marks;
    template<class Harness>
    void read(Harness& cost,Target& to,const Probe& probe,UINT w,UINT h) {
        // All readback and staging is outside timing. In particular D16 is
        // a shared scratch attachment, so read it before the next draw.
        color=cost.image(to.color.Get());depth=cost.image(to.z.Get());
        ComPtr<ID3D11Texture2D> winning,done,stage;
        check(probe.owners.As(&winning),"Partition winner texture");
        owners=cost.image(winning.Get());
        check(probe.marks.As(&done),"Partition completion texture");
        D3D11_TEXTURE2D_DESC d{};done->GetDesc(&d);
        require(d.Width==w && d.Height==h && d.Format==DXGI_FORMAT_D16_UNORM && d.MipLevels==1 &&
            d.ArraySize==1 && d.SampleDesc.Count==1,"Unexpected D16 completion layout");
        d.Usage=D3D11_USAGE_STAGING;d.BindFlags=d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        d.Format=DXGI_FORMAT_R16_TYPELESS;
        check(cost.device->CreateTexture2D(&d,nullptr,&stage),"Partition D16 staging");
        cost.ctx->CopyResource(stage.Get(),done.Get());
        cost.finish();
        marks.resize(size_t(w)*h);
        D3D11_MAPPED_SUBRESOURCE m{};
        check(cost.ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&m),"Partition completion readback");
        for(UINT y=0;y<h;++y)std::memcpy(marks.data()+size_t(w)*y,
            static_cast<const uint8_t*>(m.pData)+size_t(y)*m.RowPitch,w*2);
        cost.ctx->Unmap(stage.Get(),0);
        require(color.size()==marks.size() && depth.size()==marks.size() && owners.size()==marks.size(),
                "Partition image size mismatch");
    }
};

struct Clocked {double total{},issue{},first{},sky{},second{};};
inline void header() {
    if(detail!=Detail::Native) {
        std::puts("pose,w,h,clock,samples,path,detail,stock_ms,trial_ms,stock_first_ms,trial_first_ms,"
                  "stock_second_ms,trial_second_ms,changed_px,over_one,max_code,abs_rgb,bad_alpha,bad_marks,bad_z,bad_owners,bad_repeat");
        return;
    }
    if(omit!=Bound::None) {
        std::puts("pose,w,h,clock,samples,path,experiment,stock_ms,trial_ms,stock_first_ms,trial_first_ms,"
                  "stock_second_ms,trial_second_ms,pending_px,remaining_px,quads_before,quads_after,"
                  "groups_before,groups_after,changed_px,unintended_rgba,unintended_marks,bad_z,bad_owners,bad_repeat");
        return;
    }
    std::puts("pose,w,h,clock,samples,path,stock_ms,split_ms,stock_first_ms,sky_ms,solid_ms,"
              "stock_second_ms,split_second_ms,stock_issue_ms,split_issue_ms,clear_px,invalid_px,"
              "winner_px,pending_px,bad_marks,bad_rgba,bad_z,bad_winners,bad_repeat,bad_stress");
}

template<class Harness>
bool run(Harness& cost,unsigned id,unsigned count,UINT w,UINT h,const Sample& scene,const Eye& eye,
         LitStereo::Layer layer,const sparse_light::Pixels& base) {
    require(w && h && count && base.c.size()==size_t(w)*h && base.z.size()==base.c.size() &&
            (base.n.empty() || base.n.size()==base.c.size()),"Missing partition test attachments");
    const bool gpu=bool(cost.interval);
    auto* ctx=cost.ctx.Get();
    auto& light=cost.candidate;
    Target a(cost,w,h,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB),b(cost,w,h,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    Upload source(cost,w,h,base);
    Probe probe;
    const auto draw=[&](Target& to,const Upload& input,Probe* hooks) {
        light.selectCover(0,nullptr);
        light.sparseProbe=hooks;
        using namespace vr::surface_light;
        const bool before=layer==LitStereo::Layer::OpaqueBeforeRefraction;
        const bool trial=hooks && hooks->split && detail==Detail::Surface;
        const auto used=hits[before];
        struct Reset {
            LitStereo& light;bool saved;
            ~Reset(){light.sparseProbe=nullptr;vr::surface_light::enabled=saved;}
        } reset{light,enabled};
        enabled=trial;
        require(light.draw(ctx,to.rt.Get(),w,h,eye,scene,to.readZ.Get(),true,false,true,false,true,
                to.depth.Get(),true,0,layer,{},{},input.direction.Get()) &&
                light.denseActive() && (!hooks || hooks->complete),"Partition draw failed");
        require(hits[before]-used==unsigned(trial),"Unexpected surface route or fallback");
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    };
    source.reset(ctx,a);draw(a,source,nullptr); // generate the real half estimates once
    source.reset(ctx,a);probe.begin(false,false);draw(a,source,&probe);
    probe.prepare(cost.device.Get());
    ComPtr<ID3D11Query> between;
    if(gpu) {
        const D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP,0};
        check(cost.device->CreateQuery(&q,&between),"Sky/solid timestamp");
        probe.start=cost.stamp[1].Get();probe.middle=between.Get();
        probe.second=cost.stamp[2].Get();probe.end=cost.stamp[3].Get();
    }
    Clocked times[2]{};
    for(UINT r=0;r<count+2;++r)for(UINT arm=0;arm<2;++arm) {
        const UINT split=arm^(r&1u);
        auto& to=split?b:a;
        source.reset(ctx,to);cost.finish();
        probe.begin(split!=0,false);
        const auto start=Clock::now();
        if(gpu){ctx->Begin(cost.interval.Get());ctx->End(cost.stamp[0].Get());}
        draw(to,source,&probe);
        if(gpu){ctx->End(cost.stamp[4].Get());ctx->End(cost.interval.Get());}
        const auto issue=Clock::now();
        cost.finish();
        if(r<2)continue;
        auto& t=times[split];
        t.issue+=std::chrono::duration<double,std::milli>(issue-start).count();
        if(gpu) {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq{};
            require(ctx->GetData(cost.interval.Get(),&freq,sizeof freq,0)==S_OK &&
                    !freq.Disjoint && freq.Frequency,"Invalid partition clock");
            UINT64 stamp[5]{},mid{};
            for(UINT j=0;j<5;++j)require(ctx->GetData(cost.stamp[j].Get(),&stamp[j],sizeof(UINT64),0)==S_OK &&
                            (!j || stamp[j]>=stamp[j-1]),"Missing partition timestamp");
            require(ctx->GetData(between.Get(),&mid,sizeof mid,0)==S_OK && mid>=stamp[1] && mid<=stamp[2],
                    "Missing sky timestamp");
            const double ms=1000./double(freq.Frequency);
            t.total+=(stamp[4]-stamp[0])*ms;t.first+=(stamp[2]-stamp[1])*ms;
            t.sky+=(mid-stamp[1])*ms;t.second+=(stamp[3]-stamp[2])*ms;
        } else t.total+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    }
    probe.start=probe.middle=probe.second=probe.end=nullptr;
    const auto capture=[&](Images& out,Target& target,const Upload& input,bool split) {
        input.reset(ctx,target);probe.begin(split,true);draw(target,input,&probe);
        out.read(cost,target,probe,w,h);
    };
    Images stock,split;
    capture(stock,a,source,false);capture(split,b,source,true);
    UINT clear=0,invalid=0,winners=0,pending=0,badMarks=0,badColor=0,badDepth=0,badOwners=0;
    residual_light::Footprint original(w,h),remaining(w,h);
    UINT outside=0,backwards=0;
    UINT overOne=0,worst=0,alpha=0;
    uint64_t totalError=0;
    for(size_t i=0;i<stock.color.size();++i) {
        require((!stock.marks[i] || stock.marks[i]==65535) && (!split.marks[i] || split.marks[i]==65535),
                "Nonbinary partition mark");
        float d;std::memcpy(&d,&stock.depth[i],4);
        clear+=d==0;invalid+=!(d>=0 && d<=1);winners+=stock.owners[i]!=0;pending+=stock.marks[i]==0;
        badMarks+=stock.marks[i]!=split.marks[i];badColor+=stock.color[i]!=split.color[i];
        badDepth+=stock.depth[i]!=split.depth[i];badOwners+=stock.owners[i]!=split.owners[i];
        if(detail!=Detail::Native && stock.color[i]!=split.color[i]) {
            UINT error=0;
            for(unsigned shift:{0u,8u,16u}) {
                const auto e=UINT(std::abs(int(stock.color[i]>>shift&255u)-int(split.color[i]>>shift&255u)));
                error=std::max(error,e);totalError+=e;
            }
            worst=std::max(worst,error);overOne+=error>1;
            alpha+=(stock.color[i]>>24)!=(split.color[i]>>24);
        }
        if(omit!=Bound::None) {
            if(!stock.marks[i])original.add(UINT(i%w),UINT(i/w),w);
            if(!split.marks[i])remaining.add(UINT(i%w),UINT(i/w),w);
            backwards+=stock.marks[i] && !split.marks[i];
            outside+=stock.color[i]!=split.color[i] && stock.marks[i]==split.marks[i];
        }
    }
    auto differences=[](const Images& x,const Images& y) {
        UINT n=0;
        for(size_t i=0;i<x.marks.size();++i)
            n+=x.marks[i]!=y.marks[i] || x.color[i]!=y.color[i] ||
               x.depth[i]!=y.depth[i] || x.owners[i]!=y.owners[i];
        return n;
    };
    capture(split,a,source,false);
    const UINT repeat=differences(stock,split);
    if(detail!=Detail::Native) {
        const auto& x=times[0];const auto& y=times[1];
        std::printf("%u,%u,%u,%s,%u,%u,%s,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,"
                    "%u,%u,%u,%llu,%u,%u,%u,%u,%u\n",id,w,h,gpu?"gpu":"wall",count,probe.path,
                    detailName(),x.total/count,y.total/count,gpu?x.first/count:-1.,gpu?y.first/count:-1.,
                    gpu?x.second/count:-1.,gpu?y.second/count:-1.,badColor,overOne,worst,
                    static_cast<unsigned long long>(totalError),alpha,badMarks,badDepth,badOwners,repeat);
        return (detail==Detail::None || !badColor) && !alpha && !badMarks && !badDepth && !badOwners && !repeat;
    }
    if(omit!=Bound::None) {
        const auto& x=times[0];const auto& y=times[1];
        std::printf("%u,%u,%u,%s,%u,%u,%s,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,"
                    "%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",id,w,h,gpu?"gpu":"wall",count,probe.path,
                    omit==Bound::Fine?"fine":omit==Bound::All?"omitAll":"omitMatched",x.total/count,y.total/count,
                    gpu?x.first/count:-1.,gpu?y.first/count:-1.,gpu?x.second/count:-1.,gpu?y.second/count:-1.,
                    original.count,remaining.count,original.quads,remaining.quads,original.groups,remaining.groups,
                    badColor,outside,backwards,badDepth,badOwners,repeat);
        if(omit==Bound::Fine)return badMarks && !badColor && !backwards && !badDepth && !badOwners && !repeat;
        // A bound is useful only if it actually changed the picture.
        return badColor && badMarks && !outside && !backwards && !badDepth && !badOwners && !repeat;
    }
    // Optional guard test only. Perturb a small patch of depth bytes while
    // holding the previously generated estimates identical in both draws.
    int stress=-1;
    if(const char* flag=std::getenv("GW2VR_SPARSE_STRESS");flag && std::strcmp(flag,"0")) {
        auto edited=base;
        constexpr uint32_t bits[]{0,0x80000000u,0x3f800000u,0x3f800001u,0xbf800000u,0x7fc00000u,0x7f800000u};
        for(UINT y=0;y<std::min(h,32u);++y)for(UINT x=0;x<std::min(w,64u);++x)
            edited.z[size_t(y)*w+x]=bits[(x+y)%std::size(bits)];
        Upload changed(cost,w,h,edited);
        capture(stock,a,changed,false);capture(split,b,changed,true);
        stress=int(differences(stock,split));
    }
    const auto& x=times[0];const auto& y=times[1];
    std::printf("%u,%u,%u,%s,%u,%u,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,"
        "%u,%u,%u,%u,%u,%u,%u,%u,%u,%d\n",id,w,h,gpu?"gpu":"wall",count,probe.path,
        x.total/count,y.total/count,gpu?x.first/count:-1.,gpu?y.sky/count:-1.,gpu?(y.first-y.sky)/count:-1.,
        gpu?x.second/count:-1.,gpu?y.second/count:-1.,x.issue/count,y.issue/count,
        clear,invalid,winners,pending,badMarks,badColor,badDepth,badOwners,repeat,stress);
    return !badMarks && !badColor && !badDepth && !badOwners && !repeat && stress<=0;
}
} // namespace light_partition
