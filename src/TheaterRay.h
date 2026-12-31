#pragma once
#include "Bridge.h"
#include "Theater.h"

namespace vr {
// One sample for the stereo pair. Depth Mode already drives the native
// client pixel. Only its *appearance* in each eye needs to be transformed.
struct TheaterRay {
    enum class Layer { Panel=0,World=1,Desktop=2,Artwork=3 };
    float u=-1,v=-1;
    Layer layer=Layer::Panel;
    Theater::Vector apex{}; // one physical wedge, in recentered metres
    bool menu{};
    float contact=1;
    bool ready() const noexcept {return u>=0 && u<1 && v>=0 && v<1;}

    static TheaterRay pick(const Theater& room,const Sample& src,float x,float y,
                           bool overMenu,bool showHud,bool split,bool displayOnly=false) noexcept {
        TheaterRay r;
        if(!room.aperture.valid() || !(x>=0 && y>=0 && x<1 && y<1))return r;
        r.u=x;r.v=y;r.menu=overMenu;
        // Head, eye and panel placements already use metres. Convert the
        // shared hand from right/down/forward to OpenXR's right/up/back.
        const auto p=room.panel.emitter(x,y,room.eyes[0],room.eyes[1]);
        const auto a=Theater::rotate(room.head,{p.x,-p.y,-p.z});
        r.apex={a.x+room.center[0],a.y+room.center[1],a.z+room.center[2]};
        if(overMenu || src.info.panel!=GamePanel::Ordinary)return r;
        r.layer=Layer::World;
        if(!showHud || displayOnly)return r;
        if(!split || !src.hud || !src.hudColor) {
            r.layer=Layer::Desktop;
            return r;
        }
        const auto& hud=*src.hud;
        if(hud.modal || hud.over(x,y)!=HudPlane::None){
            r.layer=Layer::Panel;
            if(hud.relief.count)r.contact=hud.contactScale(x,y,&room.panel);
        }
        else if(hud.width && hud.height && hud.coverage.size()!=size_t((hud.width+3)/4)*((hud.height+3)/4))
            r.layer=Layer::Artwork;
        return r;
    }
    HudPlacement::Point emitter(const Eye& e) const noexcept {
        const float inv[]{-e.orientation[0],-e.orientation[1],-e.orientation[2],e.orientation[3]};
        const auto p=Theater::rotate(inv,{apex.x-e.position[0],apex.y-e.position[1],apex.z-e.position[2]});
        return {p.x,-p.y,-p.z};
    }
};
}
