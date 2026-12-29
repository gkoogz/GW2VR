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

// Queue every unmarked destination exactly once. Pack from both ends
// to keep positive non-owner receivers separate from the other pixels.
// The VS reads the two GPU counters to choose the packed rectangle,
// avoiding a second dispatch just to turn a count into indirect args.
// No count, index or color is read by the CPU to control rendering.
struct Queue {
    using Image=sparse_light::recover::Image;
    UINT w,h,rows;
    Image rest,table,counts,color,valid;
    ComPtr<ID3D11ComputeShader> pack;
    ComPtr<ID3D11VertexShader> bounds,screen;
    ComPtr<ID3D11PixelShader> program,scatter;
    ComPtr<ID3D11Query> packed,shaded;
    ID3D11ShaderResourceView *z{},*owner{};
    bool failed{};
    UINT bytes() const {return w*h*22u+2048u*rows*4u+8u;}

    template<class Harness>
    Queue(Harness& cost,UINT width,UINT height,bool before) :
        w(width),h(height),rows((w*h+2047)/2048) {
        auto* device=cost.device.Get();
        rest.make(cost,w,h,DXGI_FORMAT_R16_TYPELESS,DXGI_FORMAT_R16_UINT);
        table.make(cost,2048,rows,DXGI_FORMAT_R32_UINT,DXGI_FORMAT_R32_UINT,true);
        counts.make(cost,2,1,DXGI_FORMAT_R32_UINT,DXGI_FORMAT_R32_UINT,true);
        color.make(cost,w,h,DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT,true);
        valid.make(cost,w,h,DXGI_FORMAT_R32_UINT,DXGI_FORMAT_R32_UINT,true);
        if(cost.interval) {
            D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP};
            check(device->CreateQuery(&q,&packed),"Packed timestamp");
            check(device->CreateQuery(&q,&shaded),"Shaded timestamp");
        }
        const std::string constants="#define QUEUE_W "+std::to_string(w)+"u\n#define QUEUE_H "+
                                    std::to_string(h)+"u\n";
        const auto helpers=constants+R"hlsl(
Texture2D<uint> doneMask:register(t0);
Texture2D<float> currentZ:register(t1);
Texture2D<uint> currentOwner:register(t2);
RWTexture2D<uint> queueMap:register(u0);
RWTexture2D<uint> totals:register(u1);
groupshared uint lanes[2],startIndex[2];
[numthreads(8,8,1)]
void collect(uint3 p:SV_DispatchThreadID,uint lane:SV_GroupIndex) {
    if(lane<2)lanes[lane]=0;
    GroupMemoryBarrierWithGroupSync();
    int3 at=int3(p.xy,0);
    bool live=p.x<QUEUE_W && p.y<QUEUE_H && doneMask.Load(at)==0;
    uint kind=currentZ.Load(at)>0 && currentOwner.Load(at)==0?0u:1u;
    uint slot=0;
    if(live)InterlockedAdd(lanes[kind],1,slot);
    GroupMemoryBarrierWithGroupSync();
    if(lane<2 && lanes[lane&1]) {
        uint index;
        InterlockedAdd(totals[uint2(lane,0)],lanes[lane&1],index);
        startIndex[lane&1]=index;
    }
    GroupMemoryBarrierWithGroupSync();
    if(live) {
        slot+=startIndex[kind];
        if(kind)slot=QUEUE_W*QUEUE_H-1u-slot;
        queueMap[uint2(slot&2047u,slot>>11)]=p.x|(p.y<<16);
    }
}
Texture2D<uint> queueSize:register(t80);
float4 boundsVS(uint id:SV_VertexID):SV_Position {
    uint n=queueSize.Load(int3(0,0,0))+queueSize.Load(int3(1,0,0));
    uint height=(n+QUEUE_W-1u)/QUEUE_W;
    uint tri=id%6,j=tri%3;
    float2 corner=float2(j&1,j>>1);
    if(tri>=3)corner=1-corner;
    return float4(corner*float2(2,-2*float(height)/QUEUE_H)+float2(-1,1),0,1);
}
float4 screenVS(uint id:SV_VertexID):SV_Position {
    return float4(float2((id<<1)&2,id&2)*float2(2,-2)+float2(-1,1),0,1);
}
Texture2D<float4> writtenColor:register(t81);
float4 scatterPS(float4 p:SV_Position):SV_Target {
    int3 at=int3(p.xy,0);
    if(!queueSize.Load(at))discard;
    return writtenColor.Load(at);
}
)hlsl";
        // The same complete second program. Only the screen input comes
        // from an integer queue entry. A fragment discarded in ps writes
        // neither result nor validity. Keep linear float4 to preserve the
        // stock output merger's rounding, blending and sRGB conversion.
        const auto shader=constants+LitStereo::sparseShaderSource()+R"hlsl(
