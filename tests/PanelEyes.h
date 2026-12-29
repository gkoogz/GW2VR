#pragma once
// FrameHost only. Opt-in capture of the finished simulated eye pair on
// the stage. No Windows capture or input is linked into this renderer.
#include "PanelAudit.h"
#include "FakeXR.h"
#include "TravelScreen.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdio>
#include <cmath>

namespace vr::audit {
class PanelEyes {
    FILE* file_{};
    uint64_t since_{},poll_{},flush_{},bytes_{460'000'000};
    unsigned sample_{},serial_{},shots_{},wait_{},requested_{},want_{},pose_{},frames_{};
    unsigned previous_{},seen_{},settle_=6;
    bool active_{},tried_{};
    bool take(uint64_t n) noexcept {
        if(n>bytes_ || !storage::reserve(n))return false;
        bytes_-=n;return true;
    }
    void close() noexcept {
        if(file_)std::fclose(file_);
        file_=nullptr;active_=false;
    }
    static void look(unsigned pose) noexcept {
        fake::Head head{};
        if(pose==1)head={.12f,-.16f,-.095f,.028f,0};
        if(pose==2)head={-.12f,-.16f,.095f,.028f,0};
        if(pose==3)head={0,-.58f};
        if(pose==4)head={1.45f,0};
        if(pose==5)head={3.12f,.07f};
        if(pose==6){head.y=.105f;head.roll=.38f;}
        if(pose==7){head.y=-.105f;head.roll=-.38f;}
        if(pose==8)head.roll=.60f;
        fake::setHead(head);
    }
public:
    static bool enabled() noexcept {
        static const bool yes=GetFileAttributesA(GW2VR_AUDIT_DIR "panel-eyes")!=INVALID_FILE_ATTRIBUTES;
        return yes;
    }
    ~PanelEyes(){close();}
    void begin(PanelLayers layers,float opacity) noexcept {
        sample_=0;
        if(!enabled())return;
        const auto now=GetTickCount64();
        if(!tried_) {
            tried_=true;since_=now;
            if(take(20'000'000) && !fopen_s(&file_,GW2VR_AUDIT_DIR "panel-vr.tsv","wx") && file_) {
                std::fprintf(file_,"ms packet panel layers stored paint opacity room ray hold projected staged ready geometry kind sample request pose x y\n");
                active_=true;
            }
        }
        if(!active_)return;
        if(++frames_>72000 || now-since_>600000 || storage::stopped()){close();return;}
        const unsigned count=unsigned(layers);
        if(count!=previous_) {previous_=count;wait_=0;}
        if(shots_>=30)return;
        // Independent requests are for one pair. A fixed number of
        // automatic samples cover screens shorter than a round trip.
        if(!requested_ && now>=poll_) {
            poll_=now+120;
            char path[1024]{};
            std::snprintf(path,sizeof path,GW2VR_AUDIT_DIR "eye-%02u.txt",serial_+1);
            FILE* f=nullptr;
            if(!fopen_s(&f,path,"r") && f) {
                if(fscanf_s(f,"%u %u",&want_,&pose_)==2) {
                    // A game-side pass gets its view on the next Present.
                    // Optional settle count allows a paired paint capture.
                    if(fscanf_s(f,"%u",&settle_)!=1 || settle_<6 || settle_>300)settle_=6;
                    requested_=++serial_;
                    wait_=0;
                    look(pose_);
                }
                std::fclose(f);
            }
        }
        if(opacity<.94f || !count)return;
        ++wait_;
        if((requested_ && (count==want_ || !want_) && wait_>=settle_) ||
           (!requested_ && !(seen_&(1u<<count)) && wait_>=5) ||
           (!requested_ && count==1 && !(seen_&16) && wait_>=78)) {
            if(count==1 && wait_>=78)seen_|=16;
            seen_|=1u<<count;
            sample_=++shots_;
        }
    }
    void eye(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,unsigned index) noexcept {
        if(!sample_ || !ctx || !rt || index>1 || PanelAudit::portraitOnly())return;
        using Microsoft::WRL::ComPtr;
        ComPtr<ID3D11Resource> source;rt->GetResource(&source);
        ComPtr<ID3D11Texture2D> t,copy;
        if(!source || FAILED(source.As(&t)))return;
        D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);
        if(!d.Width || d.Width>2048 || d.Height>2048 || d.ArraySize!=1 || d.SampleDesc.Count!=1 ||
           !((d.Format>=27 && d.Format<=29) || d.Format==87 || d.Format==90 || d.Format==91) ||
           !take(uint64_t(d.Width)*d.Height*3+256))return;
        ComPtr<ID3D11Device> device;ctx->GetDevice(&device);
        d.BindFlags=d.MiscFlags=0;d.MipLevels=1;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.Usage=D3D11_USAGE_STAGING;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&copy)))return;
        ctx->CopySubresourceRegion(copy.Get(),0,0,0,0,t.Get(),0,nullptr);
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&m)))return;
        char path[1024]{};
        std::snprintf(path,sizeof path,GW2VR_AUDIT_DIR "screen-%02u-%c.ppm",sample_,index?'R':'L');
        FILE* f=nullptr;
        if(!fopen_s(&f,path,"wbx") && f) {
            std::fprintf(f,"P6\n%u %u\n255\n",d.Width,d.Height);
            unsigned char row[2048*3]{};
            const auto r=d.Format>=87?2:0;
            for(UINT y=0;y<d.Height;++y) {
                auto* p=static_cast<const unsigned char*>(m.pData)+size_t(y)*m.RowPitch;
                for(UINT x=0;x<d.Width;++x,p+=4){row[3*x]=p[r];row[3*x+1]=p[1];row[3*x+2]=p[2-r];}
                if(std::fwrite(row,3,d.Width,f)!=d.Width)break;
            }
            std::fclose(f);
        }
        ctx->Unmap(copy.Get(),0);
    }
    void end(uint64_t packet,GamePanel source,PanelLayers layers,PanelLayers stored,uint64_t paint,
             float opacity,float room,bool ray,bool hold,bool projected,bool staged,bool ready,
             bool geometry,unsigned kind,float x,float y) noexcept {
        if(!active_)return;
        const auto now=GetTickCount64();
        std::fprintf(file_,"%llu %llu %u %u %u %llu %.4f %.4f %u %u %u %u %u %u %u %u %u %u %.5f %.5f\n",
            now-since_,packet,unsigned(source),unsigned(layers),unsigned(stored),paint,opacity,room,
            unsigned(ray),unsigned(hold),unsigned(projected),unsigned(staged),unsigned(ready),unsigned(geometry),
            kind,sample_,requested_,pose_,x,y);
        if(sample_ && requested_) {look(0);requested_=pose_=0;}
        if(sample_ || now-flush_>=300){std::fflush(file_);flush_=now;}
    }
};
} // namespace vr::audit
