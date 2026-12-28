#pragma once
#include "TravelScreen.h"
#include <algorithm>
#include <d3d11.h>
#include <wrl/client.h>

namespace vr {
// Game thread only. Tap the game's actual painting order before it flattens
// the picture. No replay, state changes, asset names, readback or time history.
// Only the active immediate context can contribute to a given Present.
class PanelCapture {
    using Tex=ID3D11Texture2D;
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    inline static thread_local PanelCapture* active_{};
    Ptr<ID3D11Device> device_;
    Ptr<ID3D11DeviceContext> context_;
    Ptr<Tex> atlas_,paint_,resolve_;
    unsigned w_{},h_{},rows_{};
    bool map_{};
    struct Progress {
        unsigned events{},cards{},large{},filled{};
        bool art{},candidate{},actor{},raw{},labels{},mapCopy{};
        PanelLayers complete{};
    } p_;
    unsigned nextMiddle_=10;
    static Ptr<Tex> texture(ID3D11View* v,D3D11_TEXTURE2D_DESC& d) noexcept {
        Ptr<ID3D11Resource> r;
        Ptr<Tex> t;
        if(v)v->GetResource(&r);
        if(r && SUCCEEDED(r.As(&t)))t->GetDesc(&d);
        return t;
    }
    static unsigned stride(ID3D11DeviceContext* c) noexcept {
        UINT size=0,offset=0;
        Ptr<ID3D11Buffer> vb;
        c->IAGetVertexBuffers(0,1,&vb,&size,&offset);
        return size;
    }
    bool full(const D3D11_TEXTURE2D_DESC& d) const noexcept {
        return d.Width==w_ && d.Height==h_ && d.ArraySize==1 && d.SampleDesc.Count==1 &&
            (d.Format==DXGI_FORMAT_B8G8R8A8_UNORM || d.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS ||
             d.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB);
    }
    void save(Tex* from,PanelLayers mode,unsigned row) noexcept {
        if(!from || row>=unsigned(mode) || !validLayers(mode,panelFor(mode,GamePanel::Ordinary),w_,h_))return;
        if(!atlas_ || rows_!=unsigned(mode)) {
            atlas_.Reset();
            p_.filled=0;
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w_;d.Height=h_*unsigned(mode);
            d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
            d.Usage=D3D11_USAGE_DEFAULT;
            if(FAILED(device_->CreateTexture2D(&d,nullptr,&atlas_)))return;
            rows_=unsigned(mode);
        }
        context_->CopySubresourceRegion(atlas_.Get(),0,0,row*h_,0,from,0,nullptr);
        p_.filled|=1u<<row;
    }
    void done(PanelLayers mode) noexcept {
        if(atlas_ && rows_==unsigned(mode) && p_.filled==(1u<<rows_)-1)p_.complete=mode;
        active_=nullptr;
        paint_.Reset();resolve_.Reset();
    }
    void draw(unsigned n) noexcept {
        if(++p_.events>1800){active_=nullptr;return;}
        auto* c=context_.Get();
        const unsigned s=stride(c);
        // After the final scene blit, capture immediately before the first
        // UI paint. If the carousel has faded out the blit may be last.
        const bool ui=s==32 || s==56 || s==80 || s==64;
        if(p_.raw && !map_ && !ui && s!=12 && s!=20)return;
        if(n!=6 && n!=4 && !ui && s!=40)return;
        if(map_ && p_.labels && s!=32 && !p_.mapCopy)return;
        Ptr<ID3D11RenderTargetView> view;
        c->OMGetRenderTargets(1,&view,nullptr);
        D3D11_TEXTURE2D_DESC d{};
        auto t=texture(view.Get(),d);
        if(!t || !full(d)) {
            if(p_.raw && resolve_ && s==20 && n==4) {
                save(resolve_.Get(),PanelLayers::Portrait,4);
                done(PanelLayers::Portrait);
            }
            return;
        }
        if(p_.mapCopy) {
            if(t==resolve_) {save(t.Get(),PanelLayers::Map,1);done(PanelLayers::Map);}
            return;
        }
        if(p_.raw) {
            if(s==12 && n==6)resolve_=t;
            else if(ui && resolve_ && resolve_==t) {
                save(t.Get(),PanelLayers::Portrait,4);
                done(PanelLayers::Portrait);
            }
            return;
        }
        if(p_.actor) {
            if(s==12 && n==6) {
                save(paint_.Get(),PanelLayers::Portrait,3);
                resolve_=t;
                p_.raw=true;
            }
            return;
        }
        if(p_.cards && !map_ && t==paint_ && (s==40 || s==56) && n>12) {
            // The first full-size character mesh is preceded by shadows on
            // other targets. Never treat the shadow mesh as the character.
            if(!(p_.filled&1))save(t.Get(),PanelLayers::Portrait,0);
            if(!(p_.filled&2))save(t.Get(),PanelLayers::Portrait,1);
            save(t.Get(),PanelLayers::Portrait,2);
            p_.actor=true;
            return;
        }
        if(!p_.cards && p_.events>32 && !map_ && !p_.art){active_=nullptr;return;}
        if((!p_.art && n!=6 && !map_) || (!ui && s!=72))return;
        Ptr<ID3D11ShaderResourceView> source;
        c->PSGetShaderResources(0,1,&source);
        D3D11_TEXTURE2D_DESC q{};
        const auto ink=texture(source.Get(),q);
        if(!ink)return;
        // Loading is a solid swatch, a large painting, then border strips,
        // typography and the animated spinner. It has no world callbacks.
        // Inspect this prefix even during a stale Mumble map flag.
        if(!p_.cards && !p_.art && s==56 && n==6 && p_.events<=12) {
            if(q.Width<=8 && q.Height<=8) {p_.candidate=true;paint_=t;return;}
            if(p_.candidate && paint_==t && q.Width>=512 && q.Height>=256) {
                p_.art=true;return;
            }
        }
        if(p_.art && paint_==t && ui) {
            // Leave the painted matte with the artwork. In some maps an
            // icon, rather than text, is the first foreground draw.
            if(s==56 && n==6 && q.Width>=512 && q.Height<=64)return;
            save(t.Get(),PanelLayers::Loading,0);
            done(PanelLayers::Loading);
            return;
        }
        if(map_) {
            // The map is a full-client tile pass, distinct from the later
            // square compass pass. The transfer back into the window is a
            // separate blend. Capture its output so the menu delta is exact.
            if(s==72 && n==6 && !p_.labels) {
                if(t!=paint_){p_.cards=0;paint_=t;}
                ++p_.cards;
            } else if(p_.cards && !p_.labels && s==32 && paint_==t) {
                save(t.Get(),PanelLayers::Map,0);
                p_.labels=true;
            } else if(p_.labels && s==32 && ink==paint_ && t!=paint_ && full(q)) {
                p_.mapCopy=true;
                resolve_=t;
            }
            return;
        }
        if(s!=72 || n!=6 || p_.art)return;
        if(!p_.cards)paint_=t;
        if(paint_!=t)return;
        // The seven paintings have different numbers of translucent cards.
        // Keep a complete sky and two increasing foreground bands. Existing
        // particles and clouds stay in their native order within each band.
        if(p_.large && p_.cards>=2 && !(p_.filled&1))save(t.Get(),PanelLayers::Portrait,0);
        // A different painting can start with several tiny masks instead
        // of its sky. Never put the "middle" before the first valid bank,
        // even on the first frame following a change of painting.
        if((p_.filled&1) && !(p_.filled&2) && p_.cards>=nextMiddle_)
            save(t.Get(),PanelLayers::Portrait,1);
        ++p_.cards;
        if(q.Width>=512 && q.Height>=256)++p_.large;
    }
public:
    ~PanelCapture(){finish();}
    void finish() noexcept {
        if(active_==this)active_=nullptr;
        paint_.Reset();resolve_.Reset();
        if(p_.complete==PanelLayers::Portrait)
            nextMiddle_=std::clamp((p_.cards+1)/2,3u,96u);
    }
    void begin(ID3D11Device* device,unsigned w,unsigned h,bool map) noexcept {
        finish();p_={};
        if(device_.Get()!=device || w_!=w || h_!=h) {
            atlas_.Reset();rows_=0;nextMiddle_=10;
            context_.Reset();device_=device;
            w_=w;h_=h;
            if(device)device->GetImmediateContext(&context_);
        }
        map_=map;
        if(context_ && w && h)active_=this;
    }
    void reset() noexcept {begin(nullptr,0,0,false);}
    PanelLayers layers() const noexcept {return p_.complete;}
    Tex* pixels() const noexcept {return p_.complete==PanelLayers::None?nullptr:atlas_.Get();}
    static void observe(ID3D11DeviceContext* c,unsigned n) noexcept {
        if(active_ && active_->context_.Get()==c)active_->draw(n);
    }
};
} // namespace vr