Texture2D<uint> residualCount:register(t80);
Texture2D<uint> residualMap:register(t81);
RWTexture2D<float4> partialRGB:register(u4);
RWTexture2D<uint> partialValid:register(u5);
void packedLight(float4 p:SV_Position) {
    uint slot=uint(p.x)+uint(p.y)*QUEUE_W;
    uint split=residualCount.Load(int3(0,0,0));
    if(slot>=split+residualCount.Load(int3(1,0,0)))return;
    if(slot>=split)slot=QUEUE_W*QUEUE_H-1u-(slot-split);
    uint address=residualMap.Load(int3(slot&2047u,slot>>11,0));
    uint2 at=uint2(address&65535u,address>>16);
    LightWhole answer=ps(float4(float2(at)+.5,0,1));
    partialRGB[at]=answer.colour;
    partialValid[at]=1u;
}
)hlsl";
        auto compile=[](const std::string& source,const char* entry,const char* profile,bool opaque=false) {
            const D3D_SHADER_MACRO mode[]={{"BEFORE_REFRACTION","1"},{nullptr,nullptr}};
            ComPtr<ID3DBlob> code,error;
            if(FAILED(vr::cache::exact(source.data(),source.size(),"Residual",opaque?mode:nullptr,nullptr,entry,profile,
                                 D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error)))
                throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"Residual shader");
            return code;
        };
        auto cs=compile(helpers,"collect","cs_5_0");
        auto vs=compile(helpers,"boundsVS","vs_5_0"),full=compile(helpers,"screenVS","vs_5_0");
        auto ps=compile(shader,"packedLight","ps_5_0",before),finish=compile(helpers,"scatterPS","ps_5_0");
        check(device->CreateComputeShader(cs->GetBufferPointer(),cs->GetBufferSize(),nullptr,&pack),"Residual pack");
        check(device->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,&bounds),"Residual bounds");
        check(device->CreateVertexShader(full->GetBufferPointer(),full->GetBufferSize(),nullptr,&screen),"Residual screen");
        check(device->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&program),"Residual lighting");
        check(device->CreatePixelShader(finish->GetBufferPointer(),finish->GetBufferSize(),nullptr,&scatter),"Residual scatter");
    }

    void execute(ID3D11DeviceContext* ctx) noexcept {
        ComPtr<ID3D11RenderTargetView> rt;
        ComPtr<ID3D11DepthStencilView> depth;
        ctx->OMGetRenderTargets(1,&rt,&depth);
        if(!rt || !depth || !z || !owner) {failed=true;return;}
        ComPtr<ID3D11Resource> mark;depth->GetResource(&mark);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopyResource(rest.tex.Get(),mark.Get());
        constexpr UINT clear[4]{};
        ctx->ClearUnorderedAccessViewUint(counts.write.Get(),clear);
        ctx->ClearUnorderedAccessViewUint(valid.write.Get(),clear);
        ID3D11ShaderResourceView* inputs[]{rest.view.Get(),z,owner};
        ID3D11UnorderedAccessView* output[]{table.write.Get(),counts.write.Get()};
        ctx->CSSetShader(pack.Get(),nullptr,0);
        ctx->CSSetShaderResources(0,3,inputs);
        ctx->CSSetUnorderedAccessViews(0,2,output,nullptr);
        ctx->Dispatch((w+7)/8,(h+7)/8,1);
        ID3D11ShaderResourceView* empty[3]{};
        ID3D11UnorderedAccessView* blank[2]{};
        ctx->CSSetUnorderedAccessViews(0,2,blank,nullptr);
        ctx->CSSetShaderResources(0,3,empty);
        ctx->CSSetShader(nullptr,nullptr,0);
        if(packed)ctx->End(packed.Get());

        // All original light, history and scene slots remain bound.
        ID3D11ShaderResourceView* map[]{counts.view.Get(),table.view.Get()};
        ID3D11UnorderedAccessView* results[]{color.write.Get(),valid.write.Get()};
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,4,2,results,nullptr);
        ctx->VSSetShaderResources(80,1,map);
        ctx->PSSetShaderResources(80,2,map);
        ctx->VSSetShader(bounds.Get(),nullptr,0);
        ctx->PSSetShader(program.Get(),nullptr,0);
        ctx->Draw(6,0);
        ctx->VSSetShaderResources(80,1,empty);
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(1,rt.GetAddressOf(),depth.Get(),4,2,blank,nullptr);
        if(shaded)ctx->End(shaded.Get());

        // Use the original read-only EQUAL D16 and original scene blend.
        ID3D11ShaderResourceView* values[]{valid.view.Get(),color.view.Get()};
        ctx->PSSetShaderResources(80,2,values);
        ctx->VSSetShader(screen.Get(),nullptr,0);
        ctx->PSSetShader(scatter.Get(),nullptr,0);
        ctx->Draw(3,0);
        ctx->PSSetShaderResources(80,2,empty);
    }
    template<class Harness>
    UINT verify(Harness& cost,const std::vector<uint16_t>& mask,const std::vector<uint32_t>& zBits,
                const std::vector<uint32_t>& owners,UINT pending,UINT eligible) const {
        const auto n=cost.image(counts.tex.Get());
        require(n.size()==2 && n[0]==eligible && n[0]+n[1]==pending,"Packed work count does not match D16");
        const auto ids=cost.image(table.tex.Get()),writes=cost.image(valid.tex.Get());
        std::vector<unsigned char> seen(size_t(w)*h);
        for(UINT j=0;j<pending;++j) {
            const UINT slot=j<n[0]?j:w*h-1-(j-n[0]);
            const UINT x=ids[slot]&65535u,y=ids[slot]>>16;
            require(x<w && y<h,"Invalid compacted coordinate");
            const UINT i=y*w+x;
            require(!seen[i] && !mask[i] && (j<n[0])==(!owners[i] && zBits[i]!=0 && zBits[i]<=0x3f800000u),"Unstable residual assignment");
            seen[i]=1;
        }
        UINT pixels=0;
        for(UINT i=0;i<w*h;++i) {
            require(bool(seen[i])==!mask[i] && writes[i]<=1 && (!writes[i] || seen[i]),
                    "Compaction missed or leaked a pixel");
            pixels+=writes[i];
        }
        return pixels;
    }
};

