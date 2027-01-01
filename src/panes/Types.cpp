#include "Types.h"

namespace vr::pane {
namespace {
Hit touched(const Item& item,const Sight& sight) noexcept {
    Hit h;
    float u,v,range;
    if(item.inert || !item.place.meets(sight,u,v,range))return h;
    const bool inside=Box{0,0,1,1}.holds(u,v);
    if(item.whole!=Part::Content)h.part=inside?item.whole:Part::None;
    else {
        const float width=item.place.width(),height=item.place.height();
        const float x=(u-.5f)*width,y=(v-1)*height; // du from the middle of the lower edge
        if(std::hypot(x-.5f*width,y)<=Controls::cornerReach)h.part=Part::Corner;
        else if(std::hypot(x-Controls::closeAt(width),y-Controls::down)<=Controls::closeReach)h.part=Part::Close;
        else if(std::abs(x)<=.5f*Controls::barWidth(width)+Controls::barMore &&
                std::abs(y-Controls::down)<=Controls::barReach)h.part=Part::Bar;
        else {
            for(unsigned i=0;i<item.popupCount && i<maxPopups;++i)
                if(item.popups[i].holds(u,v))h.part=Part::Popup;
            if(!h && inside)h.part=Part::Content;
        }
    }
    if(h) {h.id=item.id;h.u=u;h.v=v;h.range=range;}
    return h;
}
Sight towards(Point from,Point to) noexcept {
    Sight s{from};
    direction({to.x-from.x,to.y-from.y,to.z-from.z},s.yaw,s.pitch);
    return s;
}
}

bool onSheet(const Scene& scene,const Sight& sight,float& u,float& v) noexcept {
    float range;
    return scene.sheet.meets(sight,u,v,range) && Box{0,0,1,1}.holds(u,v);
}
Hit hit(const Scene& scene,const Sight& sight,bool freeRay) noexcept {
    const unsigned count=std::min<unsigned>(scene.count,maxItems);
    for(unsigned i=0;i<count;++i)if(scene.items[i].whole!=Part::Content)
        if(const auto h=touched(scene.items[i],sight))return h;
    for(unsigned i=0;i<count;++i)if(scene.items[i].whole==Part::Content)
        if(const auto h=touched(scene.items[i],sight))return h;
    float u,v;
    if(scene.menuCount && onSheet(scene,sight,u,v))
        for(unsigned i=0;i<scene.menuCount && i<maxMenus;++i)if(scene.menus[i].holds(u,v)) {
            Hit h;
            h.menu=true;h.u=u;h.v=v;
            return h;
        }
    // Never steal a hit in the game, including at extreme theater tilts.
    float range;
    if(freeRay && scene.eye.valid() && !scene.panel && scene.eye.meets(sight,u,v,range) &&
       std::hypot(u-.5f,v-.5f)<=.5f && !onSheet(scene,sight,u,v)) {
        return {menuIds-1,Part::RoomEye,false,.5f,.5f,range};
    }
    return {};
}
void showGold(Scene& scene,const View& view,float u,float v,bool limit) noexcept {
    auto& g=scene.gold;
    g={true,u,v,towards(view.at,scene.sheet.point(u,v))};
    if(limit) {
        g.lens=view;
        view.rim(g.sight.yaw,g.sight.pitch);
    }
}
Sight goldSight(const Scene& scene,float u,float v,bool absolute) noexcept {
    const auto& gold=scene.gold;
    if(!gold.valid)return towards({},scene.sheet.point(u,v));
    // The displayed pixel is already a complete ray. A fractional rim
    // correction can cross a pane edge. Keep it even when the only change
    // since publication was a very small movement of the physical hand.
    if(u==gold.u && v==gold.v)return gold.sight;
    auto now=towards(gold.sight.from,scene.sheet.point(u,v));
    // A physical client position replaces the previous pixel. Project
    // it through the same lenses, even if it crossed the entire theater.
    // Relative counts instead start at the ring the player saw.
    if(absolute && gold.lens.valid()) {
        gold.lens.rim(now.yaw,now.pitch);
        return now;
    }
    const auto then=towards(gold.sight.from,scene.sheet.point(gold.u,gold.v));
    const float dx=std::remainder(gold.sight.yaw-then.yaw,6.2831853f),dy=gold.sight.pitch-then.pitch;
    if(dx!=0 || dy!=0) {
        now.yaw=std::remainder(now.yaw+dx,6.2831853f);
        now.pitch=std::clamp(now.pitch+dy,-1.57f,1.57f);
    }
    return now;
}
bool underGold(const Scene& scene) noexcept {
    return scene.pointer && scene.gold.valid && hit(scene,scene.gold.sight,false);
}
Sight pointerAt(const Scene& scene,const Hand& hand) noexcept {
    Sight s;
    if(hand.onContent)for(unsigned i=0;i<scene.count && i<maxItems;++i) {
        const auto& item=scene.items[i];
        if(item.whole==Part::Content && item.id && item.id==scene.user.id)return towards({},item.place.point(hand.u,hand.v));
    }
    const bool known=scene.handSerial==hand.serial;
    s.yaw=known?scene.ringYaw:hand.startYaw;
    s.pitch=known?scene.ringPitch:hand.startPitch;
    steer(s.yaw,s.pitch,hand.x-(known?scene.ringX:0),hand.y-(known?scene.ringY:0));
    return s;
}
} // namespace vr::pane
