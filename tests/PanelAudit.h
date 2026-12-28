#pragma once
// Opt-in, short, game-only observations of the separate screens. This file
// is only included by the armed frame recorder. No input or text capture.
#include "CaptureStorage.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace vr::audit {
class PanelAudit {
    using Tex=ID3D11Texture2D;
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    inline static thread_local PanelAudit* active_{};
    ID3D11DeviceContext* context_{};
    unsigned number_{},cmd_{1},nextPhase_{},draws_{},used_{},saved_{},gap_{},steps_{};
    unsigned seen_[12]{},saveAt_[9]{};
    uintptr_t objects_[8192]{};
    uint64_t begin_{},nextPoll_{},last_{},budget_=1'500'000'000;
    FILE* trace_{},*states_{};
    bool armed_{},large_{},layers_{};
    struct Picture {Ptr<Tex> pixels;unsigned ordinal;};
    Picture pictures_[10]{};
    unsigned key(const void* p) noexcept {
        if(!p)return 0;
        const auto v=uintptr_t(p);
        unsigned j=unsigned(v>>5)&8191u;
        for(unsigned i=0;i<32;++i,j=(j+1)&8191u) {
            if(objects_[j]==v || !objects_[j]) {objects_[j]=v;return j+1;}
        }
        return 8193;
    }
    bool reserve(uint64_t n) noexcept {
        if(n>budget_ || !storage::reserve(n))return false;
        budget_-=n;return true;
    }
    static Ptr<Tex> asTexture(ID3D11View* view,D3D11_TEXTURE2D_DESC& d) noexcept {
        Ptr<ID3D11Resource> r;Ptr<Tex> t;
        if(view) view->GetResource(&r);
        if(r && SUCCEEDED(r.As(&t)))t->GetDesc(&d);
        return t;
    }
    void save(Tex* t,unsigned index,UINT start=0,UINT height=0) noexcept {
        if(!t || used_>=10)return;
        if(portraitOnly() && (!height || index<99002 || index>99005))return;
        D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);
        if(start>=d.Height || height>d.Height-start)return;
        if(height)d.Height=height;
        if(d.ArraySize!=1 || d.SampleDesc.Count!=1 || d.Width>4096 || d.Height>2304 ||
           !((d.Format>=27 && d.Format<=29) || d.Format==87 || d.Format==90 || d.Format==91)) return;
        d.MipLevels=1;d.BindFlags=d.MiscFlags=0;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.Usage=D3D11_USAGE_STAGING;
        Ptr<ID3D11Device> dev;context_->GetDevice(&dev);
        auto& p=pictures_[used_];
        if(FAILED(dev->CreateTexture2D(&d,nullptr,&p.pixels)))return;
        const D3D11_BOX box{0,start,0,d.Width,start+d.Height,1};
        context_->CopySubresourceRegion(p.pixels.Get(),0,0,0,0,t,0,&box);
        p.ordinal=index;++used_;
    }
    void dump(Picture& p) noexcept {
        D3D11_TEXTURE2D_DESC d{};p.pixels->GetDesc(&d);
        const UINT step=large_?1:std::max(1u,d.Width/740);
        const UINT w=d.Width/step,h=d.Height/step;
        if(!w || !h || !reserve(uint64_t(w)*h*3+512))return;
        char path[1024]{};
        std::snprintf(path,sizeof path,GW2VR_AUDIT_DIR "p%02u-%05u.ppm",number_,p.ordinal);
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(context_->Map(p.pixels.Get(),0,D3D11_MAP_READ,0,&m)))return;
        FILE* fp=nullptr;
        if(!fopen_s(&fp,path,"wbx") && fp) {
            std::fprintf(fp,"P6\n%u %u\n255\n",w,h);
            unsigned char row[4096*3]{};
            const unsigned i=d.Format>=87?2:0;
            for(UINT y=0;y<h;++y) {
                const auto line=static_cast<const unsigned char*>(m.pData)+size_t(y*step)*m.RowPitch;
                for(UINT x=0;x<w;++x) {
                    const auto* col=line+x*step*4;
                    row[x*3]=col[i];row[x*3+1]=col[1];row[x*3+2]=col[2-i];
                }
                if(std::fwrite(row,3,w,fp)!=w)break;
            }
            std::fclose(fp);++saved_;
        }
        context_->Unmap(p.pixels.Get(),0);
    }
    void event(ID3D11DeviceContext* c,unsigned kind,unsigned n,unsigned first,INT base) noexcept {
        if(c!=context_)return;
        ++draws_;
        if(!trace_ || draws_>9000)return;
        Ptr<ID3D11RenderTargetView> rt;
        Ptr<ID3D11DepthStencilView> z;
        c->OMGetRenderTargets(1,&rt,&z);
        D3D11_TEXTURE2D_DESC d{};
        auto t=asTexture(rt.Get(),d);
        for(auto ordinal:saveAt_) if(ordinal==draws_){save(t.Get(),draws_);break;}
        Ptr<ID3D11PixelShader> ps;Ptr<ID3D11VertexShader> vs;
        c->PSGetShader(&ps,nullptr,nullptr);c->VSGetShader(&vs,nullptr,nullptr);
        Ptr<ID3D11ShaderResourceView> pic;
        c->PSGetShaderResources(0,1,&pic);
        D3D11_TEXTURE2D_DESC q{};
        auto ink=asTexture(pic.Get(),q);
        D3D11_VIEWPORT v{};UINT len=1;c->RSGetViewports(&len,&v);
        UINT stride=0,offset=0;Ptr<ID3D11Buffer> vb;
        c->IAGetVertexBuffers(0,1,&vb,&stride,&offset);
        Ptr<ID3D11BlendState> blend;c->OMGetBlendState(&blend,nullptr,nullptr);
        D3D11_BLEND_DESC b{};if(blend)blend->GetDesc(&b);
        auto& info=b.RenderTarget[0];
        std::fprintf(trace_,"%u %u %u %u %d %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %d %d %d %d\n",
            draws_,kind,n,first,base,stride,key(t.Get()),d.Width,d.Height,unsigned(d.Format),key(z.Get()),key(vs.Get()),key(ps.Get()),
            key(ink.Get()),q.Width,q.Height,unsigned(q.Format),unsigned(info.BlendEnable),unsigned(info.SrcBlend),unsigned(info.DestBlend),
            int(v.TopLeftX),int(v.TopLeftY),int(v.Width),int(v.Height));
    }