struct Probe final : LitStereo::SparseProbe {
    enum class Mode { Stock, Omit, Census, Packed } mode{};
    Queue* queue{};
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
        if(mode==Mode::Packed)queue->owner=winners;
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
        if(second && mode==Mode::Packed)queue->execute(ctx);
        else if(!second || mode!=Mode::Omit)ctx->Draw(3,0);
        if(mode==Mode::Census) {
            if(second)ctx->End(passed.Get());
            ctx->End(stats);
        }
        if(second && stamps[2])ctx->End(stamps[2]);
        return true;
    }
    void lit(ID3D11DeviceContext*,ID3D11DepthStencilView* rest,UINT current,bool valid) override {
        require(valid && rest && calls==2 && (current&128u),"Need direct two-pass lighting and warmed estimates");
        require(mode!=Mode::Packed || !queue->failed,"Cannot queue this lighting path");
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

struct Timing {double total{},first{},second{},issue{},pack{},shade{},scatter{};};
} // namespace residual_light

#include "LightContinuation.h"

namespace residual_light {
inline void header(bool compact) {
    if(!compact && std::getenv("GW2VR_COST_CONTINUATION"))return light_continuation::header();
    std::fputs("pose,w,h,clock,samples,path,full_ms,first_ms,second_ms,omit_ms,ceiling_ms,ceiling_ratio,"
              "full_issue_ms,omit_issue_ms,unmarked_px,eligible_px,changed_px,unmarked_quad_slots,eligible_quad_slots,"
              "changed_quad_slots,unmarked_8x4_slots,eligible_8x4_slots,changed_8x4_slots,first_invocations,"
              "second_invocations,second_passed,bad_marked,bad_z,bad_repeat_rgba,bad_repeat_z",stdout);
    std::puts(compact?",queue_ms,speedup,queue_issue_ms,queue_second_ms,pack_ms,shade_ms,scatter_ms,"
                      "queue_bytes,queue_written,bad_rgba,bad_depth":"");
}

template<class Harness>
bool run(Harness& cost,unsigned id,unsigned count,UINT w,UINT h,const Sample& scene,const Eye& eye,
         LitStereo::Layer layer,const sparse_light::Pixels& base,bool compact) {
    if(!compact && std::getenv("GW2VR_COST_CONTINUATION"))
        return light_continuation::run(cost,id,count,w,h,scene,eye,layer,base);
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
    std::unique_ptr<Queue> queue;
    if(compact) {
        source.reset(ctx,full);probe.begin(Probe::Mode::Stock);draw(full,&probe);
        queue=std::make_unique<Queue>(cost,w,h,(probe.path&1u)!=0);
        queue->z=test.readZ.Get();probe.queue=queue.get();
    }
    Timing times[2]{};
    for(UINT i=0;i<count+2;++i)for(UINT arm=0;arm<2;++arm) {
        const UINT variant=arm^(i&1u);
        auto& to=variant?test:full;
        source.reset(ctx,to);
        cost.finish();
        probe.begin(variant?(compact?Probe::Mode::Packed:Probe::Mode::Omit):Probe::Mode::Stock,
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
            if(variant && compact) {
                UINT64 packed{},shaded{};
                require(ctx->GetData(queue->packed.Get(),&packed,sizeof packed,0)==S_OK &&
                        ctx->GetData(queue->shaded.Get(),&shaded,sizeof shaded,0)==S_OK &&
                        stamps[2]<=packed && packed<=shaded && shaded<=stamps[3],"Invalid queue timestamps");
                t.pack+=(packed-stamps[2])*ms;
                t.shade+=(shaded-packed)*ms;
                t.scatter+=(stamps[3]-shaded)*ms;
            }
            t.total+=(stamps[4]-stamps[0])*ms;
        } else t.total+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    }

    // Counter queries, staging, and the dense repeat never enter timings.
    const auto color=cost.image(full.color.Get()),depth=cost.image(full.z.Get());
    UINT cMismatch=0,zMismatch=0;
    if(compact) {
        const auto packed=cost.image(test.color.Get()),packedZ=cost.image(test.z.Get());
        for(UINT i=0;i<pixels;++i) {
            if(packed[i]==color[i] && packedZ[i]==depth[i])continue;
            if(!cMismatch && !zMismatch)
                std::fprintf(stderr,"Pose %u first queue mismatch (%u,%u) full/queue RGBA %08x/%08x Z %08x/%08x\n",
                             id,i%w,i/w,color[i],packed[i],depth[i],packedZ[i]);
            cMismatch+=packed[i]!=color[i];zMismatch+=packedZ[i]!=depth[i];
        }
        source.reset(ctx,test);probe.begin(Probe::Mode::Omit);draw(test,&probe);
    }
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
            if(!owners[i] && depth[i] && depth[i]<=0x3f800000u)eligible.add(x,y,w);
        }
        if(color[i]!=omitted[i]) {changed.add(x,y,w);bad+=rest[i]!=0;}
        badZ+=depth[i]!=testDepth[i];
        badRepeat+=color[i]!=repeat[i];badDepth+=depth[i]!=again[i];
    }
    const auto& a=times[0];const auto& b=times[1];
    std::printf("%u,%u,%u,%s,%u,%u,%.5f,%.5f,%.5f,%.5f,%.5f,%.4f,%.5f,%.5f,"
                "%u,%u,%u,%u,%u,%u,%u,%u,%u,%llu,%llu,%llu,%u,%u,%u,%u",
                id,w,h,gpu?"gpu":"wall",count,probe.path,a.total/count,gpu?a.first/count:-1.,gpu?a.second/count:-1.,
                compact?-1.:b.total/count,compact?-1.:(a.total-b.total)/count,
                compact?-1.:b.total>0?a.total/b.total:0.,a.issue/count,compact?-1.:b.issue/count,
                pending.count,eligible.count,changed.count,pending.quads*4,eligible.quads*4,changed.quads*4,
                pending.groups*32,eligible.groups*32,changed.groups*32,
                static_cast<unsigned long long>(first.PSInvocations),static_cast<unsigned long long>(second.PSInvocations),
                static_cast<unsigned long long>(passed),bad,badZ,badRepeat,badDepth);
    UINT written=0;
    if(compact) {
        written=queue->verify(cost,rest,depth,owners,pending.count,eligible.count);
        std::printf(",%.5f,%.4f,%.5f,%.5f,%.5f,%.5f,%.5f,%u,%u,%u,%u",
                    b.total/count,b.total>0?a.total/b.total:0.,b.issue/count,gpu?b.second/count:-1.,
                    gpu?b.pack/count:-1.,gpu?b.shade/count:-1.,gpu?b.scatter/count:-1.,
                    queue->bytes(),written,cMismatch,zMismatch);
    }
    std::putchar('\n');
    return !bad && !badZ && !badRepeat && !badDepth && passed<=pending.count &&
           !cMismatch && !zMismatch && (!compact || written==passed);
}
} // namespace residual_light
