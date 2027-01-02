#pragma once
#include "TravelScreen.h"
#include "MapTransfer.h"
#include "PortraitStereo.h"
#ifdef GW2VR_TEST_MAP_CHECK
#include "MapStudy.h"
#endif
#include <algorithm>
#include <d3d11.h>
#include <wrl/client.h>

namespace vr {
// Game thread only. Tap the game's actual painting order before it flattens
// the picture. Replay just the validated model pass, on private surfaces.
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
    PortraitStereo model_;
    MapTransfer scaled_;
    PortraitView eyes_{};
    PanelLayers portrait_=PanelLayers::Portrait;
    // Follow the first model batch from the depth-only pass to the
    // auxiliary target, then through the depth resolve to the painting.
    // Do not identify characters by their shader, armor or vertex layout.
    // Store only draw parameters local to this Present.
    struct FirstBatch {
        UINT count{},first{},stride{};
        INT base{};
        bool matches(const FirstBatch& b) const noexcept {
            return count && count==b.count && first==b.first && base==b.base && stride==b.stride;
        }
    };
    struct Progress {
        FirstBatch depth{},prepass{},expected{};
        unsigned events{},cards{},large{},filled{};
        bool art{},candidate{},actor{},decoration{},raw{},labels{},scaled{},mapCopy{};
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
    bool prepare(PanelLayers mode,unsigned row) noexcept {
        if(row>=unsigned(mode) || !validLayers(mode,panelFor(mode,GamePanel::Ordinary),w_,h_))return false;
        // Reuse the first three rows whichever way this frame ends.
        // If support changes mid-frame, migrate only this painting, never
        // an eye left behind from a different character or a prior Present.
        const bool banks=portraitLayers(mode) && atlas_ && portraitLayers(PanelLayers(rows_));
        if(!atlas_ || (rows_!=unsigned(mode) && !(banks && row<3))) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w_;d.Height=h_*unsigned(mode);
            d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
            d.Usage=D3D11_USAGE_DEFAULT;
            if(mode==PanelLayers::Map)d.BindFlags=D3D11_BIND_RENDER_TARGET;
            Ptr<Tex> next;
            if(FAILED(device_->CreateTexture2D(&d,nullptr,&next)))return false;
            if(banks && row>=3) {
                const D3D11_BOX box{0,0,0,w_,3*h_,1};
                context_->CopySubresourceRegion(next.Get(),0,0,0,0,atlas_.Get(),0,&box);
                p_.filled&=7;
            } else p_.filled=0;
            atlas_=std::move(next);
            rows_=unsigned(mode);
        }
        return true;
    }
    void save(Tex* from,PanelLayers mode,unsigned row) noexcept {
        if(!from || !prepare(mode,row))return;
        context_->CopySubresourceRegion(atlas_.Get(),0,0,row*h_,0,from,0,nullptr);
        p_.filled|=1u<<row;
    }
    void done(PanelLayers mode) noexcept {
        if(atlas_ && rows_==unsigned(mode) && p_.filled==(1u<<rows_)-1)p_.complete=mode;
        active_=nullptr;
        paint_.Reset();resolve_.Reset();
    }
    void draw(unsigned n,const PortraitStereo::Call& call) noexcept {
        if(++p_.events>1800){active_=nullptr;return;}
        auto* c=context_.Get();
        const unsigned s=stride(c);
#ifdef GW2VR_TEST_MAP_CHECK
        if(map_)mapstudy::log.draw(c,n,s,paint_.Get(),resolve_.Get());
#endif
        // After the final scene blit, capture immediately before the first
        // UI paint. If the carousel has faded out the blit may be last.
        const bool ui=s==32 || s==56 || s==80 || s==64;
        if(p_.raw && !map_ && !ui && s!=12 && s!=20)return;
        const bool opening=call.issue && p_.cards && !map_ && !p_.actor && n && n%3==0;
        if(!opening && !p_.actor && n!=6 && n!=4 && !ui && s!=40)return;
        if(map_ && p_.labels && s!=32 && !p_.mapCopy)return;
        Ptr<ID3D11RenderTargetView> view;
        Ptr<ID3D11DepthStencilView> z;
        c->OMGetRenderTargets(1,&view,opening?z.GetAddressOf():nullptr);
        D3D11_TEXTURE2D_DESC d{};
        auto t=texture(view.Get(),d);
        const FirstBatch batch{n,call.first,s,call.base};
        if(opening && z) {
            if(!view && !p_.depth.count)p_.depth=batch;
            else if(t && t!=paint_ && full(d)) {
                // The model's surface pass precedes the readable depth.
                // Run the same geometry while its inputs are still bound.
                if(batch.matches(p_.depth))p_.prepass=batch;
                if((p_.prepass.count || (!p_.depth.count && (s==40 || s==56))) &&
                   validLayers(PanelLayers::StereoPortrait,GamePanel::CharacterSelect,w_,h_))
                    model_.surface(c,call,n,s,t.Get(),z.Get(),eyes_);
            }
        }
        // The character's prepass reads full-size D24 into a float
        // target. The later, similar resolve between paint cards is not
        // the model. A missing resolve means ordinary portrait layers.
        if(call.issue && p_.cards && !map_ && n==4 && s==20 &&
           d.Format==DXGI_FORMAT_R32_FLOAT && d.Width==w_ && d.Height==h_) {
            if(p_.actor)p_.decoration=true;
            else {
                p_.expected=p_.prepass;
                p_.depth=p_.prepass={};
                if(validLayers(PanelLayers::StereoPortrait,GamePanel::CharacterSelect,w_,h_)) {
                    model_.sample(c,w_,h_,eyes_);
                    model_.resolve(c,call,t.Get());
                }
            }
        }
        if(!t || !full(d)) {
            // Render sampling can change the scale of the map painting
            // independently of the desktop and of the headset. Only
            // follow a tile pass, never a scaled loading image or model.
            if(t && map_ && !p_.art && !p_.labels && (s==72 || s==32) &&
               MapTransfer::fits(w_,h_,d)) {
                if(s==72 && n==6){
                    if(t!=paint_){p_.cards=0;paint_=t;}
                    ++p_.cards;
                } else if(s==32 && p_.cards && t==paint_){
                    p_.labels=true;
                    p_.scaled=scaled_.save(device_.Get(),c,t.Get(),view.Get(),d);
                    if(!p_.scaled)active_=nullptr;
                }
            }
            if(p_.raw && resolve_ && s==20 && n==4) {
                save(resolve_.Get(),portrait_,4);
                done(portrait_);
            }
            return;
        }
        // The original full-screen triangle reads those surfaces before
        // any model material uses its output. Verify the actual texture.
        if(opening && !z && s==12 && n==3 && t!=paint_)model_.shade(c,call,t.Get());
        if(p_.mapCopy) {
            if(t==resolve_) {save(t.Get(),PanelLayers::Map,1);done(PanelLayers::Map);}
            return;
        }
        if(p_.raw) {
            if(s==12 && n==6)resolve_=t;
            else if(ui && resolve_ && resolve_==t) {
                save(t.Get(),portrait_,4);
                done(portrait_);
            }
            return;
        }
        if(p_.actor) {
            if(s==12 && n==6) {
                if(model_.complete()) {
                    portrait_=PanelLayers::StereoPortrait;
                    save(model_.eye(0),portrait_,3);
                    if(rows_==6 && (p_.filled&8))save(model_.eye(1),portrait_,5);
                    if(!(p_.filled&32))portrait_=PanelLayers::Portrait;
                }
                if(portrait_==PanelLayers::Portrait)save(paint_.Get(),portrait_,3);
                model_.finish();
                resolve_=t;
                p_.raw=true;
            } else if(t==paint_) {
                // Once painting resumes, the remaining cards AND their
                // animated particles use the painting's camera. Its depth
                // law cannot be transformed with the preview's lens.
                if(s==72 && n==6)p_.decoration=true;
                model_.draw(c,call,n,p_.decoration);
            }
            return;
        }
        // The auxiliary and shadow passes can be disabled. Keep the
        // established skinned mesh path when that extra proof is absent.
        const bool confirmed=opening && z && p_.expected.matches(batch);
        if(p_.cards && !map_ && t==paint_ && (confirmed || ((s==40 || s==56) && n>12))) {
            if(!(p_.filled&1))save(t.Get(),PanelLayers::Portrait,0);
            if(!(p_.filled&2))save(t.Get(),PanelLayers::Portrait,1);
            save(t.Get(),PanelLayers::Portrait,2);
            p_.actor=true;
            if(call.issue && model_.start(c,t.Get()))model_.draw(c,call,n,false);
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
                model_.reset();p_.art=true;return;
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
            // The transfer into the full client is distinct from the
            // square compass pass. Observe the same source resource.
            // Never publish a scaled painting without the client blend.
            if(s==72 && n==6 && !p_.labels) {
                if(t!=paint_){p_.cards=0;paint_=t;}
                ++p_.cards;
            } else if(p_.cards && !p_.labels && s==32 && paint_==t) {
                save(t.Get(),PanelLayers::Map,0);
                p_.labels=true;
            } else if(p_.labels && s==32 && ink==paint_ && t!=paint_) {
                if(p_.scaled){
                    if(!prepare(PanelLayers::Map,0) ||
                       !scaled_.transfer(device_.Get(),c,call,n,source.Get(),t.Get(),view.Get(),atlas_.Get(),w_,h_)){
                        active_=nullptr;
                        return;
                    }
                    p_.filled|=1;
                } else if(!full(q) || !(p_.filled&1))return;
                p_.mapCopy=true;
                resolve_=t;
            }
            return;
        }
        if(s!=72 || n!=6 || p_.art)return;
        // Do not carry an incomplete model sequence over a painting card.
        if(t==paint_) {
            p_.depth=p_.prepass=p_.expected={};
            model_.finish();
        }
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
        model_.finish();
        if(portraitLayers(p_.complete))
            nextMiddle_=std::clamp((p_.cards+1)/2,3u,96u);
    }
    void begin(ID3D11Device* device,unsigned w,unsigned h,bool map,PortraitView eyes={}) noexcept {
        finish();p_={};portrait_=PanelLayers::Portrait;
        if(!map && map_)scaled_.reset();
        if(device_.Get()!=device || w_!=w || h_!=h) {
            scaled_.reset();model_.reset();atlas_.Reset();rows_=0;nextMiddle_=10;
            context_.Reset();device_=device;
            w_=w;h_=h;
            if(device)device->GetImmediateContext(&context_);
        }
        if(map && !map_)model_.reset();
        model_.nextFrame();
        map_=map;eyes_=eyes;
#ifdef GW2VR_TEST_MAP_CHECK
        mapstudy::log.begin(map);
#endif
        if(context_ && w && h)active_=this;
    }
    void reset() noexcept {begin(nullptr,0,0,false);}
    PanelLayers layers() const noexcept {return p_.complete;}
    Tex* pixels() const noexcept {return p_.complete==PanelLayers::None?nullptr:atlas_.Get();}
    static void observe(ID3D11DeviceContext* c,unsigned n,const PortraitStereo::Call& call={}) noexcept {
        if(active_ && active_->context_.Get()==c)active_->draw(n,call);
    }
};
} // namespace vr
