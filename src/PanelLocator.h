#pragma once
// Finds the painted bodies of one frame's window phase. Pure arithmetic on
// recorded draws: no graphics calls, no memory between frames, no names.
// The caller passes only draws into the interface target, in paint order.
#include <cstdint>

namespace vr::panels {
struct Box {
    float l{},t{},r{},b{};
    constexpr float width() const noexcept {return r-l;}
    constexpr float height() const noexcept {return b-t;}
    constexpr bool empty() const noexcept {return !(l<r && t<b);}
    constexpr bool inside(const Box& o,float slack) const noexcept {
        return l>=o.l-slack && t>=o.t-slack && r<=o.r+slack && b<=o.b+slack;
    }
    constexpr bool meets(const Box& o) const noexcept {return l<o.r && o.l<r && t<o.b && o.t<b;}
};
struct Draw {
    unsigned stride{},indices{};
    Box clip{};               // viewport, cut by an enabled scissor, target pixels
    unsigned inkW{},inkH{};   // size of pixel texture 0
    bool read{};              // the constants below were read back
    float vs[24]{};           // first 96 bytes of the vertex constants
};
// What proves the body. Edges needs no viewport. Clip needs no constants,
// but only a list has it. A tooltip without constants cannot be placed.
enum class Proof : uint8_t {Frame,Edges,Clip,Both};
struct Body {
    Box at{};
    unsigned first{},last{};  // paint order, last is the end of its own run
    int parent=-1;            // the nearest earlier body that contains it
    bool field{};             // its parent goes on painting afterwards: a control, not a popup
    bool list{};              // painted last when open: an open list or a right-click menu
    bool context{};           // a right-click menu. Open only while field is false
    unsigned level{};         // 1 + highest level among earlier bodies it covers, 0 for a field
    Proof proof{};
};
inline constexpr unsigned refused=~0u;
inline constexpr float slack=4,thin=8,scrim=.85f;

constexpr float away(float a,float b) noexcept {return a<b?b-a:a-b;}
constexpr bool zero(float a) noexcept {return away(a,0)<.0001f;}

// Same equations as HudQuadData::decode for a unit quad. The constants are
// relative to the viewport, so its origin and size come first.
constexpr bool landing(const Draw& d,const Box& port,Box& out) noexcept {
    const auto* v=d.vs;
    if(!d.read)return false;
    for(int i=0;i<24;++i)if(!(v[i]>-100000 && v[i]<100000))return false;
    if(!(v[0]>0 && v[5]>0) || !zero(v[1]) || !zero(v[4]) ||
       !zero(v[12]) || !zero(v[13]) || !zero(v[15]-1))return false;
    // A border can use one horizontal stroke texture on all four sides.
    // Allow axis swaps and flips only. A sheared or tilted sprite is never
    // folded into its bounding box.
    const bool direct=zero(v[17]) && zero(v[20]) && !zero(v[16]) && !zero(v[21]);
    const bool swapped=zero(v[16]) && zero(v[21]) && !zero(v[17]) && !zero(v[20]);
    if(!direct && !swapped)return false;
    const float w=.5f*port.width(),h=.5f*port.height();
    if(v[0]*w<.25f || v[0]*w>8 || away(v[0]*w,v[5]*h)>.001f*v[0]*w)return false;
    const float l=port.l+w*(1+v[3]+v[0]*v[19]),b=port.t+h*(1-v[7]-v[5]*v[23]);
    const float r=l+w*v[0]*(direct?v[16]:v[17]),t=b-h*v[5]*(direct?v[21]:v[20]);
    out={l<r?l:r,t<b?t:b,l<r?r:l,t<b?b:t};
    return !out.empty();
}
// Four lines around a body. In the game each is a 512x16 picture of a soft
// line, about 16 interface units thick, with its MIDDLE on the visible edge,
// and the upright ones are turned. The visible body therefore follows from the
// lines. The fill does not show it: a tooltip's background is a larger picture
// that a mask cuts to size (measured 30, 23, 65 and 64 units too large).
constexpr bool border(const Draw* e,const Box& port,Box& body) noexcept {
    Box flat[2]{},upright[2]{};
    unsigned flats=0,uprights=0;
    float scale=1;
    for(unsigned i=0;i<4;++i) {
        Box at{};
        if(!landing(e[i],port,at))return false;
        // Every border recorded so far uses this picture. Four plain strips
        // around a slot, a selection or a bar are none of our business.
        if(e[i].inkW!=512 || e[i].inkH!=16)return false;
        const float unit=.5f*e[i].vs[0]*port.width();
        if(unit>scale)scale=unit;
        const bool turned=!zero(e[i].vs[17]);
        if((turned?at.width():at.height())>18*(unit>1?unit:1)+2)return false;
        if((turned?uprights:flats)==2)return false;
        if(turned)upright[uprights++]=at;else flat[flats++]=at;
    }
    const float y0=.5f*(flat[0].t+flat[0].b),y1=.5f*(flat[1].t+flat[1].b);
    const float x0=.5f*(upright[0].l+upright[0].r),x1=.5f*(upright[1].l+upright[1].r);
    body={x0<x1?x0:x1,y0<y1?y0:y1,x0<x1?x1:x0,y0<y1?y1:y0};
    if(body.width()<24 || body.height()<12)return false;
    // Every line has to reach from one corner to the next.
    const float room=2+2*scale+.001f; // subpixel rounding at the inclusive boundary
    for(unsigned i=0;i<2;++i)
        if(away(flat[i].l,body.l)>room || away(flat[i].r,body.r)>room ||
           away(upright[i].t,body.t)>room || away(upright[i].b,body.b)>room)return false;
    return true;
}

// GW2 puts the same four lines around tooltips, lists, buttons, bars and
// fields. The lines alone say nothing about the kind, so the fill decides.
// Sizes as recorded in 75 frames. An unknown fill is counted, never raised.
enum class Fill : uint8_t {Other,Panel,List,Menu,Button,Bar};
constexpr Fill fill(const Draw& d) noexcept {
    const auto is=[&](unsigned stride,unsigned w,unsigned h) {return d.stride==stride && d.inkW==w && d.inkH==h;};
    if(is(80,1024,1024))return Fill::Panel;    // window, or tooltip when the lines follow
    if(is(56,16,16))return Fill::List;         // open list, but closed fields too
    if(is(56,4,4))return Fill::Menu;           // right-click menu, if its first row follows
    if(is(80,512,256))return Fill::Button;
    if(is(56,16,32) || is(56,256,16))return Fill::Bar;
    return Fill::Other;
}
// An already admitted late dimmer can cover a dark, patterned confirmation.
// On those, colour cannot delimit the controls. The game frames the visible
// body with nine contiguous pieces in paint order. Derive it from their
// shared seams, never the masked paper, the text or the monitor centre.
constexpr bool decision(const Draw* d,unsigned n,const Box& port,Box& result) noexcept {
    if(!d || n<15 || port.empty())return false;
    const auto quad=[&](unsigned i,unsigned stride) {
        return i<n && d[i].stride==stride && d[i].indices==6 &&
               d[i].clip.inside(port,.5f) && port.inside(d[i].clip,.5f);
    };
    // A later top-level frame could otherwise borrow the first one's depth.
    unsigned i=n;
    while(i){
        --i;
        if(!quad(i,80) || fill(d[i])!=Fill::Panel)continue;
        // A framed tooltip above this prompt is harmless. Any later
        // unframed window still invalidates the earlier candidate.
        Box tip{};
        if(quad(i+1,56) && quad(i+2,56) && quad(i+3,56) && quad(i+4,56) &&
           border(d+i+1,port,tip))continue;
        break;
    }
    Box paper{};
    if(n-i<15 || !quad(i,80) || fill(d[i])!=Fill::Panel || !landing(d[i],port,paper))return false;
    const float unit=.5f*d[i].vs[0]*port.width(), room=unit>1?unit+1:2;
    Box q[9]{};
    for(unsigned j=0;j<9;++j){
        const unsigned k=i+1+j;
        if(!quad(k,56) || d[k].inkW!=512 || d[k].inkH!=512 ||
           !landing(d[k],port,q[j]) || !q[j].inside(port,.5f))return false;
        const auto& col=q[j%3];const auto& row=q[j-j%3];
        if(away(col.l,q[j].l)>.6f || away(col.r,q[j].r)>.6f ||
           away(row.t,q[j].t)>.6f || away(row.b,q[j].b)>.6f ||
           (j%3 && away(q[j-1].r,q[j].l)>.6f) ||
           (j>=3 && away(q[j-3].b,q[j].t)>.6f))return false;
    }
    const Box body{q[0].l,q[0].t,q[8].r,q[8].b};
    if(!body.inside(paper,room) || !paper.inside(body,100*unit+room) ||
       q[4].width()<60 || q[4].height()<28 ||
       q[0].width()>18*unit+room || q[0].height()>18*unit+room ||
       q[8].width()>18*unit+room || q[8].height()>18*unit+room ||
       !(body.width()>body.height() && body.width()<=.85f*port.width() &&
         body.height()<=.75f*port.height()))return false;
    // A button's fill may extend well past its own mask. Use all four
    // strokes. Allow any number of choices, hover coats and translated text.
    for(unsigned k=i+10;k+4<n;++k){
        Box button{};
        if(!quad(k,80) || fill(d[k])!=Fill::Button ||
           !quad(k+1,56) || !quad(k+2,56) || !quad(k+3,56) || !quad(k+4,56) ||
           !border(d+k+1,port,button))continue;
        if(button.inside(q[4],room) && button.t>=.5f*(body.t+body.b)-room){
            // The grid is the inner bevel. Carry the decorative rim on
            // the same plane with a margin derived from its own thickness.
            // Cap it at the backing paper and avoid the masked overhang.
            const float dx=3*(q[0].width()+q[8].width())*.5f;
            const float dy=3*(q[0].height()+q[8].height())*.5f;
            result={body.l-dx>paper.l?body.l-dx:paper.l,body.t-dy>paper.t?body.t-dy:paper.t,
                    body.r+dx<paper.r?body.r+dx:paper.r,body.b+dy<paper.b?body.b+dy:paper.b};
            return true;
        }
    }
    return false;
}

// GW2 draws the full-width action itself independently of its lettering.
// A matching first row proves the kind of list. It does not establish
// ownership of any other row.
constexpr bool actionRow(const Draw& d,const Box& screen,const Box& body,
                         float unit,bool first,Box& row) noexcept {
    if(d.stride!=80 || d.indices!=6 || d.inkW!=256 || d.inkH!=32 ||
       !screen.inside(d.clip,.5f) || !d.clip.inside(screen,.5f) ||
       !landing(d,screen,row))return false;
    const float room=2+2*(unit>1?unit:1);
    return away(row.l,body.l)<=room && away(row.r,body.r)<=room &&
           (first?away(row.t,body.t)<=room:row.t>=body.t-room) && row.b<=body.b+room;
}

// Bordered boxes by signature, whether or not they could be placed. Report
// it: tips without bodies means the constants did not arrive.
// Unproven above zero means they arrived and the geometry is a new one.
struct Seen {unsigned tips{},lists{},controls{},others{},frames{},unproven{};};

// Returns the number of bodies, or refused. A refusal means: leave every
// window on the sheet. It never returns a shortened list.
template<unsigned most>
constexpr unsigned locate(const Draw* draws,unsigned n,float w,float h,Body (&out)[most],Seen* seen=nullptr) noexcept {
    if((n && !draws) || !(w>=64 && w<=8192 && h>=64 && h<=8192))return refused;
    const Box full{0,0,w,h};
    Seen tally{};
    const auto root=[&](const Draw& d) {return d.clip.inside(full,.5f) && full.inside(d.clip,.5f);};
    const auto quad=[&](unsigned i,unsigned stride) {
        return i<n && draws[i].stride==stride && draws[i].indices==6 && root(draws[i]);
    };
    unsigned count=0;
    for(unsigned i=0;i<n;++i) {
        const auto& d=draws[i];
        if(d.clip.empty() || !d.clip.inside(full,.5f))return refused;
        if(!quad(i,80) && !quad(i,56))continue;
        Box at{};
        const bool placed=landing(d,full,at);
        if(placed && at.width()>=scrim*w && at.height()>=scrim*h)continue; // the dimmer behind a dialog
        unsigned lines=0;
        bool read=d.read,run=true;
        for(unsigned k=1;k<5;++k) {
            if(!quad(i+k,56)) {run=false;break;}
            read|=draws[i+k].read;
            lines+=draws[i+k].inkW==512 && draws[i+k].inkH==16;
        }
        const auto kind=fill(d);
        Box body{};
        bool edges=run && placed && border(draws+i+1,full,body);
        if(edges) {
            // A tooltip lies inside its background, a list fills it exactly.
            const float unit=.5f*d.vs[0]*w,room=2+2*(unit>1?unit:1);
            const bool exact=kind==Fill::List || kind==Fill::Menu;
            edges=body.inside(at,room) && at.inside(body,exact?room:100*(unit>1?unit:1));
        }
        // A right-click menu goes on with its first row, a 256x32 bar over the
        // full width from the top. A 4x4 picture alone could be any plain box.
        Box row{};
        const bool actionRows=kind==Fill::Menu && edges && i+5<n &&
            actionRow(draws[i+5],full,body,.5f*d.vs[0]*w,true,row);
        const bool bordered=edges || (run && !read && lines==4);
        Body found{};
        found.first=found.last=i;found.list=kind==Fill::List || actionRows;found.context=actionRows;
        if(!bordered) {
            // Four border pictures whose constants arrived and do not close.
            tally.unproven+=run && read && lines==4;
            if(kind!=Fill::Panel)continue;
            // A damaged tooltip of inventory size is still not an
            // inventory. It cannot occlude an earlier, proven control.
            if(lines>=3 && draws[i+1].inkW==512 && draws[i+1].inkH==16)continue;
            ++tally.frames;
            if(!placed || at.width()<160 || at.height()<120)continue;
            found.at=at;found.proof=Proof::Frame;
        } else {
            found.last=i+4;
            if(kind!=Fill::Panel && kind!=Fill::List && !actionRows) {
                ++(kind==Fill::Other || kind==Fill::Menu?tally.others:tally.controls);
                i=found.last;
                continue;
            }
            ++(kind==Fill::Panel?tally.tips:tally.lists);
            // The clip that follows is the interior, if it lies inside. One
            // that reaches beyond is the next widget and proves nothing.
            const bool inner=i+5<n && !root(draws[i+5]);
            const Box clip=inner?draws[i+5].clip:Box{};
            if(edges) {
                found.at=body;found.proof=inner && clip.inside(body,slack)?Proof::Both:Proof::Edges;
            } else if(kind==Fill::List && inner && clip.width()>=24 && clip.height()>=12) {
                found.at=clip;found.proof=Proof::Clip;
            } else {i=found.last;continue;}
        }
        if(count==most)return refused;
        out[count++]=found;
        i=found.last;
    }
    if(seen)*seen=tally;
    for(unsigned k=0;k<count;++k) {
        auto& body=out[k];
        const unsigned stop=[&] {
            for(unsigned j=k+1;j<count;++j)if(!out[j].at.inside(body.at,slack))return out[j].first;
            return n;
        }();
        for(unsigned j=k;j--;)if(!out[j].field && body.at.inside(out[j].at,slack)) {body.parent=int(j);break;}
        // The glow around an item's icon reaches 19 units past the tooltip.
        // It is centred inside the body and stays on the tooltip's own larger
        // background. A neighbour in the window is centred somewhere else.
        Box paper{};
        const bool tip=!body.list && body.proof!=Proof::Frame && landing(draws[body.first],full,paper);
        const auto glow=[&](const Box& a) {
            const float x=.5f*(a.l+a.r),y=.5f*(a.t+a.b);
            return tip && a.inside(paper,slack) && x>body.at.l && x<body.at.r && y>body.at.t && y<body.at.b;
        };
        // Text has no rectangle here. Its clip still tells that the parent
        // goes on. Unclipped text says nothing and leaves the body alone.
        for(unsigned i=body.last+1;i<stop;++i) {
            Box at{};
            const bool known=root(draws[i])?landing(draws[i],full,at):(at=draws[i].clip,true);
            // An open list is painted last. If something outside it follows,
            // it is a field, also when its window has a background that is
            // not recognised. A tooltip is only doubted inside a window.
            if(known && !at.inside(body.at,thin) && !(root(draws[i]) && glow(at))) {body.field=body.list || body.parent>=0;break;}
            if(known)body.last=i;
        }
        if(body.field)continue;
        body.level=1;
        for(unsigned j=0;j<k;++j)if(!out[j].field && out[j].at.meets(body.at) && out[j].level>=body.level)
            body.level=out[j].level+1;
    }
    return count;
}
} // namespace vr::panels
