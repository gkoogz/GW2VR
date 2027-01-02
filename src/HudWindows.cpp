#include "HudWindows.h"
#include "HudFrame.h"
#include "PanelLocator.h"
#include "PanelControls.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <wrl/client.h>

namespace vr {
using Microsoft::WRL::ComPtr;
namespace {
using panels::Box;
using panels::Draw;

// Over equal-colour scenery an opaque fill can change no pixels at all.
// Require independent evidence on every measured side, plus ink well
// inside the frame. This is a second proof of current paint, never a way
// of carrying a layout across renders. Perimeter tiles can straddle
// the edge. The inset excludes those and one further full tile.
bool paintedFrame(const uint32_t* stats,unsigned pitch,unsigned w,unsigned h) noexcept {
    if(w<8 || h<8)return false;
    const auto pixels=[](uint32_t word){
        const unsigned p=(word>>21)&31u;
        return p<=16?p:0u;
    };
    const auto side=[&](const uint32_t* row,unsigned stride,unsigned count){
        unsigned hits=0;
        // Ignore corners shared with the perpendicular sides. One
        // isolated changed pixel per tile cannot establish a stroke.
        for(unsigned i=1;i+1<count;++i)hits+=pixels(row[size_t(i)*stride])>=3;
        return hits*4>=3*(count-2);
    };
    if(!side(stats,1,w) || !side(stats+size_t(h-1)*pitch,1,w) ||
       !side(stats,pitch,h) || !side(stats+w-1,pitch,h))return false;
    // A short, left-aligned caption need not reach the opposite half
    // or cover a set fraction of a much wider menu. Require several
    // supported interior cells, on at least two rows and two columns.
    const auto need=std::clamp((w-4)*(h-4)/10,2u,8u);
    unsigned cells=0,rows=0,left=w,right=0;
    for(unsigned y=2;y+2<h;++y){
        const auto* row=stats+size_t(y)*pitch;
        const unsigned begin=cells;
        for(unsigned x=2;x+2<w;++x){
            if(pixels(row[x])<3)continue;
            ++cells;
            left=std::min(left,x);
            right=std::max(right,x);
        }
        rows+=cells!=begin;
        if(rows>=2 && left<right && cells>=need)return true;
    }
    return false;
}

// A border, one stray dot or a neighbouring row cannot vouch for a
// blank button. Require current evidence in two interior columns.
bool insideInk(const HudFrame::Front& front,const HudFrame::Area& a) noexcept {
    const unsigned left=(a.l+7)/4,right=a.r/4;
    unsigned first=right;
    for(unsigned y=(a.t+7)/4;y+1<a.b/4;++y)
        for(unsigned x=left;x+1<right;++x){
            if(!front.present(x*4,y*4))continue;
            if(first<right && x!=first)return true;
            first=x;
        }
    return false;
}

void supportActions(HudFrame& f,const Draw* draws,unsigned count,const panels::Body* bodies,
                    const unsigned* levels,unsigned n) {
    const auto late=f.windowArea();
    // A dark action against an equally dark window can have a
    // visible outline and text but no changed pixels at the tip.
    // A confirmed sibling cannot vouch for this row. Bound each
    // span to the same body, strip and source picture. The tile votes
    // establish late paint, while only the draw identifies the button.
    const Box port{0,0,float(f.width),float(f.height)};
    for(unsigned k=0;k<n;++k){
        const auto& body=bodies[k];
        if(!levels[k] || !body.context)continue;
        const float unit=.5f*draws[body.first].vs[0]*port.width();
        const auto stop=k+1<n?bodies[k+1].first:count;
        const auto begin=f.front.actions.size();
        float height=0;
        for(unsigned i=body.first+5;i<=body.last && i<stop;++i){
            Box row{};
            if(!panels::actionRow(draws[i],port,body.at,unit,i==body.first+5,row))continue;
            if(i==body.first+5)height=row.height();
            if(!(height>0) || panels::away(row.height(),height)>2*std::max(1.f,unit))continue;
            // Preserve the exposed end when another card covers just
            // one side. A split row needs direct evidence at the tip.
            for(unsigned j=k+1;j<n;++j){
                const auto& other=bodies[j].at;
                if(!levels[j] || !other.meets(row))continue;
                if(other.l<=row.l)row.l=other.r;
                else if(other.r>=row.r)row.r=other.l;
                else {row={};break;}
            }
            const float l=std::max({row.l,body.at.l,float(late.l)});
            const float t=std::max({row.t,body.at.t,float(late.t)});
            const float r=std::min({row.r,body.at.r,float(late.r)});
            const float b=std::min({row.b,body.at.b,float(late.b)});
            if(r-l<=8 || b-t<=8)continue;
            const HudFrame::Area a{unsigned(std::ceil(l-.01f)),unsigned(std::ceil(t-.01f)),
                                   unsigned(std::floor(r+.01f)),unsigned(std::floor(b+.01f))};
            if(!insideInk(f.front,a))continue;
            f.front.buttons.push_back(a); // exact exposure, before joining visual spans
            // The paper continues between equally wide actions. Merge
            // only neighbours in this list over a fractional row, never
            // a missing row, another list or a clipped column.
            if(f.front.actions.size()>begin){
                auto& prev=f.front.actions.back();
                if(a.l==prev.l && a.r==prev.r && a.t>=prev.b &&
                   a.t-prev.b<=std::min(16.f,std::ceil(.25f*height)+1)){
                    prev.b=a.b;
                    continue;
                }
            }
            f.front.actions.push_back(a);
        }
    }
}

// Only viewport-wide quads can start a new floating surface. Clipped
// content and text still establish painting order and ownership.
bool viewport(ID3D11DeviceContext* c,float w,float h,Box& box,Box& port,bool& full) noexcept {
    D3D11_VIEWPORT v{};
    UINT n=1;c->RSGetViewports(&n,&v);
    if(n!=1 || !(v.Width>0 && v.Height>0))return false;
    box=port={v.TopLeftX,v.TopLeftY,v.TopLeftX+v.Width,v.TopLeftY+v.Height};
    full=std::abs(box.l)<.5f && std::abs(box.t)<.5f &&
         std::abs(box.r-w)<.5f && std::abs(box.b-h)<.5f;
    ComPtr<ID3D11RasterizerState> state;c->RSGetState(&state);
    if(state){
        D3D11_RASTERIZER_DESC d{};state->GetDesc(&d);
        if(d.ScissorEnable){
            RECT r{};n=1;c->RSGetScissorRects(&n,&r);
            if(n!=1)return false;
            box.l=std::max(box.l,float(r.left));box.t=std::max(box.t,float(r.top));
            box.r=std::min(box.r,float(r.right));box.b=std::min(box.b,float(r.bottom));
        }
    }
    box.l=std::max(0.f,box.l);box.t=std::max(0.f,box.t);
    box.r=std::min(w,box.r);box.b=std::min(h,box.b);
    full=full && box.l<.5f && box.t<.5f && box.r>w-.5f && box.b>h-.5f;
    return !box.empty();
}

void dimensions(ID3D11DeviceContext* c,Draw& d) noexcept {
    ComPtr<ID3D11ShaderResourceView> view;c->PSGetShaderResources(0,1,&view);
    if(!view)return;
    ComPtr<ID3D11Resource> image;view->GetResource(&image);
    ComPtr<ID3D11Texture2D> ink;
    if(image && SUCCEEDED(image.As(&ink))){
        D3D11_TEXTURE2D_DESC b{};ink->GetDesc(&b);
        d.inkW=b.Width;d.inkH=b.Height;
    }
}
}

struct HudWindows::List {
    // Lazily allocated only while a window actually paints. No image
    // readbacks. Only a bounded set of full viewport sprite transforms.
    static constexpr unsigned limit=drawLimit,matrixLimit=panels::Controls::limit,step=512;
    panels::Controls controls;
    Box ports[matrixLimit]{};
    unsigned count{},matrices{};
    bool overflow{};
    uintptr_t owner{};
    Draw draws[limit]{};
    unsigned index[matrixLimit]{};
    ComPtr<ID3D11Buffer> read;

