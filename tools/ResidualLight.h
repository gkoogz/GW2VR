#pragma once
#ifndef GW2VR_TEST_SPARSE_LIGHT
#error "Standalone LightingCost experiment only"
#endif

// Count and price the ordinary second lighting pass. Each eye renders
// its own recorded material and every current input. There is no sample
// transfer between views. The omission arm is an inexact negative control
// and an optimistic ceiling, never a candidate for display.
namespace residual_light {
using sparse_light::Target;

struct Probe final : LitStereo::SparseProbe {
    enum class Mode { Stock, Omit, Census } mode{};
    ID3D11Query* stamps[3]{};
    ComPtr<ID3D11Query> firstStats,secondStats,passed;
    ComPtr<ID3D11Resource> marks,owners;
    std::array<unsigned char,576> constants{};
    bool ready{},armed{},complete{};
    UINT path{},calls{};
    explicit Probe(ID3D11Device* device) {
        D3D11_QUERY_DESC q{D3D11_QUERY_PIPELINE_STATISTICS};
        check(device->CreateQuery(&q,&firstStats),"First lighting statistics");
        check(device->CreateQuery(&q,&secondStats),"Second lighting statistics");
        q.Query=D3D11_QUERY_OCCLUSION;
        check(device->CreateQuery(&q,&passed),"Second lighting survivors");
    }
    void begin(Mode arm,ID3D11Query* a=nullptr,ID3D11Query* b=nullptr,ID3D11Query* c=nullptr) {
        mode=arm;armed=complete=false;calls=0;
        stamps[0]=a;stamps[1]=b;stamps[2]=c;
    }
    void recovered(ID3D11DeviceContext*,ID3D11ShaderResourceView* winners,bool,
                   const void* data,UINT bytes) override {
        require(winners && bytes==constants.size(),"Residual trial requires full recovery");
        if(!ready)std::memcpy(constants.data(),data,bytes);
        else require(!std::memcmp(constants.data(),data,bytes),"Residual trial constants changed");
        if(mode==Mode::Census)winners->GetResource(owners.ReleaseAndGetAddressOf());
        armed=true;
    }
    bool shade(ID3D11DeviceContext* ctx) noexcept override {
        if(!armed || calls>=2)return false;
        if(stamps[calls])ctx->End(stamps[calls]);
        const bool second=++calls==2;
        auto* stats=second?secondStats.Get():firstStats.Get();
        if(mode==Mode::Census) {
            ctx->Begin(stats);
            if(second)ctx->Begin(passed.Get());
        }
        if(!second || mode!=Mode::Omit)ctx->Draw(3,0);
        if(mode==Mode::Census) {
            if(second)ctx->End(passed.Get());
            ctx->End(stats);
        }
        if(second && stamps[2])ctx->End(stamps[2]);
        return true;
    }
    void lit(ID3D11DeviceContext*,ID3D11DepthStencilView* rest,UINT current,bool valid) override {
        require(valid && rest && calls==2 && (current&128u),"Need direct two-pass lighting and warmed estimates");
        require(!ready || current==path,"Residual trial switched lighting programs");
        path=current;ready=true;complete=true;armed=false;
        if(mode==Mode::Census)rest->GetResource(marks.ReleaseAndGetAddressOf());
    }
    template<class Harness>
    std::vector<uint16_t> readDepth(Harness& cost,UINT w,UINT h) const {
        ComPtr<ID3D11Texture2D> tex,staging;
        check(marks.As(&tex),"First completion resource");
        D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
        require(d.Format==DXGI_FORMAT_D16_UNORM && d.Width==w && d.Height==h &&
                d.ArraySize==1 && d.MipLevels==1 && d.SampleDesc.Count==1,"Unexpected completion depth");
        d.Format=DXGI_FORMAT_R16_TYPELESS;d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(cost.device->CreateTexture2D(&d,nullptr,&staging),"Completion staging");
        cost.ctx->CopyResource(staging.Get(),tex.Get());
        cost.finish();
        std::vector<uint16_t> values(size_t(w)*h);
        D3D11_MAPPED_SUBRESOURCE map{};
        check(cost.ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map),"Completion readback");
        for(UINT y=0;y<h;++y)
            std::memcpy(values.data()+size_t(w)*y,static_cast<const uint8_t*>(map.pData)+size_t(y)*map.RowPitch,w*2);
        cost.ctx->Unmap(staging.Get(),0);
        return values;
    }
};

