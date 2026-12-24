#pragma once
#include "PanePainter.h"
#include "Switcher.h"
#include "WindowCapture.h"

// Windows and panel as quads and labels. Package B.
namespace vr::pane {
namespace look {                                             // display colours, those of the menu
constexpr float night[]{.055f,.070f,.092f},tile[]{.105f,.128f,.160f},edge[]{.24f,.31f,.36f},
    mint[]{.40f,.88f,.78f},ink[]{.92f,.94f,.95f},soft[]{.62f,.67f,.72f},danger[]{.82f,.25f,.23f},black[]{0,0,0};
}
// Text sizes in du. A picture of one line is drawn `line` times as high.
struct Lettering{
    static constexpr float title=1.55f,caption=.95f,state=1.05f,hint=.95f,chip=1.05f,line=1.36f;
    // What PaneText should be asked for: half again as fine as the eye image.
    static float pixels(float size,float pixelsPerDegree) noexcept {return std::clamp(1.5f*size*pixelsPerDegree,16.f,96.f);}
};
// How far the controls of one window are lit, eased. One per open window,
// kept by the headset thread. tick() once per pair.
struct Glow{
    float awake{1},bar{},close{},corner{},press{},frame{};
    float idle{};                                            // seconds without the pointer
    void tick(Part hover,bool pressed,bool framed,float dt) noexcept {
        dt=dt>0?std::min(dt,.1f):0.f;
        const auto ease=[dt](float& v,bool on,float in,float out) {v=on?std::min(1.f,v+dt/in):std::max(0.f,v-dt/out);};
        idle=hover!=Part::None?0.f:std::min(idle+dt,60.f);
        ease(awake,idle<2.5f,.09f,.4f);
        ease(bar,hover==Part::Bar,.09f,.15f);
        ease(close,hover==Part::Close,.09f,.15f);
        ease(corner,hover==Part::Corner,.09f,.15f);
        ease(press,pressed,.05f,.12f);
        ease(frame,framed,.12f,.4f);
    }
};
struct Dressed{const Item* item{};Picture picture,popups[maxPopups],icon,title,note;
               Box covers[maxCovers]{};uint8_t coverCount{};
               Part hover{};float opacity{1};bool used{},dragging{},iconic{},pulse{};
               const Glow* glow{};};                         // none: hover and pulse count at once

namespace look {
// Draws in du on one pane, all sizes times `scale`.
struct Pen{
    PanePainter& painter;
    const Pane& pane;
    float scale{1},opacity{1},fade{};                        // fade: half width at which everything is gone
    Quad quad(float x,float y,float halfWidth,float halfHeight,float radius,const float* c,float alpha) const noexcept {
        Quad q{&pane,x*scale,y*scale,halfWidth*scale,halfHeight*scale,radius*scale,0,{c[0],c[1],c[2],alpha*opacity}};
        q.fadeLeft=q.fadeRight=fade*scale;
        return q;
    }
    void box(float x,float y,float halfWidth,float halfHeight,float radius,const float* c,float alpha) const noexcept {
        painter.draw(quad(x,y,halfWidth,halfHeight,radius,c,alpha));
    }
    void line(float x,float y,float halfWidth,float halfHeight,float radius,float width,const float* c,float alpha) const noexcept {
        auto q=quad(x,y,halfWidth,halfHeight,radius,c,alpha);
        q.line=width*scale;
        painter.draw(q);
    }
    void shadow(float x,float y,float halfWidth,float halfHeight,float radius,float reach,float alpha) const noexcept {
        auto q=quad(x,y,halfWidth,halfHeight,radius,black,alpha);
        q.soft=reach*scale;
        painter.draw(q);
    }
    void sign(Shape shape,float x,float y,float half,float width,const float* c,float alpha) const noexcept {
        auto q=quad(x,y,half,half,0,c,alpha);
        q.shape=shape;q.line=width*scale;
        painter.draw(q);
    }
    // An opaque picture. light: its brightness as displayed.
    void picture(const Picture& p,float x,float y,float halfWidth,float halfHeight,float radius,float light,float alpha) const noexcept {
        const float c[]{light,light,light};
        auto q=quad(x,y,halfWidth,halfHeight,radius,c,alpha);
        q.image=p.view;std::copy_n(p.uv,4,q.uv);
        if(p.view)painter.draw(q);
    }
    void icon(const Picture& p,float x,float y,float half,float light,float alpha) const noexcept {
        const float c[]{light,light,light};
        auto q=quad(x,y,half,half,0,c,alpha);
        q.image=p.view;q.mask=true;std::copy_n(p.uv,4,q.uv);
        if(p.view)painter.draw(q);
    }
    static float wide(const Picture& p,float size,float room) noexcept {
        return p.view && p.height?std::min(room,size*Lettering::line*p.width/p.height):0.f;
    }
    // One line of text from its left end. What does not fit is cut.
    void text(const Picture& p,float left,float y,float size,float room,const float* c,float alpha) const noexcept {
        const float width=wide(p,size,room);
        if(!(width>0))return;
        auto q=quad(left+.5f*width,y,.5f*width,.5f*size*Lettering::line,0,c,alpha);
        q.image=p.view;q.mask=true;std::copy_n(p.uv,4,q.uv);
        q.uv[2]=q.uv[0]+(q.uv[2]-q.uv[0])*width*p.height/(size*Lettering::line*p.width);
        painter.draw(q);
    }
    // Icon and text side by side, together in the middle of x.
    void label(const Picture& mark,const Picture& words,float x,float y,float size,float iconSize,float room,
               const float* c,float light,float alpha) const noexcept {
        const float lead=mark.view?iconSize+.45f*size:0.f,width=wide(words,size,room-lead);
        const float left=x-.5f*(lead+width);
        icon(mark,left+.5f*iconSize,y,.5f*iconSize,light,alpha);
        text(words,left+lead,y,size,room-lead,c,alpha);
    }
    // The same on a small dark plate.
    void chip(const Picture& mark,const Picture& words,float x,float y,float room,const float* c,float alpha) const noexcept {
        constexpr float size=Lettering::chip,iconSize=1.35f;
        if(!words.view || !(alpha>0))return;
        const float lead=mark.view?iconSize+.45f*size:0.f,half=.5f*(lead+wide(words,size,room-lead-2))+.95f;
        shadow(x,y,half,1.05f,1.05f,.8f,.35f*alpha);
        box(x,y,half,1.05f,1.05f,night,veil(.90f)*alpha);
        line(x,y,half,1.05f,1.05f,.08f,edge,.7f*alpha);
        label(mark,words,x,y,size,iconSize,room-2,c,1,alpha);
    }
};
inline void mixed(float (&out)[3],const float* a,const float* b,float part) noexcept {
    for(int i=0;i<3;++i)out[i]=a[i]+(b[i]-a[i])*part;
}
}

// controlsOnly: once more after the keyboard opening, so that they stay whole.
inline void drawPane(PanePainter& painter,const Dressed& d,bool controlsOnly=false) noexcept {
    using namespace look;
    if(!d.item || !d.item->place.valid() || !(d.opacity>0))return;
    const auto& pane=d.item->place;
    const Pen pen{painter,pane,1,std::min(d.opacity,1.f)};
    const float w=.5f*pane.width(),h=.5f*pane.height(),round=.5f;
    Glow glow;
    if(d.glow)glow=*d.glow;
    else {
        glow.awake=d.hover!=Part::None || d.dragging;
        glow.bar=d.hover==Part::Bar;glow.close=d.hover==Part::Close;glow.corner=d.hover==Part::Corner;
        glow.frame=d.pulse;
    }
    if(d.dragging)glow.bar=glow.awake=1;
    if(d.used)glow.frame=1;
    if(!controlsOnly) {
        pen.shadow(0,-.2f,w,h,round,1.5f,.55f);
        if(d.picture.view)pen.picture(d.picture,0,0,w,h,round,d.iconic?.45f:1.f,1);
        else {
            pen.box(0,0,w,h,round,night,veil(.96f));
            const float size=std::min(4.f,.4f*h);
            pen.icon(d.icon,0,.45f*size,.5f*size,1,1);
            const auto& words=d.note.view?d.note:d.title;
            pen.label({},words,0,-.75f*size,Lettering::chip,0,2*w-2,soft,1,1);
        }
        const auto part=[&](const Box& b,const auto& draw) {
            draw((b.u0+b.u1-1)*w,(1-b.v0-b.v1)*h,(b.u1-b.u0)*w,(b.v1-b.v0)*h);
        };
        for(unsigned i=0;i<d.coverCount && i<maxCovers;++i)
            part(d.covers[i],[&](float x,float y,float a,float b) {pen.box(x,y,a,b,0,tile,veil(.80f));});
        for(unsigned i=0;i<d.item->popupCount && i<maxPopups;++i)if(d.popups[i].view)
            part(d.item->popups[i],[&](float x,float y,float a,float b) {
                pen.shadow(x,y-.1f,a,b,.2f,.7f,.45f);
                pen.picture(d.popups[i],x,y,a,b,.2f,1,1);
            });
        // A dark window needs an edge against a dark world.
        pen.line(0,0,w,h,round,.09f,edge,.7f);
        if(glow.frame>0)pen.line(0,0,w+.22f,h+.22f,round+.22f,.22f,mint,glow.frame);
        pen.chip(d.icon,d.title,0,h+1.65f,2*w,ink,d.used?1.f:glow.awake);
        if(d.picture.view)pen.chip({},d.note,0,-h+2.f,2*w,ink,1);
    }
    // The controls. Places and sizes from Controls, as in hit().
    float colour[3];
    const auto size=[&](float hot) {return 1+.15f*hot-.21f*hot*glow.press;};
    const float y=-h-Controls::down;
    {
        const float s=size(glow.bar),a=.5f*Controls::barWidth(2*w),b=.5f*Controls::barHeight*s;
        const float seen=.60f+.35f*glow.awake;
        mixed(colour,ink,mint,glow.bar);
        pen.shadow(0,y,a,b,b,.7f,.45f*seen);
        pen.box(0,y,a+(s-1),b,b,colour,seen);
    }
    if(glow.awake>0) {
        const float x=Controls::closeAt(2*w),r=Controls::close*size(glow.close);
        mixed(colour,night,danger,glow.close);
        pen.shadow(x,y,r,r,r,.7f,.35f*glow.awake);
        pen.box(x,y,r,r,r,colour,veil(.90f)*glow.awake);
        pen.line(x,y,r,r,r,.10f,edge,.8f*glow.awake*(1-glow.close));
        pen.sign(Shape::Cross,x,y,.42f*r,.17f*r,ink,glow.awake);
        // An arc around the corner, a little outside the picture.
        const float in=.62f*Controls::corner,reach=Controls::corner*(1+.06f*glow.corner)+.17f,thick=.34f*size(glow.corner);
        mixed(colour,ink,mint,glow.corner);
        pen.sign(Shape::Corner,w-in,-h+in,reach+.12f,thick+.24f,black,.30f*glow.awake);
        pen.sign(Shape::Corner,w-in,-h+in,reach,thick,colour,.95f*glow.awake);
    }
}

// tiles: one for every item that Switcher::items() returned, in that order,
// so the panel comes last. The title of the panel is shown when it is empty.
// A picture may bring width and height before its view: then the card has
// the right shape at once and only the icon on it.
inline void drawSwitcher(PanePainter& painter,const Switcher& s,const Dressed* tiles,unsigned count,const Picture& hint) noexcept {
    using namespace look;
    if(!tiles || !count || !s.visible())return;
    const Dressed* back=nullptr;
    for(unsigned i=0;i<count;++i)if(tiles[i].item && tiles[i].item->whole==Part::Panel)back=&tiles[i];
    if(!back)return;
    const Pen pen{painter,back->item->place,s.scale(),s.opacity()};
    constexpr float w=.5f*Switcher::width,h=.5f*Switcher::height,round=1.7f;
    pen.shadow(0,-.3f,w,h,round,2.6f,.55f);
    pen.box(0,0,w,h,round,night,veil(.92f));
    pen.line(0,0,w,h,round,.10f,edge,.55f);
    auto row=pen;
    row.fade=w-.3f;
    // From the sides to the middle, so the chosen one lies on top.
    for(unsigned i=count;i--;) {
        const auto& d=tiles[i];
        Switcher::Card c;
        if(!d.item || d.item->whole!=Part::Tile || !d.item->id || !s.card(d.item->id-1,c))continue;
        const float light=.66f+.34f*c.chosen,corner=.45f;
        // The card takes the shape of the window inside its place in the row.
        const float shape=d.picture.width && d.picture.height?float(d.picture.width)/d.picture.height:c.halfWidth/c.halfHeight;
        const float pw=std::min(c.halfWidth,c.halfHeight*shape),ph=std::min(c.halfHeight,c.halfWidth/shape);
        const float a=std::max(pw,.45f*c.halfWidth),b=std::max(ph,.45f*c.halfHeight);
        if(c.chosen>0)row.shadow(c.x,c.y-.2f,a+.4f,b+.4f,corner,1.4f,.5f*c.chosen);
        row.box(c.x,c.y,a,b,corner,tile,1);
        if(d.picture.view)row.picture(d.picture,c.x,c.y,pw,ph,pw<a || ph<b?0.f:corner,light*(d.iconic?.6f:1.f),1);
        else row.icon(d.icon,c.x,c.y,.28f*c.halfHeight,light,.9f);
        row.line(c.x,c.y,a,b,corner,.09f,edge,.8f);          // a dark window on the dark panel
        if(d.hover==Part::Tile && c.chosen<1)row.line(c.x,c.y,a+.18f,b+.18f,corner+.18f,.18f,soft,1-c.chosen);
        // Half way between two there is no strong frame at all, so never two.
        if(const float strong=std::clamp((c.chosen-.35f)/.65f,0.f,1.f);strong>0)
            row.line(c.x,c.y,a+.55f,b+.55f,corner+.55f,.35f,mint,strong*strong*(3-2*strong));
        // Below the row for the neighbours, large in the middle for the chosen one.
        const float beside=std::clamp(1-2*c.chosen,0.f,1.f),middle=std::clamp(2*c.chosen-1,0.f,1.f);
        if(beside>0)row.label(d.icon,d.title,c.x,c.y-c.halfHeight-1.35f,Lettering::caption,1.25f,2*c.halfWidth,soft,.85f,beside);
        if(middle>0) {
            pen.label(d.icon,d.title,0,-4.7f,Lettering::title,2.1f,46,ink,1,middle);
            pen.label({},d.note,0,-7.3f,Lettering::state,0,46,d.iconic?soft:mint,1,middle);
        }
    }
    if(!s.count())pen.label({},back->title,0,0,Lettering::title,0,46,ink,1,1);
    else pen.label({},hint,0,-12.4f,Lettering::hint,0,56,soft,1,.9f);
}

// Looking away from the window that has the keyboard: one line low in the
// view, on the side where that window is.
inline void drawLine(PanePainter& painter,const View& view,const Picture& text,float toYaw,float opacity) noexcept {
    if(!view.valid() || !text.view || !(opacity>0))return;
    constexpr float rad=HudPlacement::rad;
    const float side=std::clamp(std::remainder(toYaw-view.yaw(),6.2831853f),-6*rad,6*rad);
    const Sight ahead{view.at,view.yaw()+side,std::clamp(view.pitch()-13*rad,-70*rad,70*rad)};
    const auto spot=along(ahead,1.45f);
    float yaw,pitch;
    direction(spot,yaw,pitch);
    const auto pane=Pane::window(yaw,pitch,std::hypot(spot.x,spot.y,spot.z),40,10,0);
    look::Pen{painter,pane,1.15f,std::min(opacity,1.f)}.chip({},text,0,0,44,look::ink,1);
}
} // namespace vr::pane