    void record(ID3D11DeviceContext* c,unsigned n,bool quad,const Box& box,const Box& port,bool full) noexcept {
        if(count==limit){overflow=true;return;}
        Draw& d=draws[count++];
        d={};d.clip=box;d.indices=n;
        if(!quad)return;
        ComPtr<ID3D11Buffer> vb;
        UINT offset{};c->IAGetVertexBuffers(0,1,&vb,&d.stride,&offset);
        if(!vb || (d.stride!=56 && d.stride!=80))return;
        dimensions(c,d);
        // Retain the original clip evidence for lists and menu bodies.
        // Inventory grids are usually scissored. A clipped square still
        // lands in the actual viewport, not the bounding scissor.
        if(!full && !(d.inkW==d.inkH && d.inkW>=64 && d.inkW<=256)){
            d.stride=d.inkW=d.inkH=0;
            return;
        }
        if(matrices==matrixLimit){overflow=true;return;}
        ComPtr<ID3D11Buffer> vs;c->VSGetConstantBuffers(0,1,&vs);
        D3D11_BUFFER_DESC b{};
        if(!vs)return;
        vs->GetDesc(&b);
        if(b.ByteWidth<sizeof(d.vs) || b.ByteWidth>step || !(b.BindFlags&D3D11_BIND_CONSTANT_BUFFER))return;
        if(!read){
            ComPtr<ID3D11Device> device;c->GetDevice(&device);
            D3D11_BUFFER_DESC dst{};dst.ByteWidth=matrixLimit*step;
            dst.Usage=D3D11_USAGE_STAGING;dst.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(!device || FAILED(device->CreateBuffer(&dst,nullptr,&read))){overflow=true;return;}
        }
        // A constant buffer requires a whole-resource copy. There is no
        // dependence on the address or the contents after this draw.
        c->CopySubresourceRegion(read.Get(),0,matrices*step,0,0,vs.Get(),0,nullptr);
        ports[matrices]=port;
        index[matrices++]=count-1;
    }
    HRESULT load(ID3D11DeviceContext* c) noexcept {
        if(!matrices)return S_OK;
        if(!c || !read)return E_POINTER;
        D3D11_MAPPED_SUBRESOURCE data{};
        const auto hr=c->Map(read.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&data);
        if(FAILED(hr))return hr;
        for(unsigned i=0;i<matrices;++i){
            auto& d=draws[index[i]];
            std::memcpy(d.vs,static_cast<const char*>(data.pData)+step*i,sizeof(d.vs));
            d.read=true;
            Box at{};
            if(panels::landing(d,ports[i],at))controls.record(at,d.clip,index[i],d.inkW,d.inkH);
        }
        c->Unmap(read.Get(),0);
        return S_OK;
    }
};

void HudWindows::clear() noexcept {
    width_=height_=0;pinned_=false;readback_={};
    if(list_){
        list_->count=list_->matrices=0;
        list_->controls.used=0;list_->controls.overflow=false;
        list_->owner=0;list_->overflow=false;
    }
}
void HudWindows::begin(unsigned w,unsigned h) noexcept {
    clear();
    if(w>=64 && w<=8192 && h>=64 && h<=8192){width_=w;height_=h;}
}
void HudWindows::draw(ID3D11DeviceContext* c,unsigned n,bool quad) noexcept {
    if(!c || !width_ || !n || (list_ && list_->overflow))return;
    ComPtr<ID3D11RenderTargetView> view;c->OMGetRenderTargets(1,&view,nullptr);
    if(!view)return;
    ComPtr<ID3D11Resource> image;view->GetResource(&image);
    if(!image)return;
    const auto token=reinterpret_cast<uintptr_t>(image.Get());
    if(!list_ || list_->owner!=token){
        // Once UI_FINISHED identifies the actual control surface, a
        // fullscreen resolve on a second target cannot supply (or erase)
        // sprite transforms on the first. Before that marker, an ambiguous
        // target sequence still invalidates the entire transform list.
        if(pinned_)return;
        ComPtr<ID3D11Texture2D> tex;
        if(FAILED(image.As(&tex)))return;
        D3D11_TEXTURE2D_DESC desc{};tex->GetDesc(&desc);
        if(desc.Width!=width_ || desc.Height!=height_)return;
        if(!list_){
            try{list_=std::make_shared<List>();}catch(...){clear();return;}
        }
        if(list_->owner){list_->overflow=true;return;}
        list_->owner=token;
    }
    Box box{},port{};bool full=false;
    if(viewport(c,float(width_),float(height_),box,port,full))
        list_->record(c,n,quad && n==6,box,port,full);
}
bool HudWindows::pinControls(uintptr_t owner) noexcept {
    pinned_=width_ && owner && list_ && list_->owner==owner && list_->matrices && !list_->overflow;
    return pinned_;
}
void HudWindows::stopOn(uintptr_t owner) noexcept {
    readback_.submit(width_ && list_ && owner && list_->count && !list_->overflow && list_->owner==owner);
    width_=height_=0;
}
void HudWindows::transfer(HudWindows& to) noexcept {
    to.clear();
    if(readback_.pending()){list_.swap(to.list_);to.readback_.submit(true);}
    clear();
}
bool HudWindows::prepare(ID3D11DeviceContext* c) noexcept {
    return readback_.prepare([&]() noexcept {return list_?list_->load(c):E_POINTER;});
}

bool panels::painted(const HudFrame& f,const uint32_t* votes,unsigned pitch,bool detailed,
                     unsigned l,unsigned t,unsigned r,unsigned b,bool measured) noexcept {
    if(!votes || f.width>8192 || f.height>8192 || pitch<(f.width+3)/4 ||
       l>=r || t>=b || r>f.width || b>f.height || f.extraRows>f.height ||
       t<f.height-f.extraRows)return false;
    // A distant inventory can make the late bounding box arbitrarily
    // wide. For the density check only count fully contained cells.
    const unsigned x0=(l+3)/4,x1=r/4,y0=(t+3)/4,y1=b/4;
    if(x1<x0+2 || y1<y0+2)return false;
    unsigned ink=0,quadrants=0;
    for(unsigned y=y0;y<y1;++y){
        const auto* row=votes+size_t(y)*pitch;
        for(unsigned x=x0;x<x1;++x){
            const unsigned pixels=detailed?((row[x]>>21)&31u):(f.windowVote(row[x],y,true)?1u:0u);
            if(!pixels || pixels>16)continue;
            ink+=pixels;
            quadrants|=1u<<((2*y>=y0+y1?2:0)+(2*x>=x0+x1?1:0));
        }
    }
    const unsigned area=(x1-x0)*(y1-y0);
    if(!detailed)return quadrants==15 && ink*2>=area;
    if(quadrants==15 && ink*5>=16*area)return true;
    // Only the dense rule demands four quadrants of wholly enclosed
    // cells. A subpixel border can fall entirely in straddling cells.
    // The independent four-side test below proves that coverage itself.
    return measured && !f.modal &&
        paintedFrame(votes+size_t(t/4)*pitch+l/4,pitch,(r+3)/4-l/4,(b+3)/4-t/4);
}

unsigned DialogEvidence::record(const HudFrame& f,WindowResult result,DecisionShape source) noexcept {
    unsigned usable=0;
    if(f.relief.count){
        const auto profile=f.profile();
        for(float strength:profile.rise)usable+=strength!=0;
        if(!usable)result=WindowResult::Bounds;
    }
    observe(f.generation,f.sequence,f.modal,f.windowModal,usable!=0,result,source);
    return usable;
}

// A shape proves what the control is. The current tile evidence can veto
// absent ink, but cannot by itself tell a tooltip from a small inventory.
WindowResult HudWindows::resolve(HudFrame& f,
                         const uint32_t* cells,unsigned pitch,const uint32_t* windowStats,
                         DecisionShape* evidence) noexcept {
    if(evidence)*evidence=DecisionShape::NoList;
    if(!readback_.consume() || !list_)return WindowResult::MissingList;
    const auto& run=*list_;
    // A decision needs at least a backing quad plus nine transformed
    // frame pieces. Do not rescan the list when the modal path needs
    // these same bounds. Never lift a modeless frame on this signal.
    Box decision{};
    const bool found=(f.modal || evidence) && run.matrices>=10 &&
        panels::decision(run.draws,run.count,{0,0,float(f.width),float(f.height)},decision);
    if(evidence)*evidence=found?DecisionShape::Matched:DecisionShape::Other;
    if((f.modal && (!f.windowModal || !windowStats || !f.separateWindows)) ||
       !f.lowerWindow || !f.extraRows || f.extraRows>f.height ||
       !cells || pitch<(f.width+3)/4)return WindowResult::WrongPage;
    run.controls.apply(f,windowStats?windowStats:cells,pitch,windowStats!=nullptr);
    panels::Body bodies[16]{};
    panels::Seen seen{};
    unsigned n=0;
    if(f.modal){
        // Tile contrast admits the veil and chooses its page. Only the
        // matching late frame can refine the bounds. No underlying tips.
        if(!found)return WindowResult::NoShape;
        bodies[0].at=decision;
        bodies[0].proof=panels::Proof::Edges;
        n=1;
    } else {
        n=panels::locate(run.draws,run.count,float(f.width),float(f.height),bodies,&seen);
        if(n==panels::refused)return WindowResult::NoShape;
    }
    const auto late=f.windowArea();
    const auto* votes=windowStats?windowStats:cells;

    // A complete tooltip with just one glyph run and no parent painted in
    // this interval can use the bounds of the late plane if the driver did
    // not supply a matrix. An overlapping window never takes this shortcut.
    if(!n && !run.matrices && seen.tips==1 && run.count==6 && run.draws[5].stride==32 &&
       late.r-late.l>=24 && late.b-late.t>=12 &&
       (late.r-late.l)*3<=f.width*2 && (late.b-late.t)*2<=f.height){
        auto& b=bodies[n++];
        b.at={float(late.l),float(late.t),float(late.r),float(late.b)};
        b.proof=panels::Proof::Clip;
    }

    HudRelief result{};
    auto miss=n?WindowResult::Bounds:WindowResult::NoShape;
    unsigned levels[16]{};
    for(unsigned k=0;k<n;++k){
        const auto& body=bodies[k];
        if(body.field || body.proof==panels::Proof::Frame)continue;
        // A clipped frame is admissible at the edge of the monitor. A
        // half-missing late strip is not. Never lift the bottom half alone.
        const auto a=body.at;
        if(a.empty() || a.r<=0 || a.b<=0 || a.l>=f.width || a.t>=f.height ||
           a.width()>f.width || a.height()>f.height ||
           a.t<float(f.height-f.extraRows)-panels::slack)continue;
        const unsigned l=unsigned(std::max(0.f,std::floor(a.l+.01f)));
        const unsigned t=std::max(f.height-f.extraRows,unsigned(std::max(0.f,std::floor(a.t+.01f))));
        const unsigned r=unsigned(std::min(float(f.width),std::ceil(a.r-.01f)));
        const unsigned b=unsigned(std::min(float(f.height),std::ceil(a.b-.01f)));
        if(r<=l+7 || b<=t+7 || l>=late.r || r<=late.l || t>=late.b || b<=late.t)continue;
        const bool measured=body.proof==panels::Proof::Edges || body.proof==panels::Proof::Both;
        if(!panels::painted(f,votes,pitch,windowStats!=nullptr,l,t,r,b,measured)){
            miss=WindowResult::NoInk;continue;
        }
        // A later parent occludes this control. The composited atlas has
        // no pixels for the hidden part. Do not bend the new parent.
        bool hidden=false;
        for(unsigned j=k+1;j<n;++j)
            hidden|=bodies[j].proof==panels::Proof::Frame && bodies[j].at.meets(a);
        if(hidden)continue;
        unsigned level=1;
        for(unsigned j=0;j<k;++j){
            const auto& prev=bodies[j].at;
            if(!levels[j] || !prev.meets(a))continue;
            // A second coat on the same frame is not a submenu.
            const bool same=a.inside(prev,1) && prev.inside(a,1);
            level=std::max(level,levels[j]+unsigned(!same));
        }
        levels[k]=level;
        const float rise=f.modal?HudRelief::dialogRise:
            std::min(HudRelief::dialogRise,HudRelief::menuRise+.01f*(level-1));
        if(!result.add(l,t,r,b,rise,true,body.context))return WindowResult::Bounds;
    }
    if(!result.count)return miss;
    // broadInterface owns the modal input and already consumes the
    // backdrop. No per-pixel front map of the full-screen dimmer is needed.
    if(f.modal){f.relief=result;return WindowResult::Placed;}
    HudFrame::Area bounds{f.width,f.height,0,0};
    for(unsigned i=0;i<result.count;++i){
        const auto& a=result.regions[i];
        bounds.l=std::min(bounds.l,a.l);bounds.t=std::min(bounds.t,a.t);
        bounds.r=std::max(bounds.r,a.r);bounds.b=std::max(bounds.b,a.b);
    }
    try{
        f.recordFront(bounds,votes,pitch,!windowStats);
        if(!f.front.bits.empty()){
            supportActions(f,run.draws,run.count,bodies,levels,n);
            f.relief=result;
            return WindowResult::Placed;
        }
    } catch(...) {f.front={};}
    return WindowResult::NoInk;
}
} // namespace vr