struct Footprint {
    UINT count{},quads{},groups{};
    std::vector<uint8_t> q,g;
    Footprint(UINT w,UINT h):q(size_t((w+1)/2)*((h+1)/2)),g(size_t((w+7)/8)*((h+3)/4)) {}
    void add(UINT x,UINT y,UINT w) {
        ++count;
        auto& a=q[(y/2)*((w+1)/2)+x/2];
        auto& b=g[(y/4)*((w+7)/8)+x/8];
        if(!a){++quads;a=1;}
        if(!b){++groups;b=1;}
    }
};

struct Timing {double total{},first{},second{},issue{};};

inline void header() {
    std::puts("pose,w,h,clock,samples,path,full_ms,first_ms,second_ms,omit_ms,ceiling_ms,ceiling_ratio,"
              "full_issue_ms,omit_issue_ms,unmarked_px,eligible_px,changed_px,unmarked_quad_slots,eligible_quad_slots,"
              "changed_quad_slots,unmarked_8x4_slots,eligible_8x4_slots,changed_8x4_slots,first_invocations,"
              "second_invocations,second_passed,bad_marked,bad_z,bad_repeat_rgba,bad_repeat_z");
}

template<class Harness>
bool run(Harness& cost,unsigned id,unsigned count,UINT w,UINT h,const Sample& scene,const Eye& eye,
         LitStereo::Layer layer,const sparse_light::Pixels& base) {
    const UINT pixels=w*h;
    require(base.c.size()==pixels && base.z.size()==pixels && (base.n.empty() || base.n.size()==pixels),
            "Missing original residual inputs");
    const bool gpu=bool(cost.interval);
    auto* ctx=cost.ctx.Get();
    auto& light=cost.candidate;
    Target full(cost,w,h,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB),test(cost,w,h,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    sparse_light::recover::Upload source(cost,w,h,base);
    Probe probe(cost.device.Get());
    auto draw=[&](Target& to,Probe* hooks) {
        light.selectCover(0,nullptr);
        light.sparseProbe=hooks;
        struct Reset {LitStereo& light;~Reset(){light.sparseProbe=nullptr;}} reset{light};
        require(light.draw(ctx,to.rt.Get(),w,h,eye,scene,to.readZ.Get(),true,false,true,false,true,
                           to.depth.Get(),true,0,layer,{},{},source.direction.Get()) &&
                light.denseActive() && (!hooks || hooks->complete),"Residual draw failed");
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    };
    source.reset(ctx,full);draw(full,nullptr);
    Timing times[2]{};
    for(UINT i=0;i<count+2;++i)for(UINT arm=0;arm<2;++arm) {
        const UINT variant=arm^(i&1u);
        auto& to=variant?test:full;
        source.reset(ctx,to);
        cost.finish();
        probe.begin(variant?Probe::Mode::Omit:Probe::Mode::Stock,
                    cost.stamp[1].Get(),cost.stamp[2].Get(),cost.stamp[3].Get());
        const auto start=Clock::now();
        if(gpu){ctx->Begin(cost.interval.Get());ctx->End(cost.stamp[0].Get());}
        draw(to,&probe);
        if(gpu){ctx->End(cost.stamp[4].Get());ctx->End(cost.interval.Get());}
        const auto issue=Clock::now();
        cost.finish();
        if(i<2)continue;
        auto& t=times[variant];
        t.issue+=std::chrono::duration<double,std::milli>(issue-start).count();
        if(gpu) {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq{};
            require(ctx->GetData(cost.interval.Get(),&freq,sizeof freq,0)==S_OK && !freq.Disjoint &&
                    freq.Frequency,"Invalid residual timing");
            UINT64 stamps[5]{};
            for(unsigned k=0;k<5;++k)
                require(ctx->GetData(cost.stamp[k].Get(),&stamps[k],sizeof(UINT64),0)==S_OK &&
                        (!k || stamps[k]>=stamps[k-1]),"Missing residual timestamp");
            const double ms=1000./double(freq.Frequency);
            t.first+=(stamps[2]-stamps[1])*ms;
            t.second+=(stamps[3]-stamps[2])*ms;
            t.total+=(stamps[4]-stamps[0])*ms;
        } else t.total+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    }

    // Counter queries, staging, and the dense repeat never enter timings.
    const auto color=cost.image(full.color.Get()),depth=cost.image(full.z.Get());
    const auto omitted=cost.image(test.color.Get()),testDepth=cost.image(test.z.Get());
    source.reset(ctx,full);probe.begin(Probe::Mode::Census);draw(full,&probe);
    cost.finish();
    D3D11_QUERY_DATA_PIPELINE_STATISTICS first{},second{};
    UINT64 passed{};
    require(ctx->GetData(probe.firstStats.Get(),&first,sizeof first,0)==S_OK &&
            ctx->GetData(probe.secondStats.Get(),&second,sizeof second,0)==S_OK &&
            ctx->GetData(probe.passed.Get(),&passed,sizeof passed,0)==S_OK,"Residual statistics unavailable");
    const auto repeat=cost.image(full.color.Get()),again=cost.image(full.z.Get());
    const auto rest=probe.readDepth(cost,w,h);
    ComPtr<ID3D11Texture2D> winning;
    check(probe.owners.As(&winning),"Residual winners");
    const auto owners=cost.image(winning.Get());
    Footprint pending(w,h),eligible(w,h),changed(w,h);
    UINT bad=0,badZ=0,badRepeat=0,badDepth=0;
    for(UINT y=0;y<h;++y)for(UINT x=0;x<w;++x) {
        const UINT i=y*w+x;
        require(rest[i]==0 || rest[i]==65535,"Nonbinary completion mark");
        if(!rest[i]) {
            pending.add(x,y,w);
            if(!owners[i] && depth[i])eligible.add(x,y,w);
        }
        if(color[i]!=omitted[i]) {changed.add(x,y,w);bad+=rest[i]!=0;}
        badZ+=depth[i]!=testDepth[i];
        badRepeat+=color[i]!=repeat[i];badDepth+=depth[i]!=again[i];
    }
    const auto& a=times[0];const auto& b=times[1];
    std::printf("%u,%u,%u,%s,%u,%u,%.5f,%.5f,%.5f,%.5f,%.5f,%.4f,%.5f,%.5f,"
                "%u,%u,%u,%u,%u,%u,%u,%u,%u,%llu,%llu,%llu,%u,%u,%u,%u\n",
                id,w,h,gpu?"gpu":"wall",count,probe.path,a.total/count,gpu?a.first/count:-1.,gpu?a.second/count:-1.,
                b.total/count,(a.total-b.total)/count,b.total>0?a.total/b.total:0.,a.issue/count,b.issue/count,
                pending.count,eligible.count,changed.count,pending.quads*4,eligible.quads*4,changed.quads*4,
                pending.groups*32,eligible.groups*32,changed.groups*32,
                static_cast<unsigned long long>(first.PSInvocations),static_cast<unsigned long long>(second.PSInvocations),
                static_cast<unsigned long long>(passed),bad,badZ,badRepeat,badDepth);
    return !bad && !badZ && !badRepeat && !badDepth && passed<=pending.count;
}
} // namespace residual_light
