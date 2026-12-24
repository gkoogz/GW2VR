#pragma once
#include "PanePainter.h"
#include "Switcher.h"
#include "WindowCapture.h"

// Windows and the row of cards as quads and labels. Package B.
namespace vr::pane {
namespace look {                                             // display colours, those of the menu
constexpr float night[]{.055f,.070f,.092f},tile[]{.105f,.128f,.160f},edge[]{.24f,.31f,.36f},
    mint[]{.40f,.88f,.78f},ink[]{.92f,.94f,.95f},soft[]{.62f,.67f,.72f},danger[]{.82f,.25f,.23f},black[]{0,0,0};
constexpr float dimmed=.60f;                                 // brightness of the cards that are not chosen
constexpr float shade=.58f;                                  // how dark the area behind the row looks
}
// Text sizes in du. A picture of one line is `line` times as high, as
// PaneText draws it, with a quarter of the size free all round.
struct Lettering{
    static constexpr float title=1.5f,state=1.1f,hint=1.f,chip=1.05f,line=2.f;
    static constexpr float room=32;                          // du for one line under a card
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
    float scale{1},opacity{1};
    Quad quad(float x,float y,float halfWidth,float halfHeight,float radius,const float* c,float alpha) const noexcept {
        return {&pane,x*scale,y*scale,halfWidth*scale,halfHeight*scale,radius*scale,0,{c[0],c[1],c[2],alpha*opacity}};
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
        const float lead=mark.view?iconSize+.2f*size:0.f,width=wide(words,size,room-lead);
        const float left=x-.5f*(lead+width);
        icon(mark,left+.5f*iconSize,y,.5f*iconSize,light,alpha);
        text(words,left+lead,y,size,room-lead,c,alpha);
    }
    // The same with a soft dark glow around the letters and no plate.
    void lettering(const Picture& mark,const Picture& words,float x,float y,float size,float iconSize,float room,
                   const float* c,float alpha) const noexcept {
        const float lead=mark.view?iconSize+.2f*size:0.f,width=wide(words,size,room-lead),left=x-.5f*(lead+width);
        if(!(width>0 && alpha>0))return;
        auto q=quad(left+lead+.5f*width,y-.05f*size,.5f*width,.5f*size*Lettering::line,0,black,.60f*alpha);
        q.image=words.view;q.mask=true;q.soft=.30f*size;std::copy_n(words.uv,4,q.uv);
        painter.draw(q);
        label(mark,words,x,y,size,iconSize,room,c,1,alpha);
    }
    // The same on a small dark plate.
    void chip(const Picture& mark,const Picture& words,float x,float y,float room,const float* c,float alpha) const noexcept {
        constexpr float size=Lettering::chip,iconSize=1.35f;
        if(!words.view || !(alpha>0))return;
        const float lead=mark.view?iconSize+.2f*size:0.f,half=.5f*(lead+wide(words,size,room-lead-2))+.7f;
        shadow(x,y,half,1.05f,1.05f,1.f,.20f*alpha);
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
        pen.shadow(0,-.2f,w,h,round,2.f,.34f);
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
                pen.shadow(x,y-.1f,a,b,.2f,.9f,.28f);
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
        pen.shadow(0,y,a,b,b,.9f,.28f*seen);
        pen.box(0,y,a+(s-1),b,b,colour,seen);
    }
    if(glow.awake>0) {
        const float x=Controls::closeAt(2*w),r=Controls::close*size(glow.close);
        mixed(colour,night,danger,glow.close);
        pen.shadow(x,y,r,r,r,.9f,.22f*glow.awake);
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
// so the unseen strip comes last. Its title is shown when there is no window.
// One soft dark area lies behind the whole row. A card is only the small
// picture. note: a state word below the title. hint: one line for the pinned
// row, by Alt there is none.
inline void drawSwitcher(PanePainter& painter,const Switcher& s,const Dressed* tiles,unsigned count,const Picture& hint) noexcept {
    using namespace look;
    if(!tiles || !count || !s.visible())return;
    const Dressed* back=nullptr;
    for(unsigned i=0;i<count;++i)if(tiles[i].item && tiles[i].item->whole==Part::Panel)back=&tiles[i];
    if(!back)return;
    const float distance=back->item->place.distance,k=s.scale();
    const auto dark=s.area(distance);
    Pen{painter,dark.pane,1,s.opacity()}.shadow(dark.x,dark.y,dark.halfWidth,dark.halfHeight,1,dark.soft,shade);
    // From the outside in, so the chosen one lies on top.
    for(unsigned i=count;i--;) {
        const auto& d=tiles[i];
        if(!d.item || d.item->whole!=Part::Tile || !d.item->id || !d.item->place.valid())continue;
        const auto& pane=d.item->place;
        const Pen pen{painter,pane,1,s.opacity()};
        const float chosen=s.chosen(d.item->id-1),w=.5f*pane.width(),h=.5f*pane.height(),round=.5f;
        const float light=std::max(dimmed+(1-dimmed)*chosen,d.hover==Part::Tile?.86f:0.f)*(d.iconic?.75f:1.f);
        if(d.picture.view && d.picture.width && d.picture.height) {
            // Shapes that are cut show their middle, tall ones their top.
            const float share=w*d.picture.height/(h*d.picture.width);
            auto p=d.picture;
            if(share<1) {
                const float cut=.5f*(1-share)*(p.uv[2]-p.uv[0]);
                p.uv[0]+=cut;p.uv[2]-=cut;
            } else p.uv[3]=p.uv[1]+(p.uv[3]-p.uv[1])/share;
            pen.picture(p,0,0,w,h,round,light,1);
        } else {
            float colour[3];
            mixed(colour,black,tile,light);
            pen.box(0,0,w,h,round,colour,1);
            pen.icon(d.icon,0,0,.3f*h,light,1);
        }
        if(const float words=std::clamp(2*chosen-1,0.f,1.f);words>0) {
            pen.lettering(d.icon,d.title,0,-h-Switcher::titleAt*k,Lettering::title*k,1.9f*k,Lettering::room,ink,words);
            pen.lettering({},d.note,0,-h-Switcher::noteAt*k,Lettering::state*k,0,Lettering::room,ink,.88f*words);
        }
    }
    const auto middle=s.middle(distance);
    const Pen pen{painter,middle,1,s.opacity()};
    if(!s.count())pen.lettering({},back->title,0,0,Lettering::title*k,0,Lettering::room,ink,1);
    else if(s.pinned())pen.lettering({},hint,0,-.5f*Switcher::height*(1+Switcher::grown)-Switcher::hintAt*k,
                                     Lettering::hint*k,0,2*Lettering::room,ink,.80f);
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
