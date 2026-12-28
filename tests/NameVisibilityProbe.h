#pragma once
#include "HudDraw.h"
#include <array>
#include <cstdio>

namespace vr::audit {
// Count the same visible lettering through three depth policies. Draw to
// a private throwaway target. Only integers go to the CPU or disk.
class NameVisibilityProbe {
    struct Probe {
        std::array<ComPtr<ID3D11Query>,3> queries;
        unsigned run{},picture{},eye{},words{};
        bool pending{};
    };
    std::array<Probe,12> ring_{};
    unsigned next_{};
    ComPtr<ID3D11RenderTargetView> scratch_;
    UINT width_{},height_{};
    bool target(ID3D11Device* d,UINT w,UINT h) {
        if(scratch_ && w==width_ && h==height_)return true;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=w;desc.Height=h;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        desc.SampleDesc.Count=desc.ArraySize=desc.MipLevels=1;
        desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> image;
        if(FAILED(d->CreateTexture2D(&desc,nullptr,&image)))return false;
        scratch_.Reset();
        if(FAILED(d->CreateRenderTargetView(image.Get(),nullptr,&scratch_)))return false;
        width_=w;height_=h;
        return true;
    }
    void poll(ID3D11DeviceContext* ctx) {
        for(auto& item:ring_)if(item.pending) {
            UINT64 counts[3]{};
            bool ready=true;
            for(unsigned j=0;j<3;++j) {
                const auto hr=ctx->GetData(item.queries[j].Get(),&counts[j],sizeof(UINT64),
                                           D3D11_ASYNC_GETDATA_DONOTFLUSH);
                if(hr!=S_OK){ready=false;if(FAILED(hr))item.pending=false;break;}
            }
            if(!ready)continue;
            item.pending=false;
            FILE* report{};
            if(!fopen_s(&report,GW2VR_AUDIT_DIR "name-samples.tsv","a") && report) {
                std::fprintf(report,"%u\t%u\t%u\t%u\t%llu\t%llu\t%llu\n",item.run,item.picture,item.eye,
                             item.words,counts[0],counts[1],counts[2]);
                std::fclose(report);
            }
        }
    }
public:
    void measure(ID3D11DeviceContext* ctx,UINT w,UINT h,unsigned run,unsigned picture,unsigned which,
                 const HudDraw& hud,HudDraw::Pair pair,const Eye& desk,const Eye& eye,
                 const good_render::Camera& source,float side,const HudDraw::Scene& scene) {
        poll(ctx);
        if(!run || picture%4 || !pair.names || !pair.image || !pair.image->hud || !scene.depth)return;
        auto& current=ring_[next_%ring_.size()];
        if(current.pending)return;
        ComPtr<ID3D11Device> d;
        ctx->GetDevice(&d);
        if(!target(d.Get(),w,h))return;
        const D3D11_QUERY_DESC desc{D3D11_QUERY_OCCLUSION,0};
        for(auto& q:current.queries)if(!q && FAILED(d->CreateQuery(&desc,&q)))return;
        pair.hud=false;
        const float black[4]{};
        const unsigned modes[]{lab::gameMask,lab::bothMasks,lab::eyeVisibleWords};
        for(unsigned j=0;j<3;++j) {
            pair.nameMask=modes[j];
            ctx->ClearRenderTargetView(scratch_.Get(),black);
            ctx->Begin(current.queries[j].Get());
            const bool drawn=hud.draw(ctx,scratch_.Get(),w,h,desk,eye,source,pair,side,&scene);
            ctx->End(current.queries[j].Get());
            if(!drawn)return;
        }
        current.run=run;current.picture=picture;current.eye=which;
        current.words=unsigned(pair.image->hud->labels.size());
        current.pending=true;++next_;
    }
};
}