public:
    // Opt-in roster checks need only the model passes. Never write the
    // combined screen, UI, requested draw snapshots or XR image in this mode.
    static bool portraitOnly() noexcept {
        static const bool value=GetFileAttributesA(GW2VR_AUDIT_DIR "portrait-only")!=INVALID_FILE_ATTRIBUTES;
        return value;
    }
    static bool requested() noexcept {
        static const bool flag=GetFileAttributesA(GW2VR_AUDIT_DIR "panels")!=INVALID_FILE_ATTRIBUTES;
        return flag;
    }
    static void draw(ID3D11DeviceContext* c,unsigned kind,unsigned n,unsigned first,int base) noexcept {
        if(active_)active_->event(c,kind,n,first,base);
    }
    static void moment(unsigned n,bool map) noexcept {
        if(active_ && n<6)active_->seen_[n+(map?6:0)]=active_->draws_+1;
    }
    void stop() noexcept {
        if(active_==this)active_=nullptr;
        if(trace_)std::fclose(trace_);
        if(states_)std::fclose(states_);
        trace_=states_=nullptr;
        for(auto& p:pictures_)p={};
        used_=0;context_=nullptr;
    }
    ~PanelAudit(){stop();}
    void present(IDXGISwapChain* swap,unsigned phase,bool world,bool ui,bool game,unsigned map,
                 Tex* strip,unsigned count) noexcept {
        if(!requested())return;
        const auto now=GetTickCount64();
        if(!begin_) {
            begin_=now;
            if(!reserve(18000000) || fopen_s(&states_,GW2VR_AUDIT_DIR "panel-phases.tsv","wx") || !states_)return;
            std::fprintf(states_,"ms phase world ui game map draws n w0 w1 w2 w3 w4 w5 m0 m1 m2 m3 m4 m5\n");
        }
        if(!states_ || !swap || now-begin_>=900000 || steps_>=110000 || storage::stopped()){stop();return;}
        active_=nullptr;
        Ptr<ID3D11Device> dev;Ptr<ID3D11DeviceContext> ctx;
        if(FAILED(swap->GetDevice(IID_PPV_ARGS(&dev)))){stop();return;}
        dev->GetImmediateContext(&ctx);
        if(trace_) {
            Ptr<Tex> back;
            if(ctx.Get()==context_ && SUCCEEDED(swap->GetBuffer(0,IID_PPV_ARGS(&back)))) {
                D3D11_TEXTURE2D_DESC d{};back->GetDesc(&d);
                std::fprintf(trace_,"# back %u %u %u %u\n",key(back.Get()),d.Width,d.Height,unsigned(d.Format));
                save(back.Get(),99999);
                if(layers_ && strip && count<=6 && (!portraitOnly() || count==6 || count==5))
                    for(unsigned i=0;i<count;++i)save(strip,99000+i,d.Height*i,d.Height);
                for(unsigned j=0;j<used_;++j)dump(pictures_[j]);
            }
            for(auto& p:pictures_)p={};
            used_=0;
            std::fclose(trace_);trace_=nullptr;
        }
        if(steps_++<110000) {
            std::fprintf(states_,"%llu %u %u %u %u %u %u %u",now-begin_,phase,unsigned(world),unsigned(ui),unsigned(game),map,draws_,number_);
            for(auto& n:seen_){std::fprintf(states_," %u",n);n=0;}
            std::fprintf(states_,"\n");
            if(now-last_>250) {std::fflush(states_);last_=now;}
        }
        if(cmd_<=42 && !armed_ && now>=nextPoll_) {
            nextPoll_=now+110;
            char path[1024]{};
            std::snprintf(path,sizeof path,GW2VR_AUDIT_DIR "panel-%02u.txt",cmd_);
            FILE* fp=nullptr;
            if(!fopen_s(&fp,path,"r") && fp) {
                unsigned big=0;
                if(fscanf_s(fp,"%u %u %u",&nextPhase_,&big,&gap_)==3) {
                    large_=big==1 || big==2;layers_=big==2 || big==3;armed_=true;
                    for(auto& x:saveAt_)if(fscanf_s(fp,"%u",&x)!=1)x=0;
                }
                std::fclose(fp);
            }
        }
        if(armed_ && (phase==nextPhase_ || nextPhase_==9 || (nextPhase_==8 && draws_>2 && draws_<80) ||
                       (count && nextPhase_==10+count))) {
            if(gap_)--gap_;
            else if(reserve(1500000)) {
                number_=cmd_++;armed_=false;
                char path[1024]{};
                std::snprintf(path,sizeof path,GW2VR_AUDIT_DIR "panel-%02u.tsv",number_);
                if(!fopen_s(&trace_,path,"wx") && trace_) {
                    std::fprintf(trace_,"id kind n first base stride rt w h fmt z vs ps t tw th tf blend src dst x y vw vh\n");
                }
            }
        }
        context_=ctx.Get();draws_=0;active_=this;
    }
};
} // namespace vr::audit
