#include "HudExtract.h"
#ifdef GW2VR_TEST_PANEL_MAPS
#include "PanelMap.h"
#endif
#include "ComputeBindings.h"
#include <chrono>
#include "HudLabels.h"
#ifdef GW2VR_TEST_HUD_SCAN
#include "../tests/HudScanTrial.h"
#endif
#include "HudPrograms.h"
#ifdef GW2VR_TEST_HUD_BLANK
#include "HudBlankProgram.h"
#include "../tests/HudBlankTrial.h"
#ifdef GW2VR_TEST_COPY_TIME
#include "CardTime.h"
#endif
#endif
#ifdef GW2VR_TEST_POST_COST
#include "../tests/PostCost.h"
#endif
#include <algorithm>
#include <cmath>

namespace vr {
namespace {
DXGI_FORMAT input(DXGI_FORMAT f) noexcept {
    switch(f) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:case DXGI_FORMAT_B8G8R8A8_UNORM:case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    default:return DXGI_FORMAT_UNKNOWN;
    }
}
bool plain(const D3D11_TEXTURE2D_DESC& d) noexcept {
    return d.ArraySize==1 && d.MipLevels==1 && d.SampleDesc.Count==1;
}
bool owned(ID3D11DeviceChild* item,ID3D11Device* dev) noexcept {
    ComPtr<ID3D11Device> owner;
    if(!item)return false;
    item->GetDevice(&owner);return owner.Get()==dev;
}
// The shader admits a single inset rectangle. Its right edge is within
// max(6,1.2% width) of the client edge before the two-pixel inset and
// whole-tile rounding. Search just that band, only on a possible overlap.
HudFrame::Area mapBounds(const HudFrame& f,const uint32_t* cells,unsigned pitch) noexcept {
    if(!f.compassTiles || !cells)return {};
    const unsigned w=(f.width+3)/4,h=(f.height+3)/4;
    const unsigned band=(3*w+249)/250+3;
    if(w<band || pitch<w)return {};
    auto map=[](uint32_t word) {return ((word>>16)&31u)>16;};
    for(unsigned y=0;y<h;++y){
        const auto* row=cells+size_t(y)*pitch;
        for(unsigned r=w;r>w-band;--r)if(map(row[r-1])){
            unsigned l=r-1;
            while(l && map(row[l-1]))--l;
            const unsigned rows=f.compassTiles/(r-l);
            if(!rows || (r-l)*rows!=f.compassTiles || r*4>f.width || (y+rows)*4>f.height)return {};
            const HudFrame::Area a{4*l,4*y,4*r,4*(y+rows)};
            return a;
        }
    }
    return {};
}
} // namespace

bool HudExtract::Image::bind(ID3D11Device* dev,ID3D11Texture2D* image){
    if(!owned(image,dev))return false;
    if(texture.Get()!=image){texture=image;view.Reset();}
    return view || SUCCEEDED(dev->CreateShaderResourceView(image,nullptr,&view));
}
bool HudExtract::Image::copy(ID3D11Device* dev,ID3D11DeviceContext* ctx,ID3D11Texture2D* src){
    if(!owned(src,dev))return false;
    D3D11_TEXTURE2D_DESC d{};src->GetDesc(&d);d.Format=input(d.Format);
    if(!plain(d) || d.Format==DXGI_FORMAT_UNKNOWN)return false;
    D3D11_TEXTURE2D_DESC old{};if(texture)texture->GetDesc(&old);
    if(old.Width!=d.Width || old.Height!=d.Height || old.Format!=d.Format){
        d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags=d.CPUAccessFlags=0;
        Texture temp;
        if(FAILED(dev->CreateTexture2D(&d,nullptr,&temp)) || !bind(dev,temp.Get()))return false;
    }
    if(!view)return false;
    ctx->CopyResource(texture.Get(),src);return true;
}

