#pragma once
// Private, one-use map path check. No mapped surfaces or user content.
// Only compiled in the explicit GW2VRMapStudy target. One game-thread
// writer. The XR thread increments counts only.
#include "CaptureStorage.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <cstdio>
#include <share.h>

namespace vr::mapstudy {
using Microsoft::WRL::ComPtr;
inline std::atomic<unsigned> offered{},stored{},noLayers{},flat[2]{},raised[2]{},pairs{};
inline std::atomic<unsigned> width{},height{},applied[2]{},exposed[4][2]{};
template<class Detail>
void submitted(unsigned eye,const Detail& detail) noexcept {
    if(eye>=2 || !detail.active())return;
    ++applied[eye];
    for(unsigned k=0;k<4;++k)if(detail.count[k])++exposed[k][eye];
}
struct Summary {
    unsigned stride{},count{},format{},width{},height{},sourceFormat{},sw{},sh{},relation{},repeats{};
    bool same(const Summary& v) const noexcept {
        return stride==v.stride && count==v.count && format==v.format && width==v.width &&
               height==v.height && sourceFormat==v.sourceFormat && sw==v.sw && sh==v.sh && relation==v.relation;
    }
};
struct Log {
    FILE* fp{};
    unsigned lines{},probes{},observed{},complete{},last{};
    ULONGLONG next{},until{},sample{};
    bool probing{},checked{};
    Summary rows[384]{};
    bool start() noexcept {
        if(!audit::storage::reserve(4ULL*1000*1000))return false;
        fp=_fsopen(GW2VR_AUDIT_DIR "map-study.txt","wx",_SH_DENYWR);
        if(!fp)return false;
        until=GetTickCount64()+300000;
        return true;
    }
    void close() noexcept {if(fp)std::fclose(fp);fp=nullptr;}
    void begin(bool map) noexcept {
        probing=false;
        if(!fp || !map || probes>=24)return;
        const auto now=GetTickCount64();
        if(now<sample || now>=until)return;
        probing=true;checked=false;sample=now+750;last=0;++probes;
    }
    static D3D11_TEXTURE2D_DESC desc(ID3D11Resource* resource) noexcept {
        D3D11_TEXTURE2D_DESC d{};
        ComPtr<ID3D11Texture2D> t;
        if(resource && SUCCEEDED(resource->QueryInterface(IID_PPV_ARGS(&t))))t->GetDesc(&d);
        return d;
    }
    void draw(ID3D11DeviceContext* c,unsigned n,unsigned s,ID3D11Resource* paint,ID3D11Resource* resolve) noexcept {
        if(!probing || last>=std::size(rows))return;
        ComPtr<ID3D11RenderTargetView> out;
        ComPtr<ID3D11ShaderResourceView> in;
        c->OMGetRenderTargets(1,&out,nullptr);
        if(!out)return;
        c->PSGetShaderResources(0,1,&in);
        ComPtr<ID3D11Resource> t,a;
        out->GetResource(&t);if(in)in->GetResource(&a);
        const auto d=desc(t.Get()),q=desc(a.Get());
        if(d.Width<500 && q.Width<500)return;
        if(!checked && s==32 && n==6 && in && q.Width>=640 && d.Width>=640 &&
           d.Width!=q.Width && (d.Format==DXGI_FORMAT_B8G8R8A8_UNORM || d.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS)){
            // A single description per sample to distinguish unsupported
            // state from a missing identity handoff. Never map user data.
            D3D11_RENDER_TARGET_VIEW_DESC rt{};out->GetDesc(&rt);
            D3D11_SHADER_RESOURCE_VIEW_DESC v{};in->GetDesc(&v);
            D3D11_PRIMITIVE_TOPOLOGY topology{};c->IAGetPrimitiveTopology(&topology);
            UINT count=1;D3D11_VIEWPORT vp{};c->RSGetViewports(&count,&vp);
            ComPtr<ID3D11DepthStencilView> depth;
            ComPtr<ID3D11DepthStencilState> state;
            c->OMGetRenderTargets(0,nullptr,&depth);c->OMGetDepthStencilState(&state,nullptr);
            D3D11_DEPTH_STENCIL_DESC ds{};
            ds.DepthEnable=TRUE;ds.DepthFunc=D3D11_COMPARISON_LESS;
            if(state)state->GetDesc(&ds);
            std::fprintf(fp,"transfer %u %ux%u to %ux%u view %u/%u mip %u/%u viewport %u %.0fx%.0f topology %u depth %u/%u/%u/%u same %u\n",
              probes,q.Width,q.Height,d.Width,d.Height,unsigned(v.Format),unsigned(rt.Format),
              v.Texture2D.MostDetailedMip,v.Texture2D.MipLevels,count,vp.Width,vp.Height,unsigned(topology),
              unsigned(depth.Get()!=nullptr),unsigned(ds.DepthEnable),unsigned(ds.DepthFunc),unsigned(ds.StencilEnable),
              unsigned(paint && paint==a.Get()));
            ++lines;checked=true;
        }
        // Preserve equality only. Suppress glyph counts in draws.
        Summary row{s,n==6?6u:n==4?4u:0u,unsigned(d.Format),d.Width,d.Height,
                    unsigned(q.Format),q.Width,q.Height,
                    unsigned(paint && t.Get()==paint)+2u*unsigned(paint && a.Get()==paint)+
                    4u*unsigned(resolve && t.Get()==resolve),1};
        if(last && rows[last-1].same(row))++rows[last-1].repeats;
        else rows[last++]=row;
    }
    template<typename Counters>
    void post(bool isMap,bool stack,const Counters& h) noexcept {
        if(!fp)return;
        const auto now=GetTickCount64();
        if(now>=until || lines>9500){close();return;}
        observed+=isMap;complete+=stack;
        if(probing){
            std::fprintf(fp,"sample %u rows %u atlas %u\n",probes,last,unsigned(stack));
            for(unsigned i=0;i<last;++i){
                const auto& v=rows[i];
                std::fprintf(fp,"draw %u %u %u %u %u %u %u %u %u %u\n",
                    v.stride,v.count,v.format,v.width,v.height,v.sourceFormat,v.sw,v.sh,v.relation,v.repeats);
            }
            lines+=last+1;probing=false;
        }
        if(now<next)return;
        next=now+500;
        std::fprintf(fp,"tick %llu map %u atlas %u received %u stored %u noLayers %u flat %u/%u raised %u/%u hud %u/%u accents %u,%u,%u,%u pairs %u size %ux%u\n",
            now,observed,complete,offered.load(),stored.load(),noLayers.load(),flat[0].load(),flat[1].load(),
            raised[0].load(),raised[1].load(),h.ready,h.submitted,h.accent[0],h.accent[1],h.accent[2],h.accent[3],
            pairs.load(),width.load(),height.load());
        std::fprintf(fp,"routed %u/%u controls %u/%u,%u/%u,%u/%u,%u/%u\n",
            applied[0].load(),applied[1].load(),exposed[0][0].load(),exposed[0][1].load(),
            exposed[1][0].load(),exposed[1][1].load(),exposed[2][0].load(),exposed[2][1].load(),
            exposed[3][0].load(),exposed[3][1].load());
        lines+=2;
        std::fflush(fp);
    }
};
inline Log log;
} // namespace vr::mapstudy
