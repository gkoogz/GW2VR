#pragma once
#ifndef GW2VR_TEST_SPARSE_LIGHT
#error "Offline lighting harness only"
#endif

// The leading pass clears and writes a binary D16 value. Both fullscreen
// vertex shaders put z=0 at every sample, so 0==z is the same test as
// 0>=z. Test the two predicates and forced early depth independently.
// A fifth variant reads a copy and branches before the expensive code.
// Only the second, depth-read-only pass is eligible for these changes.
namespace light_completion {
using sparse_light::Target;
using Image=sparse_light::recover::Image;
enum Arm { Ordinary, GreaterEqual, Early, EarlyGreater, Explicit, Count };
constexpr const char* names[]={"control","gequal","early","early_gequal","explicit"};
struct Probe final : LitStereo::SparseProbe {
    ComPtr<ID3D11DepthStencilState> gequal;
    ComPtr<ID3D11PixelShader> early,manual;
    ComPtr<ID3D11Query> stats,passed;
    ID3D11Query* stamps[3]{};
    ComPtr<ID3D11Resource> marks;
    Image shadow;
    Arm mode{};
    UINT path{},calls{};
    bool armed{},good{},census{},done{};
    std::array<unsigned char,576> constants{};
    static ComPtr<ID3D11PixelShader> shader(ID3D11Device* device,bool opaque,bool explicitLoad) {
        std::string src=LitStereo::sparseShaderSource();
        const std::string signature="LightWhole ps(float4 p:SV_Position) {";
        const auto at=src.find(signature);
        require(at!=std::string::npos && src.find(signature,at+1)==std::string::npos,"Whole shader entry moved");
        if(explicitLoad) {
            src.insert(at+signature.size(),"\n[branch] if(doneField.Load(int3(p.xy,0))) discard;\n");
            src.insert(at,"Texture2D<uint> doneField:register(t124);\n");
        } else src.insert(at,"[earlydepthstencil]\n");
        const D3D_SHADER_MACRO before[]={{"BEFORE_REFRACTION","1"},{nullptr,nullptr}};
        ComPtr<ID3DBlob> code,err;
        if(FAILED(vr::cache::exact(src.data(),src.size(),"Completion",opaque?before:nullptr,nullptr,"ps","ps_5_0",
                       D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&err)))
            throw std::runtime_error(err?static_cast<const char*>(err->GetBufferPointer()):"Completion shader");
        ComPtr<ID3D11PixelShader> ps;
        check(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps),"Completion PS");
        return ps;
    }
    template<class Harness>
    void make(Harness& cost,UINT w,UINT h) {
        auto* device=cost.device.Get();
        require(done,"No reference draw");
        early=shader(device,(path&1)!=0,false);
        manual=shader(device,(path&1)!=0,true);
        shadow.make(cost,w,h,DXGI_FORMAT_R16_TYPELESS,DXGI_FORMAT_R16_UINT);
        D3D11_DEPTH_STENCIL_DESC ds{};
        ds.DepthEnable=TRUE;
        ds.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
        ds.DepthFunc=D3D11_COMPARISON_GREATER_EQUAL;
        check(device->CreateDepthStencilState(&ds,&gequal),"Completion read-only state");
        D3D11_QUERY_DESC q{D3D11_QUERY_PIPELINE_STATISTICS};
        check(device->CreateQuery(&q,&stats),"Completion invocation count");
        q.Query=D3D11_QUERY_OCCLUSION;
        check(device->CreateQuery(&q,&passed),"Completion coverage");
    }
    void begin(Arm next,bool observe=false,ID3D11Query* a=nullptr,ID3D11Query* b=nullptr,ID3D11Query* c=nullptr) {
        mode=next;armed=false;calls=0;done=false;census=observe;
        stamps[0]=a;stamps[1]=b;stamps[2]=c;
    }
    void recovered(ID3D11DeviceContext*,ID3D11ShaderResourceView* winners,bool,
                   const void* data,UINT bytes) override {
        require(winners && bytes==constants.size(),"Completion probe requires recovery");
        if(!good)std::memcpy(constants.data(),data,bytes);
        else require(!std::memcmp(constants.data(),data,bytes),"Lighting constants changed between trials");
        armed=true;
    }
    bool shade(ID3D11DeviceContext* ctx) noexcept override {
        if(!armed || calls>=2)return false;
        if(stamps[calls])ctx->End(stamps[calls]);
        if(++calls==1) {ctx->Draw(3,0);return true;}
        if(mode==GreaterEqual || mode==EarlyGreater)ctx->OMSetDepthStencilState(gequal.Get(),0);
        if(mode==Early || mode==EarlyGreater)ctx->PSSetShader(early.Get(),nullptr,0);
        if(mode==Explicit) {
            ID3D11RenderTargetView* targets[2]{};
            ctx->OMGetRenderTargets(2,targets,nullptr);
            ctx->OMSetRenderTargets(2,targets,nullptr);
            for(auto* t:targets)if(t)t->Release();
            shadow.copy(ctx,marks.Get());
            ctx->PSSetShaderResources(124,1,shadow.view.GetAddressOf());
            ctx->PSSetShader(manual.Get(),nullptr,0);
        }
        if(census) {ctx->Begin(stats.Get());ctx->Begin(passed.Get());}
        ctx->Draw(3,0);
        if(census) {ctx->End(passed.Get());ctx->End(stats.Get());}
        if(mode==Explicit) {
            ID3D11ShaderResourceView* clear{};
            ctx->PSSetShaderResources(124,1,&clear);
        }
        if(stamps[2])ctx->End(stamps[2]);
        return true;
    }
    void lit(ID3D11DeviceContext*,ID3D11DepthStencilView* rest,UINT current,bool valid) override {
        require(valid && rest && calls==2 && (current&128u),"Missing two-pass lighting");
        require(!good || current==path,"Light shader changed");
        ComPtr<ID3D11Resource> mask;
        rest->GetResource(&mask);
        require(!marks || marks.Get()==mask.Get(),"Completion mask changed storage");
        marks=std::move(mask);
        path=current;good=true;done=true;armed=false;
    }
};
inline void header() {
    std::puts("pose,w,h,path,arm,rounds,full_ms,first_ms,second_ms,cpu_ms,p90_ms,invoked,passed,bad_rgba,bad_z");
}
template<class Harness>
bool run(Harness& cost,unsigned id,unsigned count,UINT w,UINT h,const Sample& scene,const Eye& eye,
         LitStereo::Layer layer,const sparse_light::Pixels& base) {
    require(cost.interval.Get() && count && count<=200,"Completion timing requires hardware");
    auto* ctx=cost.ctx.Get();
    auto& light=cost.candidate;
    Target target(cost,w,h,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    sparse_light::recover::Upload source(cost,w,h,base);
    Probe probe;
    auto draw=[&](bool observe) {
        light.selectCover(0,nullptr);
        light.sparseProbe=observe?&probe:nullptr;
        struct Reset {LitStereo& light;~Reset(){light.sparseProbe=nullptr;}} reset{light};
        require(light.draw(ctx,target.rt.Get(),w,h,eye,scene,target.readZ.Get(),true,false,true,false,true,
                           target.depth.Get(),true,0,layer,{},{},source.direction.Get()) &&
                light.denseActive() && (!observe || probe.done),"Completion draw failed");
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    };
    source.reset(ctx,target);draw(false);cost.finish();
    source.reset(ctx,target);probe.begin(Ordinary);draw(true);cost.finish();
    const auto color=cost.image(target.color.Get()),z=cost.image(target.z.Get());
    probe.make(cost,w,h);
    residual_light::Probe mask(cost.device.Get());
    mask.marks=probe.marks;
    const auto first=mask.readDepth(cost,w,h);
    // An early query counts a sample as soon as it passes depth, even
    // if the shader subsequently discards it. Count exactly those zeros.
    const auto beforeDiscard=UINT64(std::count(first.begin(),first.end(),uint16_t(0)));
    struct Times {std::vector<double> full,first,second,cpu;};
    Times times[Count];
    for(UINT r=0;r<count+2;++r)for(UINT j=0;j<Count;++j) {
        const Arm a=Arm((j+r)%Count);
        source.reset(ctx,target);
        cost.finish();
        probe.begin(a,false,cost.stamp[1].Get(),cost.stamp[2].Get(),cost.stamp[3].Get());
        ctx->Begin(cost.interval.Get());ctx->End(cost.stamp[0].Get());
        const auto start=Clock::now();
        draw(true);
        const auto end=Clock::now();
        ctx->End(cost.stamp[4].Get());ctx->End(cost.interval.Get());
        cost.finish();
        if(r<2)continue;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT f{};
        require(ctx->GetData(cost.interval.Get(),&f,sizeof f,0)==S_OK && !f.Disjoint && f.Frequency,"Completion frequency");
        UINT64 ticks[5]{};
        for(UINT i=0;i<5;++i)
            require(ctx->GetData(cost.stamp[i].Get(),&ticks[i],sizeof(UINT64),0)==S_OK &&
                    (!i || ticks[i]>=ticks[i-1]),"Invalid completion timestamp");
        auto& t=times[a];
        const double ms=1000./double(f.Frequency);
        t.full.push_back((ticks[4]-ticks[0])*ms);t.first.push_back((ticks[2]-ticks[1])*ms);
        t.second.push_back((ticks[3]-ticks[2])*ms);
        t.cpu.push_back(std::chrono::duration<double,std::milli>(end-start).count());
    }
    auto quantile=[](std::vector<double>& v,unsigned p=50){std::sort(v.begin(),v.end());return v[(v.size()-1)*p/100];};
    bool ok=true;
    UINT64 control{};
    for(UINT a=0;a<Count;++a) {
        source.reset(ctx,target);probe.begin(Arm(a),true);draw(true);cost.finish();
        D3D11_QUERY_DATA_PIPELINE_STATISTICS stats{};
        UINT64 passed{};
        require(ctx->GetData(probe.stats.Get(),&stats,sizeof stats,0)==S_OK &&
                ctx->GetData(probe.passed.Get(),&passed,sizeof passed,0)==S_OK,"Completion census");
        if(!a)control=passed;
        unsigned bad=0,badZ=0;
        const auto next=cost.image(target.color.Get()),nz=cost.image(target.z.Get());
        for(UINT i=0;i<w*h;++i) {bad+=next[i]!=color[i];badZ+=nz[i]!=z[i];}
        auto& t=times[a];
        const auto med=quantile(t.full),tail=quantile(t.full,90);
        std::printf("%u,%u,%u,%u,%s,%u,%.5f,%.5f,%.5f,%.5f,%.5f,%llu,%llu,%u,%u\n",
                    id,w,h,probe.path,names[a],count,med,quantile(t.first),quantile(t.second),quantile(t.cpu),tail,
                    stats.PSInvocations,passed,bad,badZ);
        const auto expected=a==Early || a==EarlyGreater ? beforeDiscard : control;
        ok&=!bad && !badZ && passed==expected && mask.readDepth(cost,w,h)==first;
    }
    return ok;
}
} // namespace light_completion