bool HudExtract::initialize(ID3D11DeviceContext* c) {
    if(!c || c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return false;
    if(ctx_.Get()==c && device_)return valid_;
    if(ctx_ || device_)reset();
    if(FAILED(c->QueryInterface(IID_PPV_ARGS(&ctx_))))return false;
    ctx_->GetDevice(&device_);
    auto* d=device_.Get();
    if(!d || d->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0)return false;
    D3D11_BUFFER_DESC cb{};cb.ByteWidth=16;cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SAMPLER_DESC s{};
    s.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    s.ComparisonFunc=D3D11_COMPARISON_NEVER;s.MaxAnisotropy=1;
    valid_=SUCCEEDED(d->CreateComputeShader(hudProgram::cs,sizeof(hudProgram::cs),nullptr,&extract_)) &&
        SUCCEEDED(d->CreateBuffer(&cb,nullptr,&constants_)) && SUCCEEDED(d->CreateSamplerState(&s,&linear_));
    // An optional program must never block the base interface.
    if(valid_)d->CreateComputeShader(hudProgram::csPanel,sizeof(hudProgram::csPanel),nullptr,&panelExtract_);
#ifdef GW2VR_TEST_HUD_BLANK
    if(valid_)d->CreateComputeShader(hudProgram::csBlank,sizeof(hudProgram::csBlank),nullptr,&blank_);
    if(valid_)d->CreateComputeShader(hudProgram::csWitness,sizeof(hudProgram::csWitness),nullptr,&witness_);
#endif
    return valid_;
}

bool HudExtract::nameEdge(void* opaque,ID3D11DeviceContext* c,bool beginning,bool resumed) noexcept {
    auto& self=*static_cast<HudExtract*>(opaque);
    ComPtr<ID3D11RenderTargetView> view;
    c->OMGetRenderTargets(1,&view,nullptr);
    if(!view)return false;
    ComPtr<ID3D11Resource> resource;
    view->GetResource(&resource);
    const auto key=reinterpret_cast<uintptr_t>(resource.Get());
    if((!beginning || resumed) && (!self.target_ || self.target_!=key))return false;
    if(resumed && (!self.namePass_ || self.resumed_))return false;
    Texture source;
    if(FAILED(resource.As(&source)))return false;
    D3D11_TEXTURE2D_DESC d{};
    source->GetDesc(&d);
    if(d.Width<64 || d.Height<64 || d.Width>8192 || d.Height>8192 ||
       uint64_t(d.Width)*d.Height>12*1024*1024 || 2*d.Height+(d.Height+2)/3>D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)
        return false;
    if(!beginning || resumed){
        D3D11_TEXTURE2D_DESC original{};
        if(!self.startInk_.texture)return false;
        self.startInk_.texture->GetDesc(&original);
        if(original.Width!=d.Width || original.Height!=d.Height ||
           input(original.Format)!=input(d.Format))return false;
    }
    Image& image=resumed ? (beginning?self.resumedStart_:self.resumedEnd_) :
                           (beginning?self.startInk_:self.endInk_);
    if(!image.copy(self.device_.Get(),c,source.Get()))return false;
    if(beginning)self.target_=key;
    else if(resumed)self.resumed_=true;
    else self.namePass_=true;
    return true;
}

bool HudExtract::resize(unsigned w,unsigned h) {
    if(w && h && w==width_ && h==height_ && gridOut_)return true;
    if(w<64 || h<64 || w>8192 || h>8192 || uint64_t(w)*h>1024u*1024*12)return false;
    width_=height_=0;
    latest_={};grid_.Reset();gridOut_.Reset();slots_={};
    const auto d=device_.Get();
    D3D11_TEXTURE2D_DESC map{};
    // Combat text can cross a tooltip at any height. Keep the panel
    // separate over the whole screen when the GPU texture limits allow.
    constexpr unsigned limit=D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    extraRows_=3*h<=limit ? h:(h+2)/3;
    nameRows_=2*h+extraRows_<=limit ? h:0;
    const unsigned side=HudFrame::pageSide;
    letterRows_=(w>=side && h>=side && nameRows_ && 2*h+extraRows_+side<=limit) ? side:0;
    map.Width=(w+3)/4;map.Height=(h+3)/4*(nameRows_?2u:1u);
    map.Format=DXGI_FORMAT_R32_UINT;map.MipLevels=map.ArraySize=map.SampleDesc.Count=1;
    map.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
    if(FAILED(d->CreateTexture2D(&map,nullptr,&grid_)) ||
       FAILED(d->CreateUnorderedAccessView(grid_.Get(),nullptr,&gridOut_)))return false;
    auto memory=map;
    // Sums, mean backdrop and mean result of every block, side by side.
    memory.Width*=3;memory.Height=(h+3)/4;memory.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    memory.BindFlags=D3D11_BIND_UNORDERED_ACCESS|D3D11_BIND_SHADER_RESOURCE;
    provenValid_=false;
    for(auto& m:proven_) {
        m={};
        if(FAILED(d->CreateTexture2D(&memory,nullptr,&m.texture)) ||
           FAILED(d->CreateShaderResourceView(m.texture.Get(),nullptr,&m.view)) ||
           FAILED(d->CreateUnorderedAccessView(m.texture.Get(),nullptr,&m.out)))return false;
    }
    auto ink=map;
    ink.Width=w;ink.Height=h+extraRows_+nameRows_+letterRows_;ink.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
#ifdef GW2VR_TEST_PANEL_MAPS
    ink.BindFlags|=D3D11_BIND_SHADER_RESOURCE;
#endif
    map.BindFlags=0;map.Usage=D3D11_USAGE_STAGING;map.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    for(auto& s:slots_)
        if(FAILED(d->CreateTexture2D(&ink,nullptr,&s.color)) ||
           FAILED(d->CreateUnorderedAccessView(s.color.Get(),nullptr,&s.output)) ||
           FAILED(d->CreateTexture2D(&map,nullptr,&s.read)))return false;
    width_=w;height_=h;return true;
}

#ifdef GW2VR_TEST_HUD_SCAN
// Speculate only on the newest pending frame. The regular collection
// still maps both staging objects, picks the actual winner and accounts
// for all its quads. Starting early must never consume a pending frame.
void HudExtract::prepareLayout(uint64_t now,uint64_t generation) noexcept try {
    auto& t=hud::aheadTrial;
    const auto mode=t.mode.load();
    if(!(mode&3) || !generation || generation_!=generation || !width_ || !height_)return;
    Slot* pick=nullptr;
    for(auto& s:slots_)if(s.pending && s.layout && s.layout->current(now,generation) &&
        (!latest_.layout || s.layout->sequence>latest_.layout->sequence) &&
        (!pick || s.layout->sequence>pick->layout->sequence))pick=&s;
    if(!pick)return;
    auto& s=*pick;
    if(!ahead_)ahead_=std::make_unique<hud::Ahead>();
    if(!ahead_->available(s.layout.get(),mode))return;
    ++t.tried;
    auto camera=s.layout->camera;
    const bool known=s.view && s.view->apply(camera)!=DrawCamera::Result::Unavailable;
    if(s.view && !known){++t.noView;return;}
    const auto start=hud::AheadTrial::Clock::now();
    struct Charge {
        hud::AheadTrial::Clock::time_point start;
        ~Charge(){hud::aheadTrial.submitNs+=hud::AheadTrial::since(start);}
    } timer{start};
    D3D11_MAPPED_SUBRESOURCE result{};
    if(FAILED(ctx_->Map(s.read.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&result))) {
        ++t.busy;return;
    }
    struct Unmap {
        ID3D11DeviceContext* c;ID3D11Texture2D* tex;
        ~Unmap(){c->Unmap(tex,0);}
    } cleanup{ctx_.Get(),s.read.Get()};
    if(result.RowPitch%4 || result.RowPitch<(width_+3)/4*4)return;
    std::vector<WorldCaption> quads;
    if(!s.quads.decode(ctx_.Get(),width_,height_,quads)){++t.busy;return;}
    const auto previous=latest_.layout && latest_.layout->current(now,generation)?latest_.layout:nullptr;
    ahead_->offer(s.layout,previous,camera,known,static_cast<const uint32_t*>(result.pData),result.RowPitch/4,quads,mode);
} catch(...) {
    // Allocation or worker launch failed. Fall back to regular extraction.
    hud::aheadTrial.arm();
}
#endif

void HudExtract::collect(uint64_t now) {
#ifdef GW2VR_TEST_POST_COST
    PostCost::Scope collectCost(PostCost::HudCollect);
#endif
    if(latest_.layout && !latest_.layout->current(now,generation_))latest_={};
    Slot* order[]{&slots_[0],&slots_[1],&slots_[2]};
    std::sort(std::begin(order),std::end(order),[](const Slot* a,const Slot* b){
        auto id=[](const Slot* s){return s->pending ? s->layout->sequence:0;};
        return id(a)>id(b);
    });
    for(Slot* slot:order) {
        auto& s=*slot;
        if(!s.pending) continue;
        const bool old=latest_.layout && s.layout->sequence<=latest_.layout->sequence;
        if(old || !s.layout->current(now,generation_)){
            ++(old?counts_.replaced:counts_.expired);
            s.pending=false;continue;
        }
        D3D11_MAPPED_SUBRESOURCE result{};
#ifdef GW2VR_TEST_POST_COST
        PostCost::Scope readCost(PostCost::HudRead);
#endif
        const HRESULT hr=ctx_->Map(s.read.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&result);
#ifdef GW2VR_TEST_POST_COST
        readCost.finish();
#endif
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING) continue;
        s.pending=false;
        if(FAILED(hr))continue;
        struct Unmap {
            ID3D11DeviceContext* c;ID3D11Texture2D* tex;
            ~Unmap(){c->Unmap(tex,0);}
        } cleanup{ctx_.Get(),s.read.Get()};
        if(result.RowPitch%4 || result.RowPitch<(width_+3)/4*4)continue;
        std::vector<WorldCaption> labels;
        // One generation owns these tiles, name quads and window draws.
        // Try each buffer once before changing counts, labels or layout.
        // A newer ready slot can supersede this one on the next collect.
        if(!s.quads.windows.prepare(ctx_.Get())){
            ++counts_.windowBusy;
            s.pending=true;
            continue;
        }
        HudQuadBatch::Rejects rejects{};
#ifdef GW2VR_TEST_POST_COST
        PostCost::Scope quadCost(PostCost::HudQuads);
#endif
        HudGlobe health;
        if(!s.quads.decode(ctx_.Get(),width_,height_,labels,&rejects,&health)){
            s.pending=true;
            continue;
        }
#ifdef GW2VR_TEST_POST_COST
        quadCost.finish();
#endif
        for(size_t i=0;i<rejects.size();++i)counts_.rejects[i]+=rejects[i];
        counts_.overLimit+=s.quads.over;counts_.lateNames+=s.quads.late;
        for(const auto& q:labels){
            if(q.kind==WorldCaption::Kind::Digit)++counts_.digits;
            else if(q.kind!=WorldCaption::Kind::Accent)++counts_.quads;
        }
        const auto* cells=static_cast<const uint32_t*>(result.pData);
        const unsigned pitch=result.RowPitch/4;
        const auto* names=(s.layout->namePass || s.layout->tileStats)?
            cells+size_t(pitch)*((height_+3)/4):nullptr;
        // Resolve before computing a single world contact. No published
        // layout is ever revised as another worker finishes a later frame.
        const auto view=s.view ? s.view->apply(s.layout->camera):DrawCamera::Result::Unavailable;
        s.layout->viewKnown=view!=DrawCamera::Result::Unavailable;
#ifdef GW2VR_TEST_POST_COST
        PostCost::Scope labelCost(PostCost::HudLabels);
#endif
#ifdef GW2VR_TEST_HUD_SCAN
        bool accepted=false;
        const auto mode=hud::aheadTrial.mode.load();
        if(!(mode&3) || !ahead_ || !ahead_->take(s.layout,latest_.layout,mode,accepted,cells,pitch,labels,names))
            accepted=hudScan.separate(*s.layout,cells,pitch,latest_.layout.get(),labels,names);
        if(accepted) {
#else
        if(HudLabels::separate(*s.layout,cells,pitch,latest_.layout.get(),labels,names)) {
#endif
#ifdef GW2VR_TEST_POST_COST
            labelCost.finish();
#endif
            s.layout->detail.clear();
            health.apply(*s.layout);
            DecisionShape shape{};
            const auto outcome=s.quads.windows.resolve(*s.layout,cells,pitch,s.layout->tileStats?names:nullptr,&shape);
            if(const auto usable=counts_.dialogs.record(*s.layout,outcome,shape)){
                ++(s.layout->modal?counts_.raisedDialogs:counts_.raisedMenus);
                counts_.maxStack=std::max(counts_.maxStack,usable);
            }
            auto& frame=*s.layout;
            const auto map=mapBounds(frame,cells,pitch);
            const auto paper=frame.windowArea();
            const bool overlap=frame.lowerWindow && map.l<map.r && map.t<map.b &&
                map.l<paper.r && map.r>paper.l && map.t<paper.b && map.b>paper.t;
            frame.compass=overlap?map:HudFrame::Area{};
            // A window may touch only a corner of the compass. Keep
            // visible markers on the other side at their original relief.
            compass_.apply(frame,map,cells,pitch,names);
            if(frame.detail.active() && frame.lowerWindow){
                // Do not let a window or a transparent tooltip inherit the
                // globe's contact depth. Limit the guard to its footprint.
                frame.detail.flatten(float(paper.l)/width_,float(paper.t)/height_,
                                     float(paper.r)/width_,float(paper.b)/height_,false);
                for(unsigned k=0;k<frame.relief.count;++k){
                    const auto& a=frame.relief.regions[k];
                    if(a.rise>0)frame.detail.flatten(float(a.l)/width_,float(a.t)/height_,
                                                   float(a.r)/width_,float(a.b)/height_,true);
                }
            }
            for(unsigned i=0;i<HudDetail::Kinds;++i)counts_.accent[i]+=frame.detail.count[i];
#if defined(GW2VR_TEST_COPY_TIME) && defined(GW2VR_TEST_HUD_BLANK)
            // This layout belongs to a previous dispatch, never to whatever
            // game picture happens to be open while we decode it.
            audit::copyTimeline.layout(s.jobRun,s.jobId,(s.layout->modal?2u:1u)|
                (s.layout->lowerWindow?4u:0u)|(s.layout->compassTiles?8u:0u)|
                (!s.layout->labels.empty()?16u:0u));
#endif
            counts_.matchedViews+=view!=DrawCamera::Result::Unavailable;
            s.unconfirmed=!s.layout->viewKnown && counts_.camera.missed(s.view);
            counts_.correctedViews+=view==DrawCamera::Result::Corrected;
            counts_.registeredViews+=s.layout->registered;
            counts_.textLagPercent=unsigned(100*s.layout->textLag+.5f);
            for(const auto& a:s.layout->labels){
                if(a.kind==WorldCaption::Kind::Number){
                    ++counts_.numbers;
                    counts_.placedDigits+=a.glyphs;
                } else if(a.kind==WorldCaption::Kind::Fill){
                    ++counts_.bars;
                    for(unsigned j=0;j<s.layout->nativeLabels;++j){
                        const auto& b=s.layout->labels[j];
                        if(!b.unseen && b.kind==WorldCaption::Kind::Text && a.metres==b.metres &&
                           a.contact.x==b.contact.x && a.contact.y==b.contact.y){
                            ++counts_.attached;
                            break;
                        }
                    }
                }
            }
            if(s.layout->compassTiles){
                ++counts_.compasses;
                counts_.darkCompasses+=s.layout->darkTiles*100u>=s.layout->compassTiles*95u;
            }
            const auto& tally=s.layout->tally;
            counts_.hiddenText+=tally.hidden;counts_.coveredText+=tally.covered;
            counts_.duplicates+=tally.duplicates;counts_.looseInk+=tally.loose;
            counts_.namePasses+=s.layout->namePass;
            for(unsigned i=0;i<s.layout->nativeLabels;++i){
                const auto& a=s.layout->labels[i];
                if(a.unseen)continue;
                ++counts_.nativeLabels;
                counts_.isolated+=a.isolated;
                counts_.textRuns+=a.kind==WorldCaption::Kind::Text;
                counts_.lettering+=s.layout->individual(a);
                if(a.kind==WorldCaption::Kind::Text) {
                    counts_.unpaged+=a.isolated && !s.layout->individual(a);
                    for(int side=0;side<4;++side)counts_.border[side]+=(a.edges>>side)&1;
                }
                counts_.tracked+=a.contact.dx!=0 || a.contact.dy!=0;
                const unsigned h=a.bottom-a.top,w=a.right-a.left;
                counts_.maxHeight=std::max(counts_.maxHeight,h);
                counts_.maxWidth=std::max(counts_.maxWidth,w);
                counts_.strips+=w>=4*h && h<13;
                counts_.tall+=h>23;
                for(unsigned j=0;j<i;++j){
                    const auto& b=s.layout->labels[j];
                    if(b.contact.x==a.contact.x && b.contact.y==a.contact.y){
                        ++counts_.groups;
                        break;
                    }
                }
                if(a.isolated){
                    unsigned across=0,below=0;
                    const unsigned l=a.left/4,r=(a.right+3)/4;
                    for(unsigned y=a.top/4;y<std::min((height_+3)/4,(a.bottom+31)/4);++y){
                        unsigned n=0;
                        for(unsigned x=l;x<r;++x)n+=((cells[size_t(y)*pitch+x]>>16)&31)>=6;
                        if(4*y<a.bottom)across=std::max(across,n);
                        else below=std::max(below,n);
                    }
                    counts_.underlays+=across*2>=r-l;
                    counts_.neighbours+=below*2>=r-l;
                }
            }
            s.layout->decodedMs=now;
            counts_.modals+=s.layout->modal;
            counts_.maxDecode=std::max(counts_.maxDecode,unsigned(now-s.layout->time));
            latest_={s.color.Get(),s.layout};
            ++counts_.ready;
            const auto n=unsigned(s.layout->labels.size());
            counts_.withLabels+=n>0;
            counts_.mostLabels=std::max(n,counts_.mostLabels);
        } else {
#ifdef GW2VR_TEST_POST_COST
            labelCost.finish();
#endif
#if defined(GW2VR_TEST_COPY_TIME) && defined(GW2VR_TEST_HUD_BLANK)
            audit::copyTimeline.layout(s.jobRun,s.jobId,3);
#endif
            ++counts_.rejected;
            // A full-frame difference can be a map, a fade, or a change
            // of scene colour space. Never place it on the desk.
            latest_={};
            for(auto& held:slots_)if(held.layout && held.layout->sequence<s.layout->sequence){
                counts_.replaced+=held.pending;
                held.pending=false;
            }
            return;
        }
    }
}

void HudExtract::observe(const good_render::Moment& m,const Bridge& bridge,uint64_t now,
                         const DrawCamera::Ticket& view,bool beforeHost,bool flatText) noexcept {
#ifdef GW2VR_TEST_HUD_SCAN
    // The pending read belongs to the preceding post. The world finish
    // notification alone can be less than a millisecond before collection.
    // Try while GW2 still has the translucent scene and post effects to draw.
    if(!m.map && m.context && ctx_.Get()==m.context &&
       (m.moment==good_render::MOMENT_AFTER_OPAQUE || m.moment==good_render::MOMENT_AFTER_DECALS ||
        m.moment==good_render::MOMENT_SURFACE_END))
        prepareLayout(now,bridge.generation());
#endif
    if(m.moment==good_render::MOMENT_WORLD_FINISHED){
        finish();
        if(!m.map && m.context && bridge.pendingWorld() && initialize(m.context)){
#ifdef GW2VR_TEST_HUD_SCAN
            prepareLayout(now,bridge.generation());
#endif
#ifdef GW2VR_TEST_PANEL_MAPS
            paneltest::begin(m.context,bridge.generation());
#endif
            worldView_=view;
            flatText_=flatText;
            native_.begin(m.context,this,flatText?nullptr:nameEdge,flatText);
        }
        return;
    }
    if(m.moment!=good_render::MOMENT_BEFORE_WINDOWS && m.moment!=good_render::MOMENT_UI_FINISHED)return;
    if(!m.map)HudQuads::boundary(m.context);
    // UI_FINISHED can fire while a window with an embedded model is
    // still painting its controls. Leave only its own sprite collector
    // open. A plain HUD takes exactly the original path.
    const bool wait=beforeHost && !m.map && m.moment==good_render::MOMENT_UI_FINISHED &&
                    beforeWindows_ && m.context==ctx_.Get() && bridge.pendingWorld() && bridge.generation();
    if(!wait)native_.stop();
    tail_={};
    if(m.moment==good_render::MOMENT_BEFORE_WINDOWS)++counts_.hud;
    else ++counts_.ui;
    if(m.map || !m.context || !bridge.pendingWorld() || !initialize(m.context)){finish();return;}
    ComPtr<ID3D11RenderTargetView> target;
    m.context->OMGetRenderTargets(1,&target,nullptr);
    if(!target){finish();return;}
    ComPtr<ID3D11Resource> image;target->GetResource(&image);
    Texture color;
    if(!image || FAILED(image.As(&color))){finish();return;}
    if(m.moment==good_render::MOMENT_BEFORE_WINDOWS){
#ifdef GW2VR_TEST_HUD_SCAN
        prepareLayout(now,bridge.generation());
#endif
#ifdef GW2VR_TEST_PANEL_MAPS
        paneltest::windows();
#endif
        beforeWindows_=panels_.copy(device_.Get(),m.context,color.Get());
        firstWindowTarget_=beforeWindows_?reinterpret_cast<uintptr_t>(image.Get()):0;
        if(beforeWindows_){
            D3D11_TEXTURE2D_DESC d{};color->GetDesc(&d);
            native_.beforeWindows(m.context,d.Width,d.Height);
        }
    } else {
        if(firstWindowTarget_ && firstWindowTarget_!=reinterpret_cast<uintptr_t>(image.Get()))
            ++counts_.noOwner;
        // Reserve a real slot and copy the original, working game HUD
        // now. Completing a window must never be the price of admission.
        const auto owner=reinterpret_cast<uintptr_t>(image.Get());
        const bool extend=wait && panelExtract_ && native_.pinControls(owner);
        if(!extend){
            if(wait)native_.stop();
            native_.endWindows(color.Get());
        }
        submit(m.context,color.Get(),m.mask,bridge,now,extend?owner:0);
        if(!awaitingGame())finish();
    }
}

bool HudExtract::endGame(ID3D11Texture2D* output,const Bridge& bridge,uint64_t now) noexcept {
    if(!awaitingGame())return false;
    native_.stop();
    auto& work=tail_.work;
    const auto& frame=*work.slot->layout;
    // Never revive a stopped view, changed device or prior world. This
    // also protects the fallback when the callback is absent or late.
    if(!ctx_ || !frame.current(now,bridge.generation()) || !bridge.pendingWorld() ||
       world_.texture.Get()!=bridge.pendingWorld() || depth_.texture.Get()!=bridge.pickSource().depth){
        ++counts_.tailExpired;
        ++counts_.lostWindows;
        finish();
        return false;
    }
    // Draw transforms belong to the native UI target. The presentation
    // surface can be an entirely different allocation or channel order.
    // Copy into a view of that surface's OWN type. Both SRVs sample RGBA.
    native_.endWindowOwner(tail_.owner);
    bool newer=false;
    D3D11_TEXTURE2D_DESC d{};
    if(output)output->GetDesc(&d);
    counts_.displayFormat=unsigned(d.Format);
    if(!output)++counts_.tailAbsent;
    else if(!owned(output,device_.Get()))++counts_.tailDevice;
    else if(!plain(d) || d.Width!=frame.width || d.Height!=frame.height)++counts_.tailShape;
    else if(input(d.Format)==DXGI_FORMAT_UNKNOWN)++counts_.tailFormat;
    else if(!completed_.copy(device_.Get(),ctx_.Get(),output))++counts_.tailCopy;
    else {
        newer=true;
        counts_.tailSeparate+=tail_.owner!=reinterpret_cast<uintptr_t>(static_cast<ID3D11Resource*>(output));
        counts_.tailReordered+=input(d.Format)!=input(DXGI_FORMAT(counts_.gameFormat));
    }
    // Exactly one decode, one atlas dispatch and one readback. A failed
    // optional copy cannot damage the original image or its bindings.
    const bool sent=dispatch(work,newer?completed_.view.Get():final_.view.Get(),tail_.mask.Get());
    if(sent && newer)++counts_.lateWindows;
    else if(sent)++counts_.savedHud;
    else ++counts_.lostWindows;
    finish();
    return sent;
}

bool HudExtract::submit(ID3D11DeviceContext* c,ID3D11Texture2D* output,ID3D11ShaderResourceView* mask,
                        const Bridge& bridge,uint64_t now,uintptr_t windowOwner) noexcept try {
#ifdef GW2VR_TEST_POST_COST
    PostCost::Scope submitCost(PostCost::HudSubmit);
#endif
    auto* bg=bridge.pendingWorld();
    const auto view=bridge.pickSource();
    if(!bg || !output || !view.depth || !view.lens.valid() || !initialize(c))return false;
    const auto world=bridge.generation();
    if(generation_!=world){
        latest_={};generation_=world;provenValid_=false;
        for(auto& slot:slots_)slot.pending=false;
    }
    D3D11_TEXTURE2D_DESC ui{},scene{},z{};
    bg->GetDesc(&scene);output->GetDesc(&ui);view.depth->GetDesc(&z);
    if(!plain(scene) || !plain(ui) || !plain(z) || input(scene.Format)==DXGI_FORMAT_UNKNOWN ||
       input(ui.Format)==DXGI_FORMAT_UNKNOWN || !resize(ui.Width,ui.Height))return false;
    collect(now);
    Slot* slot=nullptr;
    for(auto& s:slots_) if(!s.pending && s.color.Get()!=latest_.color){slot=&s;break;}
    if(!slot || !world_.bind(device_.Get(),bg) || !depth_.bind(device_.Get(),view.depth) ||
       !final_.copy(device_.Get(),c,output))return false;
    if(mask){
        D3D11_SHADER_RESOURCE_VIEW_DESC desc{};mask->GetDesc(&desc);
        ComPtr<ID3D11Resource> image;mask->GetResource(&image);
        ComPtr<ID3D11Texture2D> tex;
        D3D11_TEXTURE2D_DESC m{};
        if(SUCCEEDED(image.As(&tex)))tex->GetDesc(&m);
        if(!owned(mask,device_.Get()) || desc.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D ||
           desc.Texture2D.MostDetailedMip!=0 || z.Width!=m.Width || z.Height!=m.Height ||
           input(desc.Format)==DXGI_FORMAT_UNKNOWN)mask=nullptr;
    }
    slot->layout=std::make_shared<HudFrame>();
    counts_.camera.recycle(slot->view,slot->unconfirmed);
    slot->view=worldView_;
    auto& f=*slot->layout;
    f.width=width_;f.height=height_;f.time=now;f.sequence=++sequence_;
    f.capturedSeconds=std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    f.generation=generation_;f.camera=bridge.liveCamera();f.lens=bridge.liveLens();f.extraRows=extraRows_;
    D3D11_TEXTURE2D_DESC panel{};
    if(beforeWindows_ && panels_.texture)panels_.texture->GetDesc(&panel);
    const bool windows=panel.Width==ui.Width && panel.Height==ui.Height;
    D3D11_TEXTURE2D_DESC pass{};
    if(namePass_ && endInk_.texture)endInk_.texture->GetDesc(&pass);
    f.nameRows=nameRows_;
    f.flatText=flatText_;
    f.namePass=!flatText_ && nameRows_ && namePass_ && pass.Width==ui.Width && pass.Height==ui.Height &&
        input(pass.Format)==input(ui.Format);
    const bool resumed=f.namePass && resumed_;
    f.separateWindows=windows && f.extraRows==height_ && !resumed;
    f.tileStats=nameRows_!=0;
    f.letterRows=letterRows_;
    if(f.namePass && letterRows_)
        f.letterWidth=std::min(native_.pages(),width_/HudFrame::pageSide)*HudFrame::pageSide;
    Work work{slot,scene.Width,scene.Height,view.farMetres,
        UINT(scene.Width==width_ && scene.Height==height_)|(mask?2u:0u)|(windows?4u:0u)|
        (f.namePass?8u:0u)|(resumed?16u:0u)|(native_.compass()?32u:0u)|
        (f.extraRows==height_?64u:0u)|(f.tileStats?128u:0u)|(f.letterWidth<<8)};
    if(windowOwner && windows){
        counts_.gameFormat=unsigned(ui.Format);
        tail_={work,windowOwner,mask};
        return true;
    }
    if(windowOwner){native_.stop();native_.endWindowOwner(windowOwner);}
    const bool sent=dispatch(work,final_.view.Get(),mask);
    counts_.directHud+=sent;
    return sent;
} catch(...) {latest_={};return false;}

bool HudExtract::dispatch(const Work& work,ID3D11ShaderResourceView* after,
                          ID3D11ShaderResourceView* mask) noexcept try {
    auto* c=ctx_.Get();
    auto* slot=work.slot;
    const auto& f=*slot->layout;
    const auto now=f.time;
    const bool windows=(work.flags&4u)!=0,resumed=(work.flags&16u)!=0;
    struct Constants {UINT w,h;float farPlane;UINT flags;};
    Constants k{width_,height_,work.farPlane,work.flags};
    const bool guard=after!=final_.view.Get();
#ifdef GW2VR_TEST_HUD_BLANK
    auto& trial=audit::hudBlank;
    auto* twin=guard?nullptr:hudProof_.prepare(trial.current(),device_.Get(),c,generation_,width_,height_,
        slot->color.Get(),grid_.Get(),proven_[provenAt_^1].texture.Get(),witness_?blank_.Get():nullptr,
        hudProgram::csHudProof,sizeof(hudProgram::csHudProof));
    const bool firstTwin=twin && !twin->run->issued.load();
    if(firstTwin)provenValid_=false;
#endif
    ID3D11ShaderResourceView* sources[]{world_.view.Get(),after,depth_.view.Get(),mask,
        windows?panels_.view.Get():nullptr,f.namePass?startInk_.view.Get():nullptr,
        f.namePass?endInk_.view.Get():nullptr,resumed?resumedStart_.view.Get():nullptr,
        resumed?resumedEnd_.view.Get():nullptr,f.letterWidth?native_.sheet():nullptr,
        // After a pause the interface may be another one.
        provenValid_ && now-provenTime_<500?proven_[provenAt_].view.Get():nullptr,
        guard?final_.view.Get():nullptr};
    constexpr UINT inputCount=sizeof(sources)/sizeof(sources[0]);
    ID3D11UnorderedAccessView* destinations[]{slot->output.Get(),gridOut_.Get(),proven_[provenAt_^1].out.Get()};
    c->UpdateSubresource(constants_.Get(),0,nullptr,&k,0,0);
    // The pass writes only texels that carry something.
    const float nothing[4]{};
    c->ClearUnorderedAccessViewFloat(slot->output.Get(),nothing);
    {
        ComputeBindings saved(ctx_.Get());
        static_assert(inputCount==std::size(saved.inputs) && std::size(destinations)==std::size(saved.outputs));
        auto* program=guard?panelExtract_.Get():extract_.Get();
#ifdef GW2VR_TEST_HUD_BLANK
        if(firstTwin) {
            for(auto& m:proven_)c->ClearUnorderedAccessViewFloat(m.out.Get(),nothing);
            for(auto& m:twin->proof)c->ClearUnorderedAccessViewFloat(m.out.Get(),nothing);
        }
        if(!guard && !twin && trial.enabled.load(std::memory_order_relaxed)) {
            if(blank_) {program=blank_.Get();++trial.applied;}
            else ++trial.fallback;
        }
#endif
        c->CSSetShader(program,nullptr,0);
        c->CSSetUnorderedAccessViews(0,UINT(std::size(destinations)),destinations,nullptr);
        c->CSSetShaderResources(0,inputCount,sources);
        ID3D11Buffer* buffers[]{constants_.Get(),native_.compass()};
        c->CSSetConstantBuffers(0,2,buffers);
        c->CSSetSamplers(0,1,linear_.GetAddressOf());
        {
#ifdef GW2VR_TEST_POST_COST
            PostCost::Scope dispatchCost(PostCost::HudDispatch);
#endif
            c->Dispatch((width_+63)/64,(height_+63)/64,1); // 16 blocks of 4 pixels
        }
#ifdef GW2VR_TEST_HUD_BLANK
#ifdef GW2VR_TEST_COPY_TIME
        CardStamps::hudDispatch(c,twin?3u:(program==blank_.Get()?2u:1u),width_,height_,
                                work.sceneWidth,work.sceneHeight,k.flags,sources[10]!=nullptr,
                                slot->jobRun,slot->jobId);
#endif
        // Stock is always delivered. The shadow dispatch sees the same
        // t0..9, CBs and sampler before ComputeBindings restores GW2.
        if(twin) {
            const UINT write=twin->run->issued.load()&1u;
            const bool history=sources[10]!=nullptr;
            twin->trial(c,blank_.Get(),write,history,
                        twin->run->issued.load()%32==0?witness_.Get():nullptr);
            twin->issue(c,slot->color.Get(),grid_.Get(),proven_[provenAt_^1].texture.Get(),
                        write,k.flags,history);
        }
#endif
    }
#ifdef GW2VR_TEST_PANEL_MAPS
    paneltest::offer(slot->color.Get(),world_.view.Get(),after,
                     windows?panels_.view.Get():nullptr,width_,height_,k.flags);
#endif
    provenAt_^=1;provenValid_=true;provenTime_=now;
    c->CopyResource(slot->read.Get(),grid_.Get());
    native_.transfer(c,work.farPlane,slot->quads);
    if(!f.namePass)slot->quads.isolated=0;
    ++counts_.submitted;
    counts_.resumed+=resumed;
    counts_.masks+=mask!=nullptr;
    slot->pending=true;
    return true;
} catch(...) {latest_={};return false;}
} // namespace vr
