// Physical and WARP tests of the production True VR compositor. No game,
// headset or recorded pixels are needed. Coordinates are client pixels.
#include "EyeWarp.h"
#include "HudDraw.h"
#include "Project.h"
#include "PointerRig.h"
#include "HudExtract.h"
#include "HudLabels.h"
#include "HudCells.h"
#include "HudTrack.h"
#include "WorldStereo.h"
#include "TestDevice.h"
#include "FrameLens.h"
#include <d3dcompiler.h>
#pragma comment(lib,"d3dcompiler.lib")
#include <algorithm>
#include <array>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <vector>

using namespace vr;
namespace {
void expect(bool ok,const char* msg) {if(!ok) throw std::runtime_error(msg);}
using P=HudPlacement;
float depression(P::Point p) {return std::atan2(-p.y,p.z)/P::rad;}
Eye pose(float x=0,float yaw=0,float pitch=0) {
    Eye e;
    e.position[0]=x;
    e.left=e.down=-1.75f;
    e.right=e.up=1.75f;
    const float a=.5f*P::rad*yaw,b=.5f*P::rad*pitch;
    e.orientation[0]=std::cos(a)*std::sin(b);
    e.orientation[1]=std::sin(a)*std::cos(b);
    e.orientation[2]=-std::sin(a)*std::sin(b);
    e.orientation[3]=std::cos(a)*std::cos(b);
    return e;
}
// The wedge's contact and the artwork must meet even when the contact
// is far from either tangent centre and the two eye frusta differ.
void verifyPoint(const P& surface,const Eye& eye,float u,float v,float scale,bool mustFit=false){
    float transform[16]{},tip[16]{};
    expect(surface.matrix(eye,scale,transform) && surface.pointer(eye,scale,u,v,tip),"Invalid panel pose");
    const auto a=surface.point(u,v);
    Eye physical=eye;for(auto& p:physical.position)p*=scale;
    float ref[16]{},clip[4]{};
    expect(eyePointMatrix({{1,1},1,0,.08f},physical,ref),"Reference projection");
    for(unsigned i=0;i<4;++i){
        expect(std::abs(transform[i]-ref[i])<1.e-6f,"Desk scale moved a panel");
        clip[i]=a.x*ref[i]+a.y*ref[i+4]+ref[i+8]+a.z*ref[i+12];
        expect(std::abs(clip[i]-(tip[i]*(2*u-1)+tip[i+4]*(1-2*v)+tip[i+12]))<2e-5f,
               "Cursor missed a panel texel");
    }
    if(mustFit)expect(clip[3]>0 && std::abs(clip[0])<.96f*clip[3] && std::abs(clip[1])<.96f*clip[3],
                      "Main HUD outside one eye");
}
void verifyPointer(const P& surface,const Eye& eye,float u,float v,float scale){
    float transform[16]{},tip[16]{};
    expect(surface.matrix(eye,scale,transform) && surface.pointer(eye,scale,u,v,tip),"Invalid panel pose");
    const auto a=surface.point(u,v);
    for(unsigned i=0;i<4;++i)
        expect(std::abs(a.x*transform[i]+a.y*transform[i+4]+transform[i+8]+a.z*transform[i+12]-
                        (tip[i]*(2*u-1)+tip[i+4]*(1-2*v)+tip[i+12]))<4e-5f,"Cursor missed the moved panel");
}
void facing(const P& panel,float u,float v){
    const auto p=panel.point(u,v),a=panel.point(u-.001f,v),b=panel.point(u+.001f,v);
    const auto t=panel.point(u,v-.001f),d=panel.point(u,v+.001f);
    auto distance=[](P::Point p){return std::hypot(p.x,p.y,p.z);};
    auto delta=[](P::Point a,P::Point b){return P::Point{a.x-b.x,a.y-b.y,a.z-b.z};};
    auto across=delta(b,a),down=delta(d,t);
    expect(std::abs(distance(p)-P::distance)<.00001f,"A curved corner receded");
    for(auto dir:{across,down})
        expect(std::abs(p.x*dir.x+p.y*dir.y+p.z*dir.z)<.0005f*distance(p)*distance(dir),
               "A HUD tangent no longer faces the seat");
    expect(std::abs(distance(across)*panel.angleY/(distance(down)*panel.angleX)-1)<.0015f,
           "Curving the HUD stretched a small icon");
}
void panelTransition() {
    // Independently project the game-space contact back to the physical
    // visor midpoint. Its line must run through the same visible desktop
    // pixel at every range, even as head orientation changes.
    unsigned samples=0,reachable=0,buttons=0;
    float peak=0,original=0;
    const int w=2560,h=1440;
    const Lens lens{1.47f,.89f};
    for(bool orbit:{false,true})for(float scale:{.5f,1.f,2.f})
    for(float curve:{0.f,55.f,100.f})for(float size:{80.f,100.f,120.f})
    for(float turn:{-12.f,0.f,12.f})for(float pitch:{0.f,-25.f,-42.f}) {
        const float angle=.41f,tilt=pitch*P::rad;
        auto camera=PointerView::direction(angle,tilt).head;
        const float seat[]{2,5,-8},feet[]{-1,0,0};
        for(int i=0;i<3;++i)camera.position[i]=seat[i];
        camera.position[1]+=.12f;
        auto le=pose(-.032f/scale,turn,pitch-5),re=pose(.032f/scale,turn,pitch-5);
        for(auto* item:{&le,&re}){
            item->position[0]+=.08f/scale;item->position[1]=.04f/scale;
            item->position[2]=-.063f/scale;
        }
        HeadPoseSample head{true,810,9};
        head.yaw=turn*P::rad;head.pitch=(pitch-5)*P::rad;
        std::copy_n(le.orientation,4,head.orientation);
        auto rig=PointerRig::locate(head,le,re,angle,seat,feet,orbit,3);
        const auto layout=P::fit(float(w)/h,size,P::defaultDrop,curve);
        auto legacy=rig;
        rig.ui=PointerPanel::locate(layout,le,re,scale);
        for(float range:{4.f,17.f,85.f}) {
            const auto projection=rig.projection(camera,lens,1/range);
            const auto old=legacy.projection(camera,lens,1/range);
            const auto input=PointerInput::bind({{},projection},camera,rig);
            for(int x:{580,581,1260,1824,1825})for(int y:{363,704,1032,1194,1195,1358}) {
                const float u=(x+.5f)/w,v=(y+.5f)/h;
                const auto p=layout.point(u,v);
                const float dx=p.x-.08f,dy=p.y-.04f,dz=p.z-.063f;
                const auto error=[&](PointerContact hit){
                    expect(hit.z>0,"Missing panel continuation");
                    const float a=(2*hit.x-1)*lens.tanX*hit.z-.08f/scale;
                    const float yCamera=(1-2*hit.y)*lens.tanY*hit.z;
                    const float b=yCamera*std::cos(tilt)+hit.z*std::sin(tilt)+.12f-.04f/scale;
                    const float c=hit.z*std::cos(tilt)-yCamera*std::sin(tilt)-.063f/scale;
                    return 1000.f*std::hypot(a/c-dx/dz,b/c-dy/dz);
                };
                const auto contact=projection.contact(u,v);
                // A downwards panel can extend outside the original
                // game frustum. Check the client pixel in every case.
                // Test exact angular continuation independently where
                // the physical ray intersects both views at this range.
                const float d=range/std::hypot(dx,dy,dz);
                const float X=d*dx+.08f/scale,Y=d*dy+.04f/scale-.12f,Z=d*dz+.063f/scale;
                const float depth=Y*std::sin(tilt)+Z*std::cos(tilt);
                const float rise=Y*std::cos(tilt)-Z*std::sin(tilt);
                const float yaw=turn*P::rad,look=(pitch-5)*P::rad;
                const float forward=dz*std::cos(yaw)-dx*std::sin(yaw);
                const float ahead=forward*std::cos(look)+dy*std::sin(look);
                const float side=dx*std::cos(yaw)+dz*std::sin(yaw);
                const float high=dy*std::cos(look)-forward*std::sin(look);
                if(std::abs(X)<depth*lens.tanX && std::abs(rise)<depth*lens.tanY &&
                   std::max(std::abs(side),std::abs(high))<1.5f*ahead) {
                    ++reachable;
                    if(y>=1195)++buttons;
                    peak=std::max(peak,error(contact));
                    original=std::max(original,error(old.contact(u,v)));
                }
                expect(contact.z!=0 && contact.x>=0 && contact.y>=0 && contact.x<1 && contact.y<1,
                       "Unreachable ray escaped the desktop");
                const auto hover=input.updated(rig,820).pixel(x,y,w,h);
                expect(hover.x==int(contact.x*w) && hover.y==int(contact.y*h),
                       "Hover and visible contact used different panel transforms");
                ++samples;
            }
        }
    }
    std::printf("Inventory transitions %u, max tangent offset at 1000 px focal %.4f, previous %.1f.\n",
                samples,peak,original);
    std::printf("Reachable panel rays %u including %u near the skill row.\n",reachable,buttons);
    expect(reachable>10000 && buttons>2500 && peak<.03f && original>30.f,"Panel edge changes aim");
}
// Follow a continuous mouse sweep, including the part outside the current
// field of view. Check the mapping before the game's depth lookup.
void sweepPanel() {
    unsigned samples{},matched{};
    const Lens lens{1.45f,.8f};
    const float feet[3]{},seat[]{0,4,-8};
    for(float curve:{0.f,50.f,100.f}) for(float size:{80.f,125.f})
    for(int pitch:{-40,0,40}) for(int yaw=-180;yaw<=180;yaw+=5) {
        auto l=pose(-.032f,float(yaw),float(pitch)),r=pose(.032f,float(yaw),float(pitch));
        r.left=-1.04f;l.right=1.06f;
        for(auto* eye:{&l,&r}){
            eye->up=1.05f;eye->down=-1.21f;
            eye->position[0]+=.04f;eye->position[2]=-.023f;eye->position[1]=.06f;
        }
        HeadPoseSample head{true,10,1};
        head.yaw=P::rad*yaw;head.pitch=P::rad*pitch;
        std::copy_n(l.orientation,4,head.orientation);
        auto rig=PointerRig::locate(head,l,r,0,seat,feet,false,1);
        const auto layout=P::fit(16.f/9,size,P::defaultDrop,curve);
        rig.ui=PointerPanel::locate(layout,l,r,1);
        auto camera=rig.view(feet).head;
        std::copy_n(seat,3,camera.position);
        const auto m=rig.projection(camera,lens,.1f);
        expect(bool(m),"Missing curved pointer field");
        auto local=[&](unsigned i,float x,float y,float z) {
            const auto* h=m.head.rotation+i;
            return x*h[0]+y*h[1]+z*h[2];
        };
        for(float v:{.07f,.45f,.93f}) {
            float last=-2;
            for(int x=0;x<512;++x) {
                const float u=(x+.5f)/512;
                const auto d=m.direction(u,v);
                auto dot=[&](unsigned i){return local(i,d.v[0],d.v[1],d.v[2]);};
                const float z=dot(6),a=dot(0)/z,b=dot(3)/z;
                expect(z>0 && a>=-m.bounds.left && a<=m.bounds.right &&
                       b>=-m.bounds.down && b<=m.bounds.up,"Pointer escaped the common lens");
                if(!pitch && v==.45f) expect(a>=last-.00001f,"Continuous horizontal motion reversed");
                last=a;
                ++samples;
                if(std::abs(yaw)>70 || x%16!=0)continue;
                const auto p=layout.point(u,v);
                // Independently express the physical panel sample in the
                // wearer's coordinate system, without using the mapped ray.
                const float dx=p.x-.04f,dy=p.y-.06f,dz=p.z-.023f;
                const auto* front=camera.front;
                const auto* up=camera.up;
                const float physical[]{
                    dx*(up[1]*front[2]-up[2]*front[1])+dy*(up[2]*front[0]-up[0]*front[2])+dz*(up[0]*front[1]-up[1]*front[0]),
                    dx*up[0]+dy*up[1]+dz*up[2],dx*front[0]+dy*front[1]+dz*front[2]};
                const float depth=physical[2];
                if(depth<=0 || std::abs(physical[0])>.94f*depth || std::abs(physical[1])>.94f*depth)continue;
                expect(std::hypot(a-physical[0]/depth,b-physical[1]/depth)<.00001f,
                       "Visible panel edge pulled the ray sideways");
                ++matched;
            }
        }
    }
    expect(matched>5000,"Insufficient tilted inventory samples");
    std::printf("Panel sweep %u rays, %u checked against visible HUD positions.\n",samples,matched);
}

// Cross every edge of the old detached patch one client pixel at a time.
// The pointer origin depends only on hand UV. An identical ray at a
// menu transition or a different terrain depth must keep the same origin.
void continuousDesk() {
    auto distance=[](P::Point a,P::Point b){return std::hypot(a.x-b.x,a.y-b.y,a.z-b.z);};
    constexpr unsigned w=2560,h=1440;
    const auto skills=SkillArea::fallback(w,h);
    auto frame=std::make_shared<HudFrame>();
    frame->width=w;frame->height=h;frame->skills=skills;
    frame->coverage.assign(w*h/16,16);
    Sample sample{};
    sample.hud=frame;
    HudDraw::Pair pair{};
    pair.image=&sample;pair.hud=true;
    FrameInfo mouse{};
    mouse.mapped=true;mouse.grid.width=w;mouse.grid.height=h;
    unsigned checks=0,seams=0;
    float worstRatio=0,largest=0;
    for(float curve:{0.f,50.f,100.f}) for(float size:{70.f,100.f,130.f})
    for(float drop:{32.f,P::defaultDrop,67.f}) for(float pitch:{0.f,-45.f}){
        pair.panel=P::fit(float(w)/h,size,drop,curve);
        auto left=pose(-.032f,17,pitch),right=pose(.032f,17,pitch);
        if(pitch) for(auto& q:right.orientation)q=-q;
        auto sweep=[&](unsigned x,unsigned y,unsigned dx,unsigned dy,unsigned count){
            P::Point last{},apex{};
            auto area=HudPlane::None;
            for(unsigned i=0;i<count;++i,x+=dx,y+=dy){
                const float u=(x+.5f)/w,v=(y+.5f)/h;
                mouse.grid.x=u;mouse.grid.y=v;
                mouse.cursorX=1-u;mouse.cursorY=1-v;
                pair.aim(mouse,left,right);
                const auto a=pair.emitter;
                expect(a.z>.38f && a.z<1.16f && std::abs(a.x)<.38f && a.y>0,
                       "Emitter outside its physical range");
                expect(pair.onControl(mouse) && mouse.cursorX==u && mouse.cursorY==v,
                       "Class change shifted client coordinate");
                const auto* panel=pair.control(mouse);
                expect(panel==&pair.panel,"Control changed sheets");
                const auto point=panel->point(u,v);
                const auto next=frame->over(u,v);
                if(i){
                    const auto step=distance(point,last);
                    const auto nearStep=distance(a,apex);
                    expect(step>0 && step<.004f,"Discontinuous HUD motion");
                    const auto err=std::abs(nearStep/step-pair.panel.handScale());
                    worstRatio=std::max(worstRatio,err);
                    largest=std::max(largest,step);
                    expect(err<.0004f,"Near emitter did not travel in parallel");
                    if(next!=area)++seams;
                    ++checks;
                }
                area=next;last=point;apex=a;
            }
        };
        sweep(w/2,0,0,1,h);
        sweep(0,skills.top+8,1,0,w);
        sweep(w/12,skills.line-4,0,1,8);
        // A modal window takes over every pixel including a skill
        // underneath it, without changing contact or near surface.
        frame->modal=true;
        const auto fixed=pair.emitter;
        mouse.cursorX=.77f;mouse.cursorY=.18f;
        pair.aim(mouse,right,left);
        expect(distance(fixed,pair.emitter)<.00001f && pair.control(mouse)==&pair.panel,
               "A dialog moved the pointer");
        frame->modal=false;
    }
    expect(seams==216,"Incorrect number of panel/skill crossings");
    // A raised picture changes only the visible tip. Use a different client
    // size from the HUD, seat translations, and a hand halfway up the shoulder.
    {
        auto art=std::make_shared<HudFrame>(*frame);
        art->lowerWindow=art->separateWindows=true;art->extraRows=h;
        art->coverage.assign(w*h/16,0x40);
        expect(art->relief.popup(960,480,1600,960),"Invalid relief site");
        Sample packet{};packet.hud=art;
        auto overlay=pair;overlay.image=&packet;
        auto hand=mouse;hand.grid.width=1920;hand.grid.height=1080;hand.grid.travel=17;
        struct Site {unsigned x;float ratio;};
        // 707.5 is 3/8 along the 700--720 mesh edge, with endpoint
        // strengths .03*smoothstep(.2)=.00312 and .03 respectively.
        constexpr float shoulder=1.f/(.625f/.99688f+.375f/.970f);
        constexpr Site sites[]={{673,1.f},{707,shoulder},{960,.970f}};
        for(bool orbit:{false,true})for(float scale:{.7f,1.3f})for(float curve:{0.f,70.f}) {
            overlay.panel=P::fit(float(w)/h,100,P::defaultDrop,curve,.34f,-.21f,42);
            overlay.scale=scale;
            const auto a=pose(-.032f/scale,9,-7),b=pose(.032f/scale,9,-7);
            for(auto route:{PointerRoute::Panel,PointerRoute::FromOverlay})for(const auto site:sites) {
                const float u=(site.x+.5f)/1920,v=535.5f/1080;
                hand.grid.x=u;hand.grid.y=v;hand.grid.orbit=orbit;hand.grid.route=route;
                hand.cursorX=.91f;hand.cursorY=.07f;
                overlay.aim(hand,a,b);
                const auto emitter=overlay.emitter;
                P local{};
                expect(overlay.onControl(hand) && hand.cursorX==u && hand.cursorY==v &&
                       hand.grid.travel==17 && hand.grid.route==route,"Relief changed game input");
                const auto* hit=overlay.contact(hand,true,local);
                expect(hit && overlay.control(hand)==&overlay.panel &&
                       overlay.contact(hand,false,local)==&overlay.panel,"Relief changed the base owner");
                const auto p=overlay.panel.placed(u,v);
                expect(distance(hit->placed(u,v),{p.x*site.ratio,p.y*site.ratio,p.z*site.ratio})<.00001f &&
                       distance(overlay.emitter,emitter)==0,"Incorrect raised contact or emitter");
                verifyPointer(*hit,a,u,v,scale);verifyPointer(*hit,b,u,v,scale);
                hand.grid.route=PointerRoute::World;
                expect(!overlay.contact(hand,true,local),"Relief stole a world pick");
                hand.grid.route=PointerRoute::Panel;overlay.displayOnly=true;
                expect(!overlay.contact(hand,true,local),"Old image retained relief input");
                overlay.displayOnly=false;
            }
        }
    }
    // A clipped 10x10 cell. First x spans 353..360, first y spans 233..243.
    // At (356.5,238.5), 95% of the UV weight falls on the TR--BL
    // shared edge (7 pixels outside the body), 5% on the full-rise BR.
    {
        HudFrame f{};f.width=960;f.height=640;f.lowerWindow=true;f.extraRows=407;
        f.window={353,233,700,533};
        const auto checkCorner=[&](float rise){
            const float edge=1-rise*.44f*.44f*2.12f;
            const float q=1.f/(.95f/edge+.05f/(1-rise));
            const float u=356.5f/960,v=238.5f/640;
            expect(std::abs(f.contactScale(u,v)-q)<.00001f,"Wrong clipped HUD corner contact");
            expect(std::abs(f.contactScale(u,238.f/640-.0000001f)-f.contactScale(u,238.f/640+.0000001f))<.00001f,
                   "Discontinuous corner");
        };
        expect(f.relief.popup(360,240,600,400),"Window body");
        checkCorner(.03f);
        expect(f.contactScale(352.5f/960,238.5f/640)==1,"Lift outside the drawn window");
        f.extraRows=399;
        expect(f.contactScale(.5f,.5f)==1,"Partial strip claimed a clipped body");
        f.lowerWindow=false;f.modal=true;f.relief.clear();
        f.labels={{20,233,353,533,3.f}};
        expect(f.relief.modal(360,240,600,400,false),"Primary body");
        checkCorner(.045f); // this time the label cuts the same rectangle
    }
    // Same height arithmetic as a short HudExtract atlas. Row 426 is
    // the first visible row in a 4x4 tile beginning at 424.
    {
        HudFrame f{};f.width=960;f.height=640;f.extraRows=(f.height+2)/3;
        f.lowerWindow=true;f.window={352,426,700,636};
        expect(!f.windowVote(1u<<30,106,true) && f.windowVote(1u<<30,107,true) &&
               !f.windowVote(1u<<30,106,false) && f.windowVote(1u<<21,106,false),
               "A mixed tile needs an explicit late-window vote");
        expect(f.relief.popup(360,434,600,620),"Short strip popup");
        const float u=356.5f/960;
        // First cell x 352..360, y 426..436. 8 source pixels outside
        // either edge gives a wall of .36. BR alone is on the plateau.
        const float edge=1-.03f*.36f*.36f*2.28f;
        const float ratio=1.f/(.8875f/edge+.1125f/.97f);
        expect(std::abs(f.contactScale(u,431.5f/640)-ratio)<.00001f &&
               f.contactScale(u,425.5f/640)==1,"Wrong contact at actual strip seam");
        f.relief.clear();
        expect(f.relief.popup(360,425,600,620) && f.contactScale(.5f,.8f)==1,
               "Window missing one source row still raised a tip");
    }
    // Pressed buttons can change coverage before the headset texture
    // arrives. The registration for the current hand wins in both directions.
    mouse.grid.route=PointerRoute::World;
    expect(!pair.onControl(mouse),"Older panel intercepted a current world hover");
    mouse.grid.route=PointerRoute::Panel;
    frame->coverage.clear();
    mouse.cursorX=.1f;mouse.cursorY=.9f;
    expect(pair.onControl(mouse) && mouse.cursorX==mouse.grid.x && mouse.cursorY==mouse.grid.y,
           "Missing pressed-state ink moved a panel contact");
    pair.hud=false;pair.image=nullptr;
    expect(pair.control(mouse)==&pair.panel,"A missed texture sent the pressed control onto terrain");
    pair.displayOnly=true;
    expect(!pair.control(mouse),"A stale display packet became interactive");
    const auto defaultView=P::fit(16.f/9,100,P::defaultDrop);
    expect(defaultView.handScale()==P::emitterScale,"Default travel reduced");
    const auto middle=defaultView.point(.5f,P::skillCenter);
    expect(std::abs(depression(middle)-48.022f)<.015f &&
           std::abs(depression(defaultView.point(.5f,1))-51.5f)<.001f,"Default skill bar height");
    expect(std::abs(depression(defaultView.point(.5f,0))+20.f)<.01f &&
           std::abs(depression(defaultView.point(.5f,.5f))-15.75f)<.01f,"Top or centre of HUD");
    const auto head=pose();
    const auto neutral=defaultView.emitter(.5f,.5f,head,head);
    expect(distance(neutral,P::neutralEmitter)<.00001f,"Moving the hand centre moved the neutral origin");
    const auto angle=[](P::Point a,P::Point b){
        const auto len=[](P::Point p){return std::hypot(p.x,p.y,p.z);};
        return std::acos(std::clamp((a.x*b.x+a.y*b.y+a.z*b.z)/(len(a)*len(b)),-1.f,1.f))/P::rad;
    };
    const auto below=defaultView.point(.5f,P::skillCenter+.001f);
    const float tilt=std::atan2(middle.z-below.z,middle.y-below.y)/P::rad;
    const float height=distance(defaultView.point(.5f,0),defaultView.point(.5f,1));
    const float span=angle(defaultView.point(1,0),defaultView.point(1,1));
    // Independent measurements of the 0.9.50.16 transverse sphere.
    const float oldEdge=1/std::cosh(44.25f*P::rad*16/9);
    const float oldSpan=2*std::asin(oldEdge*std::sin(44.25f*P::rad))/P::rad;
    expect(tilt>26 && tilt<32 && span>54 && span>oldSpan+14,"Outer columns pinched or skills too flat");
    for(int col=0;col<=100;++col) {
        const float u=col/100.f;
        const float column=distance(defaultView.point(u,0),defaultView.point(u,1));
        expect(std::abs(column/height-1)<.0001f,"Outer columns shorter than centre");
        for(float v:{.02f,.5f,.94f}) {
            const float width=distance(defaultView.point(u+.001f,v),defaultView.point(u-.001f,v));
            const float row=distance(defaultView.point(u,v+.001f),defaultView.point(u,v-.001f));
            expect(std::abs(width/row*9/16-1)<.001f,"Default surface distorted a square");
        }
    }
    std::printf("HUD edge span %.2f of 71.5 degrees (previous %.2f of 88.5), skills %.2f down, tilt %.2f from vertical.\n",
                span,oldSpan,depression(middle),tilt);
    // Check the whole grid against the observed asymmetric frusta. A
    // conformal mapping can still put side controls far beyond both eyes.
    constexpr unsigned total=201*101;
    std::array<bool,total> reached{};
    for(bool standard:{false,true})for(float yaw:{0.f,-30.f,30.f})for(float pitch:{0.f,-20.f,-30.f}){
        if(!standard && yaw)continue;
        const auto smaller=P::fit(16.f/9,P::minSize,P::defaultDrop);
        float m[2][16]{};
        for(int i=0;i!=2;++i){
            auto eye=pose(i?.032f:-.032f,yaw,pitch);
            eye.left=i?-1.21580529f:-1.70475388f;eye.right=i?1.667855f:1.1867528f;
            eye.down=i?-1.724025f:-1.74230444f;eye.up=i?1.17566f:1.16351247f;
            expect(defaultView.matrix(eye,1,m[i]),"Invalid desk frustum");
        }
        unsigned either=0,both=0;
        for(unsigned j=0;j<=100;++j)for(unsigned i=0;i<=200;++i){
            const auto p=(standard?defaultView:smaller).point(i/200.f,j/100.f);
            unsigned visible=0;
            for(const auto& mat:m){
                auto clip=[&](int k){return p.x*mat[k]+p.y*mat[k+4]+mat[k+8]+p.z*mat[k+12];};
                if(std::max(std::abs(clip(0)),std::abs(clip(1)))<clip(3))++visible;
            }
            if(standard && visible==2)reached[j*201+i]=true;
            if(!yaw && i>=64 && i<=136 && j>=90 && j<=97)
                expect(visible==2,"Skill row lost in one eye");
            either+=visible>=1;both+=visible==2;
        }
        if(yaw)continue;
        std::printf("HUD %s at %.0f deg: %u/%u both, %u either.\n",
                    standard?"default":"small",pitch,both,total,either);
        if(standard) {
            expect(either>=total*.92f && both>=total*.76f,"Default controls beyond intended reach");
        } else if(pitch!=-20)
            expect(either>=total*.99f && both>=total*.89f,"Outer controls at the small scale");
    }
    expect(std::all_of(reached.begin(),reached.end(),[](bool q){return q;}),
           "HUD pixels outside binocular reach through 30-degree turns");
    std::printf("Paired surface sweep %u steps, %u crossings, largest step %.3f mm, scale error %.6f.\n",
                checks,seams,1000*largest,worstRatio);
}
void placement(){
    for(float curve:{0.f,40.f,81.f,100.f}) {
        const auto base=P::fit(16.f/9,100,32,curve,1.33f);
        const auto lift=P::fit(16.f/9,100,32,curve,1.33f,.7f);
        const auto bow=P::fit(16.f/9,100,32,curve,1.33f,.7f,100);
        expect(bow.mesh() && bow.sine==lift.sine && lift.sine==base.sine &&
               lift.forward==base.forward && bow.forward==base.forward,"Height changed the seat angle");
        for(float u:{0.f,.1f,.3f,.5f,.75f,1.f})for(float v:{0.f,.15f,.5f,.945f,1.f}) {
            const auto a=base.placed(u,v),b=lift.placed(u,v),c=bow.placed(u,v);
            expect(std::abs(b.y-a.y-.7f)<1e-5f && b.x==a.x && b.z==a.z,"Height is not straight up");
            if(u==0 || u==1 || v==.5f)
                expect(c.x==b.x && c.y==b.y && c.z==b.z,"Bulge moved a side or the horizontal midline");
            if(u==.5f && (v==0 || v==1))
                expect((c.y-b.y)*(1-2*v)>.40f,"Full bulge was too small or asymmetric");
            for(float side:{-.032f,.032f})verifyPointer(bow,pose(side,20,-10),u,v,1);
        }
    }
    Settings s;
    expect(s.gameHud && s.worldLabels && s.hudSize==100 && s.skillDrop==P::defaultDrop &&
           s.hudCurve==P::defaultCurve,"HUD defaults");
    auto panel=P::fit(16.f/9,s.hudSize,s.skillDrop);
    // Reserve room for a boot half a metre behind the avatar centre
    // at the reproduced Fixed Mode zoom, including the upper paint.
    const auto boot=std::atan2(7.826f,8.574f-.50f)/P::rad;
    expect(depression(panel.point(.5f,.895f))>boot+.5f && depression(panel.point(.5f,1))<52,
           "Skills cover the avatar or sit outside the bottom of the measured view");
    for(bool left:{true,false}){
        auto e=pose(left?-.016f:.016f);
        e.left=left?-1.70475388f:-1.21580529f;e.right=left?1.1867528f:1.667855f;
        e.down=left?-1.74230444f:-1.724025f;e.up=left?1.16351247f:1.17566f;
        for(float curve:{0.f,40.f,100.f}){
            const auto main=P::fit(16.f/9,s.hudSize,s.skillDrop,curve);
            expect(std::abs(depression(main.point(.5f,0))+20.f)<.001f,"Upper edge moved with curvature");
            for(float u:{0.f,.15f,.5f,.85f,1.f})for(float v:{0.f,.72f,1.f})
                verifyPoint(main,e,u,v,2,u==.5f && v<1);
            for(float u:{.32f,.5f,.68f})verifyPoint(main,e,u,.93f,2);
        }
    }
    for(float aspect:{1.f,4.f/3,16.f/9,21.f/9,32.f/9})
        for(float size:{P::minSize,s.hudSize,P::maxSize})
            for(float curve:{0.f,36.f,100.f}){
                const auto fit=P::fit(aspect,size,s.skillDrop,curve);
                const auto& main=fit;
                expect(std::abs(depression(fit.point(.5f,1))-s.skillDrop)<.001f,"Resize or curve moved the bar");
                expect(std::abs(fit.halfWidth/fit.halfHeight-aspect)<.001f,"HUD artwork stretched");
                if(curve==0) {
                    const auto a=main.point(.91f,.76f);
                    const float localY=2*(P::flatPivot-.76f)*P::distance*main.halfHeight;
                    expect(std::abs(a.z*main.cosine-a.y*main.sine-P::distance)<.0001f &&
                           std::abs(a.x-P::distance*.82f*main.halfWidth)<.0001f &&
                           std::abs(a.y*main.cosine+a.z*main.sine-localY)<.0001f,"Flat mode bent");
                }
                for(float u:{0.f,.21f,.5f,.8f,1.f})if(curve==100){
                    for(float v:{0.f,.45f,1.f})facing(main,u,v);
                    for(float v:{.82f,.945f,1.f})facing(fit,u,v);
                }
                for(float yaw:{0.f,-18.f,57.f})for(float pitch:{0.f,11.f,-39.f}){
                    Eye eye=pose(-.032f,yaw,pitch);
                    verifyPoint(fit,eye,.21f,.87f,1);
                    eye.position[0]/=1.875f;
                    verifyPoint(fit,eye,.93f,.98f,1.875f);
                    verifyPoint(main,eye,.17f,.12f,1.875f);
                }
            }
    float m[16]{};
    expect(!P::fit(0,s.hudSize,s.skillDrop).matrix(pose(),1,m) &&
           !panel.matrix(pose(),std::numeric_limits<float>::quiet_NaN(),m) &&
           !panel.pointer(pose(),1,1.1f,.45f,m),"Invalid input accepted");
}
// Sliding the HUD moves every point by the same distance along the floor.
// Drawing, the wedge and the ray through the mouse must all agree on it.
void slide(){
    const auto rest=P::fit(16.f/9,100,P::defaultDrop,40);
    expect(rest.forward==0 && P::fit(16.f/9,100,P::defaultDrop,40,9).forward==P::farthest &&
           P::fit(16.f/9,100,P::defaultDrop,40,-9).forward==P::nearest &&
           !(P::fit(16.f/9,100,P::defaultDrop,40,std::numeric_limits<float>::quiet_NaN()).halfWidth>0),"Slide limits");
    float closest=9;
    for(float forward:{P::nearest,-.3f,0.f,.6f,P::farthest})
    for(float curve:{0.f,40.f,100.f})for(float size:{P::minSize,100.f,P::maxSize})
    for(float drop:{P::minDrop,32.f,P::defaultDrop,67.f,P::maxDrop})for(float scale:{.5f,1.f,2.f}) {
        const auto still=P::fit(16.f/9,size,drop,curve),moved=P::fit(16.f/9,size,drop,curve,forward);
        if(drop>=32 && drop<=67)expect(moved.forward==forward,"Existing slide range changed");
        expect(moved.forward>=forward && (moved.forward==forward ||
                std::min(still.point(.3f,0).z,still.point(.3f,1).z)+forward<=.101f),
                "Slide clamped away from the seat without a nearby edge");
        for(const float back:{-.07f,0.f,.25f}) {
        const float lean[]{.09f,.05f,back};
        auto left=pose(-.032f/scale,14,-20),right=pose(.032f/scale,14,-20);
        for(auto* e:{&left,&right})for(int i=0;i<3;++i)e->position[i]+=lean[i]/scale;
        float m[16]{},ref[16]{};
        Eye metres=left;
        for(auto& p:metres.position)p*=scale;
        expect(moved.matrix(left,scale,m) && eyePointMatrix({{1,1},1,0,.08f},metres,ref),"Slide projection");
        const auto ui=PointerPanel::locate(moved,left,right,scale);
        expect(bool(ui),"The head lost the HUD");
        for(float u:{0.f,.3f,.5f,1.f})for(float v:{0.f,.5f,.945f,1.f}) {
            const auto a=still.point(u,v),b=moved.point(u,v);
            for(int i=0;i<4;++i) {
                const float seen=b.x*m[i]+b.y*m[i+4]+m[i+8]+b.z*m[i+12];
                const float wanted=a.x*ref[i]+a.y*ref[i+4]+ref[i+8]+(a.z+moved.forward)*ref[i+12];
                expect(std::abs(seen-wanted)<2e-5f,"The HUD did not move straight along the floor");
            }
            verifyPointer(moved,left,u,v,scale);
            // The ray of the mouse starts at the head and ends at the same spot.
            const float ray[]{b.x-ui.centre.x,b.y-ui.centre.y,b.z-ui.centre.z};
            const float spot[]{a.x-lean[0],a.y-lean[1],a.z+moved.forward+lean[2]};
            for(int i=0;i<3;++i)expect(std::abs(ray[i]-spot[i])<1e-5f,"Mouse and HUD disagree");
            if(u>.2f && u<.8f)closest=std::min(closest,a.z+moved.forward);
        }
        const auto near1=still.emitter(.2f,.8f,left,right),near2=moved.emitter(.2f,.8f,left,right);
        expect(near1.x==near2.x && near1.y==near2.y && near1.z==near2.z,"The hand moved with the HUD");
        }
    }
    expect(closest>.05f,"The middle of the HUD can end up behind the player");
    // Standing in or behind the sheet has no usable ray.
    for(float curve:{0.f,40.f,100.f}) {
        const auto close=P::fit(16.f/9,100,P::defaultDrop,curve,P::nearest);
        auto l=pose(-.032f),r=pose(.032f);
        l.position[2]=r.position[2]=-1.9f;
        expect(!PointerPanel::locate(close,l,r,1) && PointerPanel::locate(rest,l,r,1),"Head inside the HUD");
    }
    std::printf("Sliding HUD passed. Nearest centre point %.2f m in front.\n",closest);
}
void movement(){
    constexpr int w=160,h=90,stride=167;
    std::vector<uint32_t> grid(stride*h);
    auto make=[&](unsigned now,int x,int y,bool support,const HudFrame* previous,
                  float advance=0,float sidestep=0,uint64_t generation=1){
        std::fill(grid.begin(),grid.end(),0);
        HudFrame form;
        form.generation=generation;form.time=now;form.lens={1,.5625f};
        form.camera.front[2]=form.camera.up[1]=1;
        form.camera.position[0]=sidestep;form.camera.position[2]=advance;
        form.width=w*4;form.height=h*4;
        if(x>0){
            for(int i=x-4;i<x+4;i++)for(int j=y-2;j<y+2;j++)
                grid[j*stride+i]=(1u<<31)|(5u<<26)|(4u<<21)|(11u<<16);
            if(support)for(int j=y+7;j<y+12;++j)for(int i=x-1;i<x+2;++i)
                grid[j*stride+i]=(1u<<29)|0x4800; // 8 m, character mask
        }
        expect(HudLabels::separate(form,grid.data(),stride,previous),"Invalid tracking grid");
        return form;
    };
    auto a=make(100,80,45,true,nullptr);
    expect(a.labels.size()==1 && a.labels.front().metres==8,"Floating damage lacks a source");
    auto b=make(161,63,40,false,&a,1,1.5f);
    expect(b.labels.size()==1 && std::abs(b.labels.front().metres-7)<.01f &&
           b.labels.front().top==148 && b.labels.front().measured==100,"Number didn't follow changed camera and rise");
    auto c=make(238,63,35,false,&b,1,1.5f);
    auto d=make(310,63,31,false,&c,1,1.5f);
    expect(c.labels.size()==1 && d.labels.size()==1 && d.labels.front().metres==7,"Depth jumped during rise");
    expect(make(369,63,30,false,&d,1,1.5f).labels.empty(),"Inferred depth extended its own lifetime");
    expect(make(184,63,40,false,&b,1,1.5f,2).labels.empty(),"Label predicted after travel");
    expect(make(184,88,40,false,&b,1,1.5f).labels.empty(),"Two numbers shared an unrelated range");
    expect(make(184,0,0,false,&b,1,1.5f).labels.empty(),"Old number left a ghost");
    expect(make(184,63,40,true,&b,1,1.5f).labels.front().metres==8,"Fresh evidence lost to a prediction");
    // A smooth hillside can change by metres between the word and
    // the actor. It must not steal the range of the silhouette below.
    make(100,80,45,false,nullptr);
    for(unsigned y=41;y<=66;++y)for(unsigned x=60;x<=100;++x)
        grid[y*stride+x]|=0x5000u-16u*(y-41);
    auto slope=a;
    expect(HudLabels::separate(slope,grid.data(),stride) && slope.labels.empty(),
           "A sloped surface anchored text by itself");
    for(unsigned y=54;y<=57;++y)for(unsigned x=78;x<=82;++x)
        grid[y*stride+x]=0x4c00u; // 16 m
    expect(HudLabels::separate(slope,grid.data(),stride) && slope.labels.size()==1 &&
           slope.labels.front().metres==16.f,"Lost foreground step below digits");
    std::fill(grid.begin(),grid.end(),16u<<16);
    expect(!HudLabels::separate(a,grid.data(),stride),"Full screen change became an opaque viewport");
    expect(!HudLabels::separate(a,grid.data(),w-1),"Short grid accepted");
}
void crowd(){
    constexpr int w=320,h=180;
    std::vector<uint32_t> grid(w*h);
    HudFrame frame;
    frame.generation=2;frame.time=150;frame.lens={1,.5625f};
    frame.camera.front[2]=frame.camera.up[1]=1;
    frame.width=w*4;frame.height=h*4;
    // No empty columns between titles. The middle actor must not
    // acquire its two neighbours, even if all three form a single run.
    const uint32_t depths[]{0x4400,0x4a00,0x4800}; // 4, 12, 8 m
    const float metres[]{4,12,8};
    for(int i=0;i<3;i++){
        const int mid=136+i*24;
        for(int x=mid-12;x<mid+12;x++)for(int y=70;y<74;y++)
            grid[y*w+x]=(1u<<31)|((i+1)<<26)|(4u<<21)|(11u<<16);
        for(int x=mid-2;x<=mid+1;x++)for(int y=78;y<=84;y++)
            grid[y*w+x]=(1u<<29)|depths[i];
    }
    auto detect=[&](){expect(HudLabels::separate(frame,grid.data(),w),"Invalid crowd");};
    detect();
    expect(frame.labels.size()==3,"Names at different depths became one word");
    for(unsigned i=0;i<3;i++){
        auto& a=frame.labels[i];
        expect(a.metres==metres[i] && a.tone==int(i+1) &&
               a.left<4*(136+24*i) && a.right>4*(136+24*i) &&
               (!i || frame.labels[i-1].right==a.left),"Cut crossed adjacent names");
    }
    for(int x=124;x<196;x++)for(int y=70;y<74;y++)
        grid[y*w+x]=(1u<<31)|(2u<<26)|(4u<<21)|(11u<<16);
    detect();
    expect(frame.labels.empty(),"Ambiguous shared ink assigned to one player");
    // A real space with the same hue can also separate two players.
    for(int x:{147,171})for(int y=70;y<74;y++)grid[y*w+x]=0;
    detect();
    expect(frame.labels.size()==3 && frame.labels.back().metres==8,"Missed gaps between allies");
    // Multiple words and a single actor are still one nameplate.
    for(int x=124;x<196;x++)if(x<158 || x>161)
        for(int y=78;y<=84;y++)grid[y*w+x]=0;
    detect();
    expect(frame.labels.size()==1 && frame.labels[0].metres==12,"Single long name torn in thirds");
}
// Model the observed UI signature using invented vertices and constants.
// The game can reuse the very same constant buffers for every name.
HudQuadData rangeQuad(int l,int t,int r,int b,float z,float scale=1.f){
    constexpr float w=960,h=540;
    HudQuadData q{};
    q.vs[0]=2/(w*scale);q.vs[5]=2/(h*scale);q.vs[15]=1;
    q.vs[3]=2*l/w-1;q.vs[7]=1-2*b/h;q.vs[11]=.0005f;
    q.ps[3]=.7f;q.ps[4]=1/w;q.ps[5]=1/h;
    q.ps[6]=.5f/.0254f;q.ps[7]=1000/.0254f;
    q.ps[20]=z/.0254f-50;q.ps[21]=50;
    for(unsigned i=0;i<4;i++){
        auto& v=q.vertex[i];
        v[0]=(i&1)?(r-l)*scale:0;
        v[1]=(i&2)?0:(b-t)*scale;
        v[3]=1;v[6]=(i&1)?.875f:.5f;v[7]=(i&2)?.75f:.625f;
    }
    return q;
}
using Part=WorldCaption::Kind;
struct NameCover {unsigned before=lab::nameCover.load();~NameCover(){lab::nameCover=before;}};
void rangeChecks(){
    WorldCaption a{};
    auto label=rangeQuad(-11,231,90,249,36.25f,.9f);
    expect(label.decode(960,540,1000,a) && a.left==0 && a.top==231 && a.right==90 &&
           a.bottom==249 && std::abs(a.metres-36.25f)<.001f,"Clipped native label or UI scale");
    expect(!label.decode(961,540,1000,a) && !label.decode(960,540,1170,a),
           "Mismatched frame accepted");
    auto no=label;
    no.vertex[2][0]=6;
    expect(!no.decode(960,540,1000,a),"Skew glyph atlas accepted");
    no=label;no.ps[3]=0;
    expect(!no.decode(960,540,1000,a),"Invisible draw accepted");
    no=label;no.ps[20]=std::numeric_limits<float>::quiet_NaN();
    expect(!no.decode(960,540,1000,a),"Invalid range accepted");
    no=label;no.ps[21]=no.ps[7];
    expect(!no.decode(960,540,1000,a),"Invalid bias accepted");
    no=label;no.vs[11]=.7f;
    expect(!no.decode(960,540,1000,a),"Different projection accepted");

    constexpr unsigned w=240,h=135;
    HudFrame f;
    f.width=4*w;f.height=4*h;
    std::vector<uint32_t> grid(w*h);
    for(unsigned x=0;x<w;x++){
        grid[(h-1)*w+x]=16u<<16;
        if(x>10)grid[(h-6)*w+x]=13u<<16; // Three busy panels above XP.
    }
    // The name occupies an area normally reserved for quest text. A
    // matching range can override the heuristic, a window cannot.
    for(unsigned x=202;x<222;x++)for(unsigned y=40;y<44;y++)
        grid[y*w+x]=(1u<<31)|(4u<<21)|(11u<<16);
    const std::vector<WorldCaption> q{{808,160,888,176,16},{180,118,249,134,28}};
    expect(HudLabels::separate(f,grid.data(),w,nullptr,q) && f.skills.line==536 &&
           f.nativeLabels==1 && f.labels.size()==1 && f.labels[0].metres==16 &&
           f.over(.86f,.31f)==HudPlane::None,"Lost range near panel, moved hidden label, or cut XP too high");
    grid[41*w+205]|=1u<<30;
    expect(HudLabels::separate(f,grid.data(),w,nullptr,q) && f.labels.empty() &&
           !f.nativeLabels && f.over(.86f,.31f)==HudPlane::Panel,"Stole a window pixel");
}

// The game draws a completion star, a quest icon and some emblems with
// other shaders than the name. They must ride along with their plate, and
// nothing that merely stands near a name may be pulled off the interface.
void emblems(){
    constexpr unsigned w=320,h=180;
    std::vector<uint32_t> cells(w*h),names(w*h);
    HudFrame f;
    f.generation=2;f.time=150;f.lens={1,.5625f};f.width=4*w;f.height=4*h;
    f.nameRows=f.height;f.namePass=true;f.camera.front[2]=f.camera.up[1]=1;
    const auto block=[&](std::vector<uint32_t>& to,unsigned l,unsigned t,unsigned r,unsigned b,uint32_t v){
        for(unsigned y=t;y<b;++y)for(unsigned x=l;x<r;++x)to[y*w+x]=v;
    };
    const auto name=[&](unsigned l,unsigned t,unsigned r,unsigned b,float z,uint64_t key){
        block(names,l,t,r,b,0xffff);
        WorldCaption q{4*l,4*t,4*r,4*b,z};
        q.isolated=true;q.region=key;q.contact={2.f*(l+r),4.f*b};
        return q;
    };
    std::vector<WorldCaption> quads{name(120,80,150,84,12,7),name(196,100,220,104,20,8)};
    const uint32_t paint=(9u<<16),solid=(16u<<16);
    block(cells,152,79,156,84,paint);     // a star right after the name
    block(cells,130,70,138,77,paint);     // an icon centred above it
    block(names,222,100,225,104,0xffff);  // an emblem inside the name pass
    block(cells,196,120,260,150,solid);   // a panel under the second name
    block(cells,100,60,104,64,paint);     // an unrelated speck
    block(cells,80,78,117,90,solid);      // a wide control beside the name
    expect(HudLabels::separate(f,cells.data(),w,nullptr,quads,names.data()),"Emblem scene rejected");
    unsigned star=0,above=0,inside=0;
    for(size_t i=f.nativeLabels;i<f.labels.size();++i) {
        const auto& a=f.labels[i];
        const auto on=[&](unsigned x,unsigned y){return a.left<=4*x && a.right>=4*x+4 && a.top<=4*y && a.bottom>=4*y+4;};
        const auto& first=f.labels[0];
        if(on(153,81)) {star++;expect(a.metres==first.metres && a.contact.x==first.contact.x && a.contact.y==first.contact.y && !a.isolated,"Star left its name");}
        if(on(133,73)) {above++;expect(a.metres==first.metres && !a.isolated,"Icon above left its name");}
        if(on(223,101)) {inside++;expect(a.metres==f.labels[1].metres && a.isolated,"Emblem of the name pass got lost");}
        expect(!on(230,130) && !on(101,61) && !on(100,84),"Pulled a control out of the interface");
    }
    expect(f.nativeLabels==2 && star==1 && above==1 && inside==1,"An emblem stayed on the flat interface");
    expect(f.over((4*153+1.f)/f.width,(4*81+1.f)/f.height)==HudPlane::None &&
           f.over((4*230+1.f)/f.width,(4*130+1.f)/f.height)!=HudPlane::None,"Pointer planes did not follow the emblem");
    std::printf("Emblems. %u beside, %u above and %u from the name pass joined their plates. Controls stayed.\n",star,above,inside);
}
// Names that nobody sees are kept for the eyes, but nothing else may lean
// on them: no icon, no damage number, no visible name at the same place.
void unseenNames(){
    NameCover keep;
    for(unsigned mode:{1u,2u}) {
        lab::nameCover=mode;
        constexpr unsigned w=320,h=180;
        std::vector<uint32_t> cells(w*h),names(w*h);
        HudFrame f;
        f.generation=2;f.time=150;f.lens={1,.5625f};f.width=4*w;f.height=4*h;
        f.nameRows=f.height;f.namePass=true;f.camera.front[2]=f.camera.up[1]=1;
        f.letterWidth=512;f.letterRows=256;
        const auto block=[&](std::vector<uint32_t>& to,unsigned l,unsigned t,unsigned r,unsigned b,uint32_t v){
            for(unsigned y=t;y<b;++y)for(unsigned x=l;x<r;++x)to[y*w+x]=v;
        };
        const auto name=[&](unsigned l,unsigned t,unsigned r,unsigned b,float z,uint64_t key,bool drawn){
            if(drawn)block(names,l,t,r,b,0xffff);
            WorldCaption q{4*l,4*t,4*r,4*b,z};
            q.isolated=true;q.region=key;q.contact={2.f*(l+r),4.f*b};q.ink={0,0,1};q.band=1.27f;
            return q;
        };
        std::vector<WorldCaption> quads{name(120,80,150,84,12,7,true),name(139,71,165,75,5,8,false),name(200,120,230,124,6,9,false)};
        block(cells,130,70,138,77,9u<<16);                              // an icon above the visible name
        block(names,230,120,236,124,0xffff);                            // ink that belongs to nobody,
        block(names,228,121,230,122,1);                                 // with two pixels inside the hidden name
        block(cells,212,112,218,118,(12u<<16)|(9u<<21)|(1u<<31));       // damage above the second hidden name
        WorldCaption digit{4*212,4*112,4*218,4*118,0};
        digit.kind=Part::Digit;digit.contact={860,500};
        quads.push_back(digit);
        expect(HudLabels::separate(f,cells.data(),w,nullptr,quads,names.data()),"Hidden names rejected");
        unsigned unseen=0,icon=0,loose=0,intact=0;
        for(size_t i=0;i<f.labels.size();++i) {
            const auto& a=f.labels[i];
            unseen+=a.unseen;
            if(a.unseen){expect(i<f.nativeLabels && (a.metres==5 || a.metres==6),"Wrong name kept");continue;}
            expect(a.metres==12,"Something visible leans on a hidden name");
            icon+=!a.isolated && a.kind==Part::Art;loose+=a.isolated && a.kind==Part::Art;
            intact+=a.isolated && a.kind==Part::Art && a.left<=4*228 && a.right>=4*236;
            expect(a.kind!=Part::Number,"A number took the range of a hidden name");
            expect(a.kind!=Part::Art || a.band<0,"Loose art inherited the test of a name");
        }
        std::printf("Hidden names, mode %u: %u kept for the eyes, %u icon and %u loose piece with the visible one.\n",mode,unseen,icon,loose);
        expect(unseen==(mode==2?2u:0u) && icon==1 && loose==1 && intact==1 && f.tally.hidden==2,"Hidden names not kept apart");
        // A crowd behind a hill leaves room for everything else.
        f.labels.clear();std::fill(cells.begin(),cells.end(),0);std::fill(names.begin(),names.end(),0);
        quads.clear();
        for(unsigned i=0;i<190;++i)
            quads.push_back(name(20+16*(i%17),20+6*(i/17),30+16*(i%17),23+6*(i/17),10+float(i),100+i,i%3==0));
        expect(HudLabels::separate(f,cells.data(),w,nullptr,quads,names.data()),"Crowd rejected");
        unsigned seen=0,farthest=0;
        for(const auto& a:f.labels)if(a.unseen)farthest=std::max(farthest,unsigned(a.metres));else ++seen;
        expect(seen==64 && f.nativeLabels==(mode==2?128u:64u) && (mode==1 || farthest<=10+97),"Hidden names took the room of visible ones");
    }
}
// A speech bubble, an interaction prompt and the list of new items. The
// first two move as one piece at one distance. The list and the party
// frames are part of the flat interface, letters included.
void floating(unsigned mode=1){
    NameCover keep;
    lab::nameCover=mode;
    constexpr unsigned w=320,h=180;
    HudFrame prior;
    float first=0;
    for(unsigned pass=0;pass<4;++pass) {
        std::vector<uint32_t> cells(w*h),names(w*h);
        HudFrame f;
        f.generation=2;f.time=150+30*pass;f.lens={1,.5625f};f.width=4*w;f.height=4*h;
        f.nameRows=f.height;f.namePass=true;f.camera.front[2]=f.camera.up[1]=1;f.camera.aspect=16/9.f;f.camera.fov=2*std::atan(.5625f);
        const auto half=[](float z){uint32_t x;std::memcpy(&x,&z,4);return uint32_t((((x>>23)-112)<<10)|((x>>13)&1023));};
        const auto block=[&](std::vector<uint32_t>& to,unsigned l,unsigned t,unsigned r,unsigned b,uint32_t v){
            for(unsigned y=t;y<b;++y)for(unsigned x=l;x<r;++x)to[y*w+x]=v|(to[y*w+x]&0x2000ffffu);
        };
        for(auto& c:cells)c=half(18.f);
        // The player stands below the middle, unless this frame misses him.
        if(pass!=2)for(unsigned y=100;y<150;++y)for(unsigned x=168;x<182;++x)cells[y*w+x]=half(4.f)|(1u<<29);
        const uint32_t back=16u<<16,letter=(16u<<16)|(6u<<21)|(5u<<26)|(1u<<31),thin=(9u<<16)|(5u<<21)|(4u<<26)|(1u<<31);
        block(names,100,70,130,74,0xffff);
        WorldCaption q{400,280,520,296,12};
        q.isolated=true;q.region=7;q.contact={460,296};
        // Somebody behind a wall stands closer to the bubble.
        WorldCaption hidden{400,270,520,278,6};
        hidden.isolated=true;hidden.region=8;hidden.contact={460,278};hidden.ink={0,0,1};
        f.letterWidth=512;f.letterRows=256;
        block(cells,92,44,142,64,back);          // bubble
        block(cells,97,48,136,52,letter);block(cells,97,55,120,59,letter);
        block(cells,113,64,117,67,back);         // its tail
        block(cells,164,84,174,90,back);         // a key
        block(cells,166,86,171,88,letter);
        for(unsigned x=178;x<204;x+=3)block(cells,x,85,x+2,89,thin); // words without a background
        block(cells,262,92,312,99,back);         // new items
        block(cells,270,94,300,97,letter);
        block(cells,262,102,312,109,back);block(cells,270,104,300,107,letter);
        block(cells,3,80,40,96,back);block(cells,8,84,30,88,letter); // party frame
        expect(HudLabels::separate(f,cells.data(),w,pass?&prior:nullptr,{q,hidden},names.data()),"Floating scene rejected");
        expect(f.nativeLabels==(mode==2?2u:1u),"Hidden name not kept");
        unsigned bubble=0,prompt=0,other=0;
        for(size_t i=f.nativeLabels;i<f.labels.size();++i) {
            const auto& a=f.labels[i];
            const auto on=[&](unsigned l,unsigned t,unsigned r,unsigned b){return a.left<=4*l && a.right>=4*r && a.top<=4*t && a.bottom>=4*b;};
            if(on(92,44,142,67)) {++bubble;expect(a.metres==f.labels[0].metres && a.contact.x==f.labels[0].contact.x,"Bubble left its speaker");}
            else if(on(164,84,204,90)) {
                ++prompt;
                if(!pass)first=a.metres;
                expect(std::abs(first-4)<.3f && std::abs(a.metres-first)<.15f,"Prompt changed its distance");
            } else ++other;
        }
        if(bubble!=1 || prompt!=1 || other)for(const auto& a:f.labels)std::printf("label %u %u %u %u at %.2f\n",a.left/4,a.top/4,a.right/4,a.bottom/4,a.metres);
        expect(bubble==1 && prompt==1 && !other,"A floating card was split, lost or joined by the flat interface");
        expect(f.over((4*280+1.f)/f.width,(4*95+1.f)/f.height)==HudPlane::Panel,"New items left the interface");
        prior=f;
    }
    std::puts("Floating cards. Bubble with its speaker, prompt in one piece, new items and party frames flat.");
}
// Four moving names can agree with one another while the scene and a
// fifth name stay fixed. Check the shared name/bar contact in world space
// against a stationary observer, including the frame the crowd leaves.
void fixedNameInCrowd(){
    constexpr float focal=1024,depth=20;
    const auto packet=[](unsigned tick,int move,int pan,bool known,bool alone=false){
        HudFrame f;
        f.width=2560;f.height=1440;f.generation=2;f.time=1000+20*tick;f.sequence=tick+1;
        f.lens={1.25f,.703125f};f.viewKnown=known;
        f.camera.front[2]=1;f.camera.up[1]=1;
        f.camera.position[0]=pan*depth/focal;
        for(unsigned k=0;k<(alone?1u:5u);++k){
            const unsigned x=unsigned(1280+int(k)*180+(k?move:0));
            WorldCaption name{x-40,696,x+40,712,depth};
            name.region=100+k;name.isolated=true;
            WorldCaption bar{x-45,712,x+45,720,depth};
            bar.kind=WorldCaption::Kind::Fill;bar.isolated=true;
            f.labels.push_back(name);f.labels.push_back(bar);
        }
        f.nativeLabels=unsigned(f.labels.size());
        return f;
    };
    const auto error=[](const HudFrame& f){
        const auto& a=f.labels[0];
        const auto& b=f.labels[1];
        expect(a.sameSpot(b) && a.contact.dx==b.contact.dx && a.contact.dy==b.contact.dy,
               "Name separated from its health bar");
        const auto& c=f.camera;
        const float x=(a.contact.x+a.contact.dx-1280)/focal;
        const float y=(720-a.contact.y-a.contact.dy)/focal;
        float p[3];
        for(int i=0;i<3;++i){
            const int j=(i+1)%3,k=(i+2)%3;
            const float right=c.up[j]*c.front[k]-c.up[k]*c.front[j];
            p[i]=c.position[i]+a.metres*(c.front[i]+x*right+y*c.up[i]);
        }
        return focal*std::hypot(p[0],p[1])/p[2];
    };
    auto prior=packet(0,0,0,true);
    HudTrack::stabilize(prior,nullptr);
    float worst=0;
    constexpr int motion[]{4,8,12,8,4,0,-4,-8,-12,-8,-4,0,4,8};
    unsigned tick=0;
    for(int move:motion){
        auto f=packet(++tick,move,0,true);
        HudTrack::stabilize(f,&prior);
        worst=std::max(worst,error(f));
        prior=std::move(f);
    }
    auto alone=packet(++tick,0,0,true,true);
    HudTrack::stabilize(alone,&prior);
    worst=std::max(worst,error(alone));
    std::printf("Confirmed stationary camera, four moving labels. Fixed name and bar peak %.3f px.\n",worst);
    expect(worst<.05f,"A moving crowd shifted a fixed name in a confirmed camera");

    // An unconfirmed camera report really can be a tick out. Preserve
    // recovery by the names, and a known quarter-frame text delay.
    prior=packet(0,0,0,true);
    HudTrack::stabilize(prior,nullptr);
    auto missing=packet(1,0,8,false);
    HudTrack::stabilize(missing,&prior);
    expect(missing.registered && error(missing)<.1f,"Lost recovery of an unconfirmed view");
    for(bool sparseBefore:{false,true})for(bool sparseNow:{false,true}){
        prior=packet(0,0,0,true,sparseBefore);
        HudTrack::stabilize(prior,nullptr);
        prior.textLag=.25f;
        auto delayed=packet(1,0,8,true,sparseNow);
        for(auto& a:delayed.labels){a.left-=6;a.right-=6;}
        HudTrack::stabilize(delayed,&prior);
        expect(error(delayed)<.05f,"A confirmed view lost the measured text delay");
    }
    // Readback can pick the latest complete HUD and retire one or two
    // intermediate captures. Text still trails a quarter of ONE game
    // frame. A moving neighbour must keep all seven pixels of its motion.
    for(unsigned span:{2u,3u})for(int step:{-8,8})for(bool sparse:{false,true}){
        prior=packet(0,0,0,true,sparse);
        HudTrack::stabilize(prior,nullptr);
        prior.textLag=.25f;prior.lagTop=7;prior.lagBase=125;
        const auto shifted=[&](unsigned tick,int angle,int velocity){
            auto f=packet(tick,7,angle,true,sparse);
            for(auto& a:f.labels){
                a.left=unsigned(int(a.left)-angle+velocity/4);
                a.right=unsigned(int(a.right)-angle+velocity/4);
            }
            return f;
        };
        const int pan=int(span)*step;
        auto next=shifted(span,pan,step);
        if(sparse){
            // Distinct captures within one Windows clock tick.
            prior.capturedSeconds=12;next.capturedSeconds=12+.004*span;
            next.time=prior.time;
        }
        HudTrack::stabilize(next,&prior);
        expect(error(next)<.05f,"Skipped HUD captures multiplied a one-frame text delay");
        expect(next.textLag==prior.textLag && next.lagTop==prior.lagTop && next.lagBase==prior.lagBase,
               "Skipped HUD captures taught the tracker a false delay");
        if(!sparse){
            const auto& p=next.labels[2].contact;
            const auto& fixed=next.labels[0].contact;
            expect(std::abs(p.x+p.dx-fixed.x-fixed.dx-(180+7))<.05f,"Skipped HUD captures erased real motion");
            auto resume=shifted(span+1,pan+step,step);
            HudTrack::stabilize(resume,&next);
            expect(error(resume)<.05f && resume.lagBase==next.lagBase && resume.lagTop==next.lagTop,
                   "A skipped capture was treated as zero camera motion");
            auto reverse=shifted(span+2,pan,-step);
            HudTrack::stabilize(reverse,&resume);
            expect(error(reverse)<.05f && reverse.lagBase>resume.lagBase,
                   "Text timing failed to resume after consecutive captures");
        }
    }
    // An invalid capture history cannot define a span or pass a learned
    // delay on to the next frame, even if the same regions reappear.
    for(unsigned mode=0;mode<7;++mode){
        prior=packet(0,0,0,true);
        prior.capturedSeconds=12;
        auto next=packet(2,0,16,true);
        next.capturedSeconds=12.04;
        switch(mode){
        case 0: ++next.generation;break;
        case 1: next.sequence=prior.sequence;break;
        case 2: prior.sequence=~uint64_t(0);next.sequence=0;break;
        case 3: prior.sequence=~uint64_t(0);break;
        case 4: next.time=prior.time-1;break;
        case 5: next.capturedSeconds=prior.capturedSeconds;break;
        case 6: next.capturedSeconds=prior.capturedSeconds-.01;break;
        }
        HudTrack::stabilize(prior,nullptr);
        prior.textLag=.25f;prior.lagTop=7;prior.lagBase=125;
        HudTrack::stabilize(next,&prior);
        expect(next.camera.position[0]==next.drawn.position[0] && !next.textLag && !next.lagTop &&
               !next.lagBase && next.labels[0].sight.weight==1,"Invalid capture history biased a new HUD");
    }
}
// A crowd of names while the wearer looks around. The camera is reported
// a tick late now and then, the text can trail the picture slightly, and
// a third of the crowd walks. Fixed names must stay still in the world.
// Registration patterns exercise measured draws, individual misses, bursts,
// intermittent outages, and reports alone. The last case has no anchor to
// identify accumulated drift. Its jitter test is deliberately separate.
void trackingSweep(float fps,float delay,int kind,float amp,bool skipped,bool grid){
    struct Actor {float x,y,z,vx,vz;};
    std::vector<Actor> crowd;
    for(int i=0;i<18;++i)crowd.push_back({-14.f+float((i*37)%29),1.6f+.3f*float(i%5),9.f+float((i*53)%31),
        i%3==1?3.f*float(i%2?1:-1):0.f,i%3==1?float(i%4)-1.5f:0.f});
    double total=0,worst=0,steps=0;unsigned count=0,refined=0;
    std::vector<std::array<float,2>> before(crowd.size(),{1.e9f,0});
    HudFrame old;
    const auto camera=[&](float i){
        const float t=i/fps,yaw=amp*.36f*std::sin(5.1f*t),pitch=-.12f+amp*.09f*std::sin(7.3f*t);
        good_render::Camera c{};
        c.front[0]=std::sin(yaw)*std::cos(pitch);c.front[1]=std::sin(pitch);c.front[2]=std::cos(yaw)*std::cos(pitch);
        c.up[0]=-std::sin(yaw)*std::sin(pitch);c.up[1]=std::cos(pitch);c.up[2]=-std::cos(yaw)*std::sin(pitch);
        // The boom swings around the player, who also runs.
        c.position[0]=-7*std::sin(yaw);c.position[1]=3;c.position[2]=-7*std::cos(yaw)+2.f*t;
        return c;
    };
    for(int i=0;i<int(fps*(grid?7:10));++i) {
        HudFrame f;
        f.width=2560;f.height=1440;f.generation=2;f.time=1000+uint64_t(i*1000./fps);f.sequence=i+1;f.capturedSeconds=1+i/double(fps);
        f.lens=Lens::perspective(1.22f,16/9.f);
        if(skipped && i>1 && (i*3)%19<2)continue;
        const bool miss=kind==1?(i*7)%13<2:kind==2?(i%71>=28 && i%71<33):
                        kind==3?i%141>53:kind==4 && i>1;
        const auto drawn=camera(std::max(0.f,i-delay));
        f.camera=camera(float(miss && kind<=3?i-1:i));
        f.viewKnown=!miss;
        std::vector<int> who;
        for(size_t k=0;k<crowd.size();++k) {
            const auto& a=crowd[k];
            const float t=i/fps,p[3]{a.x+a.vx*std::sin(t)-drawn.position[0],a.y-drawn.position[1],a.z+a.vz*std::sin(t)-drawn.position[2]};
            float side[3];for(int j=0;j<3;++j){const int m=(j+1)%3,n=(j+2)%3;side[j]=drawn.up[m]*drawn.front[n]-drawn.up[n]*drawn.front[m];}
            const auto dot=[&](const float* v){return p[0]*v[0]+p[1]*v[1]+p[2]*v[2];};
            const float z=dot(drawn.front),u=(1+dot(side)/(z*f.lens.tanX))*1280,v=(1-dot(drawn.up)/(z*f.lens.tanY))*720;
            if(!(z>1 && u>80 && u<2480 && v>40 && v<1400))continue;
            const unsigned l=unsigned(std::round(u)),b=unsigned(std::round(v)),half=30+unsigned(k);
            WorldCaption q{l-half,b-15,l+half,b,z};
            q.region=500+k;q.kind=WorldCaption::Kind::Text;q.isolated=true;
            f.labels.push_back(q);who.push_back(int(k));
        }
        f.nativeLabels=unsigned(f.labels.size());
        HudTrack::stabilize(f,i?&old:nullptr);
        refined+=f.registered;
        // Where does each fixed name appear to a seat that does not move?
        const float eye[3]{0,3.2f,-7+2.f*i/fps};
        for(size_t n=0;n<who.size();++n) {
            const auto k=size_t(who[n]);const auto& a=crowd[k];
            if(a.vx || a.vz)continue;
            const auto& q=f.labels[n];const auto& c=f.camera;
            const float x=(2*(q.contact.x+q.contact.dx)/f.width-1)*f.lens.tanX*q.metres;
            const float y=(1-2*(q.contact.y+q.contact.dy)/f.height)*f.lens.tanY*q.metres;
            float w[3];
            for(int j=0;j<3;++j){const int m=(j+1)%3,o=(j+2)%3;w[j]=c.position[j]+x*(c.up[m]*c.front[o]-c.up[o]*c.front[m])+y*c.up[j]+q.metres*c.front[j]-eye[j];}
            const float truth[3]{a.x-eye[0],a.y-eye[1],a.z-eye[2]};
            const float du=57.3f*(std::atan2(w[0],w[2])-std::atan2(truth[0],truth[2]));
            const float dv=57.3f*(std::atan2(w[1],std::hypot(w[0],w[2]))-std::atan2(truth[1],std::hypot(truth[0],truth[2])));
            if(i>(grid?fps*1.5f:20)) {
                total+=du*du+dv*dv;worst=std::max<double>(worst,std::hypot(du,dv));
                if(before[k][0]<1.e8f)steps+=std::pow(du-before[k][0],2)+std::pow(dv-before[k][1],2);
                ++count;
            }
            before[k]={du,dv};
        }
        old=std::move(f);
    }
    const double rms=std::sqrt(total/count),step=std::sqrt(steps/count);
    std::printf("Head sweep hz=%.0f lag=%.2f miss=%d amplitude=%.2f skip=%d RMS=%.6f step=%.6f peak=%.6f solved=%u\n",
                fps,delay,kind,amp,int(skipped),rms,step,worst,refined);
    expect(count>0 && std::isfinite(rms) && std::isfinite(step),"No fixed name observations");
    if(kind<3) {
        expect(rms<.10 && step<.055 && worst<.35,"A label jumped during a head sweep");
        if(delay<=.02f)expect(rms<.03 && step<.01,"Names shake with the headset");
    } else expect(step<.10,"Long registration outage made the labels shake");
}
void headShake(){
    fixedNameInCrowd();
    for(int kind:{0,1})for(float delay:{0.f,.25f})trackingSweep(30.f,delay,kind,1.f,false,false);
}
void trackingMatrix(){
    for(float fps:{30.f,42.f,60.f,90.f})for(float lag:{0.f,.02f,.25f,.70f})
        for(int kind=0;kind<5;++kind)for(float amp:{.18f,1.f})for(bool skipped:{false,true})
            trackingSweep(fps,lag,kind,amp,skipped,true);
}
void turning(){
    // Keep one world point fixed while GW2 yaws, pitches, dollies,
    // zooms and rounds every label to whole desktop pixels. Measure
    // residual translation against the continuous analytic projection.
    const float z0=23.6f;
    auto make=[&](int i,float move,const HudFrame* prev,float& u,float& v){
        const float a=i*.094f;
        const float yaw=.58f*std::sin(a),pitch=.32f*std::cos(1.3f*a);
        const float cy=std::cos(yaw),sy=std::sin(yaw),cp=std::cos(pitch),sp=std::sin(pitch);
        HudFrame f;
        f.width=2560;f.height=1440;f.generation=2;f.time=1000+16*i;
        f.lens=Lens::perspective(1.22f+.1f*std::cos(.29f*a),16/9.f);
        auto& c=f.camera;
        c.front[0]=sy*cp;c.front[1]=sp;c.front[2]=cy*cp;
        c.up[0]=-sy*sp;c.up[1]=cp;c.up[2]=-cy*sp;
        c.position[0]=1.65f*std::sin(1.4f*a);c.position[1]=.12f*std::sin(.9f*a);
        c.position[2]=1.8f*std::cos(.75f*a);
        const float x=1.f+move-c.position[0],y=.35f-c.position[1],z=z0-c.position[2];
        const float forward=sy*x+cy*z;
        const float depth=cp*forward+sp*y;
        u=(1+(cy*x-sy*z)/(depth*f.lens.tanX))*f.width*.5f;
        v=(1-(cp*y-sp*forward)/(depth*f.lens.tanY))*f.height*.5f;
        unsigned l=unsigned(std::round(u)),t=unsigned(std::round(v));
        // The title, health and level are independent draws, even
        // when the game changes the width of the foreground fill.
        f.labels={{l-66,t-42,l+66,t-26,depth},{l-48,t-25,l+48,t-9,depth},
                  {l-44,t-7,l+44,t,depth},{l+68,t-42,l+86,t-26,depth},
                  {l-22,t+1,l+22,t+18,depth+1.2f}};
        for(auto& q:f.labels)q.region=100+f.nativeLabels++;
        HudTrack::stabilize(f,prev);
        return f;
    };
    float u,v;
    double raw=0,tracked=0,worst=0;
    HudFrame old;
    for(int i=0;i<240;i++){
        auto f=make(i,0,i?&old:nullptr,u,v);
        const auto& p=f.labels[0].contact;
        for(unsigned n=1;n<4;n++){
            const auto& a=f.labels[n].contact;
            expect(a.x==p.x && a.y==p.y && a.dx==p.dx && a.dy==p.dy &&
                   f.labels[n].metres==f.labels[0].metres,"Native title, level or health split");
        }
        expect(f.labels[4].contact.y!=p.y,"Adjacent actor joined unrelated plate");
        if(i>15){
            raw+=std::pow(p.x-u,2)+std::pow(p.y-v,2);
            const double err=std::hypot(p.x+p.dx-u,p.y+p.dy-v);
            tracked+=err*err;worst=std::max(err,worst);
        }
        old=std::move(f);
    }
    std::printf("Yaw/pitch/translation/zoom, 224 samples. Raw %.4f px RMS, stabilized %.4f px, peak %.4f px.\n",
        std::sqrt(raw/224),std::sqrt(tracked/224),worst);
    expect(tracked<.25*raw && worst<.6,"Camera quantization leaked into the world");
    auto jump=make(240,.5f,&old,u,v);
    auto unchanged=[](const HudFrame& f){
        const auto& a=f.labels[0].contact;
        return a.dx==0 && a.dy==0;
    };
    expect(unchanged(jump),"Moving target dragged a previous contact");
    auto other=old;
    ++other.generation;
    expect(unchanged(make(240,0,&other,u,v)),"Tracking crossed maps");
    other=old;other.time-=150;
    expect(unchanged(make(240,0,&other,u,v)),"Tracking used an expired position");
    other=old;other.labels[0].region=2024;
    expect(unchanged(make(240,0,&other,u,v)),"Replacement plate inherited old contact");
    other=old;other.labels.push_back(other.labels.front());++other.nativeLabels;
    expect(unchanged(make(240,0,&other,u,v)),"Ambiguous contact reused");
    other=old;other.labels.clear();other.nativeLabels=0;
    HudTrack::stabilize(other,&old);
    expect(other.labels.empty(),"Vanished artwork left a ghost");
}

void sourceCadence(){
    // An 80 Hz presentation and the Windows millisecond clock can
    // produce multiple samples on one tick. Health is sometimes shown
    // only while hovered. Both cases occurred on the same stationary row.
    auto row=[](unsigned frame,bool bar){
        HudFrame f;
        f.width=2560;f.height=1440;f.generation=1;
        f.time=2000+16*(frame*3/4);f.sequence=frame+1;
        f.capturedSeconds=27.+frame*.0125;
        f.camera.front[2]=1;f.camera.up[1]=1;
        f.lens={1.25f,.703125f};
        f.labels={{1185,747,1376,763,19}};
        f.labels[0].region=331;
        f.labels[0].contact={1280.5f,763.125f};
        if(bar){
            f.labels.push_back({1228,758,1335,771,19});
            f.labels.back().kind=WorldCaption::Kind::Fill;
        }
        f.nativeLabels=unsigned(f.labels.size());
        return f;
    };
    for(bool initiallyOn:{false,true}){
        auto prior=row(0,initiallyOn);
        HudTrack::stabilize(prior,nullptr);
        const auto fixed=prior.labels[0].contact;
        for(unsigned i=1;i<128;++i){
            auto f=row(i,initiallyOn!=((i/3)%2!=0));
            HudTrack::stabilize(f,&prior);
            for(auto& p:f.labels){
                expect(p.sight.weight>1,"A distinct frame on the same tick reset the label fit");
                expect(std::abs(p.contact.y+p.contact.dy-fixed.y)<.01f &&
                       std::abs(p.contact.x+p.contact.dx-fixed.x)<.01f,"Hover row moved the anchor");
            }
            prior=std::move(f);
        }
        auto repeat=row(127,initiallyOn);
        HudTrack::stabilize(repeat,&prior);
        expect(repeat.labels[0].sight.weight==1,"Duplicate sample counted twice");
        auto backwards=row(128,initiallyOn);
        backwards.sequence=prior.sequence-1;
        HudTrack::stabilize(backwards,&prior);
        expect(backwards.labels[0].sight.weight==1,"An old sequence inherited a newer label");
    }
    // A wider title leads the group until it disappears. The surviving
    // name must carry its own distance to the pivot, including when the
    // health row then hides, returns, and loses some of its fill.
    auto crossing=row(0,true);
    WorldCaption other{1181,765,1380,781,19.001f};
    other.region=588;
    crossing.labels.push_back(other);++crossing.nativeLabels;
    HudTrack::stabilize(crossing,nullptr);
    expect(crossing.labels[0].contact.y==771 && crossing.labels[1].contact.y==771 &&
           crossing.labels[2].contact.y==781,"A second actor passing at almost the same depth stole the name or bar");
    auto titled=row(0,true);
    WorldCaption title{1170,735,1391,751,19};
    title.contact={1280.5f,751.125f};title.region=332;
    titled.labels.push_back(title);++titled.nativeLabels;
    HudTrack::stabilize(titled,nullptr);
    const auto fixed=titled.labels[0].contact;
    for(unsigned i=1;i<=3;++i){
        auto next=row(i*2,i!=2);
        if(i==3)next.labels.back().right-=8;
        HudTrack::stabilize(next,&titled);
        for(const auto& a:next.labels)
            expect(std::abs(a.contact.y+a.contact.dy-fixed.y)<.01f &&
                   std::abs(a.contact.x+a.contact.dx-fixed.x)<.01f,"Changing title lead moved a fixed name or bar");
        titled=std::move(next);
    }
}
// Use a visibility depth calculated at the feet, but a projected point
// at the head. Include flat calibration targets and a moving target.
void verticalOffset(){
    constexpr float distance=22.f;
    for(float height:{0.f,1.4f,3.7f,6.f}){
        HudFrame prev{};
        double raw=0,tracked=0;
        unsigned samples=0;
        float worst=0;
        for(unsigned i=0;i<400;++i){
            HudFrame f;
            f.width=2560;f.height=1440;f.generation=61;f.time=1000+i*17;
            f.lens={1.24f,.6975f};
            auto& c=f.camera;
            const float t=i*.067f,angle=-.20f+.19f*std::sin(t);
            const float sy=std::sin(angle),cy=std::cos(angle);
            c.front[1]=sy;c.front[2]=cy;c.up[1]=cy;c.up[2]=-sy;
            c.position[0]=4*std::sin(t*.61f);c.position[1]=4;
            const float y=height-4;
            const float actual=distance*cy+y*sy,body=actual-sy*height;
            const float u=(1-c.position[0]/actual/f.lens.tanX)*1280;
            const float v=(1-(y*cy-distance*sy)/actual/f.lens.tanY)*720;
            const unsigned l=unsigned(std::round(u)),b=unsigned(std::round(v));
            f.labels={{l-48,b-24,l+48,b-8,body},{l-52,b-9,l+52,b,body}};
            f.nativeLabels=2;
            f.labels[0].region=1+i/50;
            f.labels[1].kind=WorldCaption::Kind::Fill;
            HudTrack::stabilize(f,i?&prev:nullptr);
            const auto& a=f.labels[0];
            expect(f.labels[1].metres==a.metres && f.labels[1].contact.x==a.contact.x,
                   "Elevation adjustment broke bar alignment");
            if(i>=150){
                raw+=(body-actual)*(body-actual);
                tracked+=(a.metres-actual)*(a.metres-actual);
                worst=std::max(worst,std::abs(a.metres-actual));
                ++samples;
            }
            prev=std::move(f);
        }
        std::printf("Body offset %.1f m: depth RMS %.4f -> %.4f m, peak %.4f m.\n",
                    height,std::sqrt(raw/samples),std::sqrt(tracked/samples),worst);
        expect(height ? tracked<raw*.055 && worst<.24f : worst<.003f,
               "Elevation calibration diverged or moved a flat reference");
        auto lost=prev;
        ++lost.generation;lost.time+=17;
        HudTrack::stabilize(lost,&prev);
        expect(!lost.labels[0].sight.goal,"Reused elevation on a new map");
        auto moved=prev;
        moved.time+=17;
        for(auto& q:moved.labels)q.contact.x+=100;
        HudTrack::stabilize(moved,&prev);
        expect(!moved.labels.front().sight.goal && !moved.labels.front().contact.dx,
               "New actor inherited a distant label");
    }
}

// Acquire range while pitching, then move sideways past a stationary
// subject. Seen from the original eye, a correction along the original
// ray may change depth, but must never sweep the name sideways.
void acquireAndOrbit(){
    constexpr float z=24.f,height=3.f;
    HudFrame prev;
    double before=0,after=0;
    for(unsigned i=0;i<12;++i){
        HudFrame f;
        f.width=2560;f.height=1440;f.generation=27;f.time=1000+20*i;
        f.lens={1.25f,.703125f};
        auto& c=f.camera;
        const float angle=i==0?-.42f:-.33f;
        const float sy=std::sin(angle),cy=std::cos(angle);
        c.front[1]=sy;c.front[2]=cy;c.up[1]=cy;c.up[2]=-sy;
        c.position[0]=i>1?1.4f*(i-1):0.f;
        c.position[1]=7;
        const float x=i==11?1.25f:0.f;
        const float forward=z*cy+(height-7)*sy;
        const float depth=forward-sy*height;
        const float u=1280*(1+(x-c.position[0])/(forward*f.lens.tanX));
        const float v=720*(1-((height-7)*cy-z*sy)/(forward*f.lens.tanY));
        const unsigned l=unsigned(std::round(u)),b=unsigned(std::round(v));
        f.labels={{l-48,b-24,l+48,b-8,depth},{l-52,b-9,l+52,b,depth}};
        f.nativeLabels=2;f.labels[0].region=64;f.labels[1].kind=WorldCaption::Kind::Fill;
        HudTrack::stabilize(f,i?&prev:nullptr);
        const auto& a=f.labels[0];
        auto residual=[&](float screen,float range){
            return c.position[0]+(screen/1280-1)*range*f.lens.tanX-x;
        };
        const float raw=residual(a.contact.x,depth),fixed=residual(a.contact.x+a.contact.dx,a.metres);
        if(i==11){
            expect(!a.sight.goal && !a.contact.dx && std::abs(fixed-raw)<.0001f,
                   "Previous position carried into an independently moving actor");
        } else {
            before+=raw*raw;after+=fixed*fixed;
            expect(f.labels[1].contact.dx==a.contact.dx && f.labels[1].contact.dy==a.contact.dy &&
                   f.labels[1].metres==a.metres,"Fill detached during orbit");
        }
        prev=std::move(f);
    }
    std::printf("New contact, lateral RMS %.4f -> %.4f m.\n",std::sqrt(before/11),std::sqrt(after/11));
    expect(after<before*.08,"Depth correction turned with the camera");
}

// The same controller must reject uncorrelated source noise without
// making a label chase a moving character. Use a distinct orbit pivot
// and a world-fixed observation plane. Reuse no desktop pose as the eye.
void movingContact(){
    for(int dt:{16,40,80})for(int vel:{0,1,2,3}){
        HudFrame prev;
        float rms=0,peak=0;
        int n=0;
        for(int i=0;i<250;++i){
            HudFrame f;
            f.width=2560;f.height=1440;f.generation=55;f.time=1000+i*dt;
            f.lens={1.25f,.703125f};
            const float t=.001f*dt*i;
            const float yaw=vel==3 ? 0:.39f*std::sin(3.92f*t);
            const float pitch=vel==3 ? -.26f:-.24f+.18f*std::cos(3.34f*t);
            const float cy=std::cos(yaw),sy=std::sin(yaw),cp=std::cos(pitch),sp=std::sin(pitch);
            auto& c=f.camera;
            c.front[0]=sy*cp;c.front[1]=sp;c.front[2]=cy*cp;
            c.up[0]=-sy*sp;c.up[1]=cp;c.up[2]=-cy*sp;
            c.position[0]=-15.f*sy*cp;c.position[1]=6.f-15.f*sp;c.position[2]=-15.f*cy*cp;
            constexpr float height=3.2f;
            const float move=vel==2?4.f*std::sin(1.8f*t):(vel==1 || vel==3?1.4f*std::sin(.9f*t):0.f);
            const float x=1.5f+move-c.position[0],y=height-c.position[1],z=9.f-c.position[2];
            const float forward=sy*x+cy*z;
            const float range=cp*forward+sp*y;
            const float depth=range-sp*(vel==3?0:height);
            const float u=(1+(cy*x-sy*z)/(range*f.lens.tanX))*1280;
            const float v=(1-(cp*y-sp*forward)/(range*f.lens.tanY))*720;
            const float dx=vel?0.f:2.7f*std::sin(i*1.7f),dy=vel?0.f:2.8f*std::cos(i*2.5f);
            const unsigned l=unsigned(std::round(u+dx)),b=unsigned(std::round(v+dy));
            f.labels={{l-48,b-24,l+48,b-8,depth},{l-52,b-9,l+52,b,depth}};
            f.nativeLabels=2;f.labels[0].region=64;f.labels[1].kind=WorldCaption::Kind::Fill;
            HudTrack::stabilize(f,i?&prev:nullptr);
            const auto& a=f.labels[0];
            const float px=(a.contact.x+a.contact.dx-1280)/1024,py=(720-a.contact.y-a.contact.dy)/1024;
            float X=c.position[0]+(sy*cp+px*cy-py*sy*sp)*a.metres;
            float Y=c.position[1]+(sp+py*cp)*a.metres;
            float errX=(X-1.5f-move)*1024/24,errY=(Y-height)*1024/24;
            if(i*dt>2200){
                const float at=std::hypot(errX,errY);++n;
                rms+=at*at;peak=std::max(peak,at);
            }
            prev=std::move(f);
        }
        std::printf("Contact %d ms, path %d, RMS %.3f px, peak %.3f.\n",dt,vel,std::sqrt(rms/n),peak);
        expect(peak<2 && rms<.49f*n,"Camera noise passed through or label dragged behind a moving target");
    }
}

// Match the native unit-square sprite layout instead of substituting a
// resized text quad. The animation origin is independent of the quad.
HudQuadData sprite(Part part,int x,int y,int w,int h,int originX,int originY,float z){
    auto q=rangeQuad(originX,originY-1,originX+1,originY,z,.9f);
    for(unsigned i=0;i<4;++i){
        q.vertex[i][0]=float(i&1); q.vertex[i][1]=float(i>>1);
        q.vertex[i][6]=float(i&1); q.vertex[i][7]=1-float(i>>1);
    }
    q.vs[16]=.9f*w;q.vs[19]=.9f*(x-originX);
    q.vs[21]=.9f*h;q.vs[23]=.9f*(originY-y-h);q.vs[31]=1;
    q.vs[32]=1;q.vs[37]=1;
    if(part==Part::Fill){
        q.ps[22]=q.ps[21];q.ps[21]=q.ps[20];q.ps[20]=.625f;
    } else if(part==Part::Digit){
        q.vs[32]=.140625f;q.vs[35]=.0546875f;q.vs[37]=.25f;q.vs[39]=.5f;
    }
    return q;
}

struct PlateDraws {
    ID3D11Device* d;
    ID3D11DeviceContext* c;
    void send(Part part,const HudQuadData& q,bool compass=false,bool badge=false,
              UINT inkWidth=256,UINT inkHeight=256){
        const unsigned stride=part==Part::Text?32:part==Part::Fill?80:56;
        const bool combat=part==Part::Digit || part==Part::Accent;
        auto buffer=[&](UINT n,UINT bind,const void* data){
            ComPtr<ID3D11Buffer> result;
            D3D11_BUFFER_DESC desc{};desc.ByteWidth=n;desc.BindFlags=bind;
            D3D11_SUBRESOURCE_DATA initial{data,0,0};
            check(d->CreateBuffer(&desc,&initial,&result),"Plate buffer");
            return result;
        };
        auto image=[&](DXGI_FORMAT format,UINT w,UINT h){
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=w;desc.Height=h;desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
            desc.Format=format;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            ComPtr<ID3D11Texture2D> texture;
            ComPtr<ID3D11ShaderResourceView> view;
            const bool known=format==DXGI_FORMAT_B4G4R4A4_UNORM && q.ps[0]==1;
            std::vector<uint16_t> pixels;
            if(known)pixels.assign(size_t(w)*h,0x8f30);
            D3D11_SUBRESOURCE_DATA data{pixels.data(),2*w,0};
            check(d->CreateTexture2D(&desc,known?&data:nullptr,&texture),"Plate page");
            check(d->CreateShaderResourceView(texture.Get(),nullptr,&view),"Plate page view");
            return view;
        };
        float vertex[80]{},transform[60]{};
        for(unsigned i=0;i<4;++i)std::copy_n(q.vertex[i],8,vertex+stride/4*i);
        std::copy_n(q.vs,44,transform);
        auto vb=buffer(4*stride,D3D11_BIND_VERTEX_BUFFER,vertex);
        auto vs=buffer(compass?240:stride==80?208:176,D3D11_BIND_CONSTANT_BUFFER,transform);
        auto ps=buffer(compass?64:combat?48:96,D3D11_BIND_CONSTANT_BUFFER,q.ps);
        auto ink=image(part==Part::Text || badge?DXGI_FORMAT_B4G4R4A4_UNORM:
                       (part==Part::Digit || compass)?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_BC3_UNORM,
                       inkWidth,inkHeight);
        auto mask=image(compass?DXGI_FORMAT_BC3_UNORM:DXGI_FORMAT_BC1_UNORM,256,256);
        ID3D11ShaderResourceView* pages[]{ink.Get(),stride==80?mask.Get():nullptr,compass?mask.Get():nullptr};
        c->PSSetShaderResources(0,3,pages);
        const UINT offset=0;
        c->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->VSSetConstantBuffers(0,1,vs.GetAddressOf());
        c->PSSetConstantBuffers(0,1,ps.GetAddressOf());
        HudQuads::observe(c,0,0);
        ComPtr<ID3D11ShaderResourceView> checkPage;
        ComPtr<ID3D11Buffer> checkVS;
        c->PSGetShaderResources(0,1,&checkPage);
        c->VSGetConstantBuffers(0,1,&checkVS);
        expect(checkPage.Get()==ink.Get() && checkVS.Get()==vs.Get(),"Lost a game binding");
    }
};
void spriteChecks(){
    auto fill=sprite(Part::Fill,429,204,104,12,435,214,14);
    WorldCaption q{};
    expect(fill.decode(960,540,1000,q,Part::Fill) && q.left==429 && q.right==533 &&
        q.top==204 && q.bottom==216 && std::abs(q.metres-14)<.001f,"Bar range or padded geometry");
    fill.ps[20]=.001f;
    expect(!fill.decode(960,540,1000,q,Part::Fill),"Backing revived a depleted fill");
    fill.ps[20]=1.1f;
    expect(!fill.decode(960,540,1000,q,Part::Fill),"Impossible health fraction accepted");
    auto hit=sprite(Part::Digit,482,202,14,25,420,240,0);
    expect(hit.decode(960,540,1000,q,Part::Digit) && q.left==482 && q.right==496 &&
           q.contact.x==420 && q.contact.y==240 && !q.metres,"Lost combat origin");
    hit.vs[35]=.5f;
    expect(!hit.decode(960,540,1000,q,Part::Digit),"Arbitrary HUD icon treated as damage");
    hit.vs[35]=.0546875f;hit.vs[20]=.03f;
    expect(!hit.decode(960,540,1000,q,Part::Digit),"Skewed widget treated as damage");
}

struct RangeDraws {
    ID3D11DeviceContext* c;
    ComPtr<ID3D11Buffer> vb,vs,ps;
    RangeDraws(ID3D11Device* d,ID3D11DeviceContext* ctx):c(ctx){
        auto allocate=[&](UINT size,UINT bind,ComPtr<ID3D11Buffer>& dst){
            D3D11_BUFFER_DESC b{};b.ByteWidth=size;b.BindFlags=bind;
            check(d->CreateBuffer(&b,nullptr,&dst),"Create label draw buffers");
        };
        allocate(192,D3D11_BIND_VERTEX_BUFFER,vb);
        allocate(176,D3D11_BIND_CONSTANT_BUFFER,vs);
        allocate(96,D3D11_BIND_CONSTANT_BUFFER,ps);
        const UINT stride=32,offset=32;
        c->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->PSSetConstantBuffers(0,1,ps.GetAddressOf());
        c->VSSetConstantBuffers(0,1,vs.GetAddressOf());
    }
    void send(const HudQuadData& q,bool contiguous=false){
        D3D11_BOX box{64,0,0,192,1,1};
        c->UpdateSubresource(vb.Get(),0,&box,q.vertex,0,0);
        c->UpdateSubresource(vs.Get(),0,nullptr,q.vs,0,0);
        c->UpdateSubresource(ps.Get(),0,nullptr,q.ps,0,0);
        if(!contiguous){
            HudQuads::observe(c,0,INT_MAX);
            HudQuads::observe(c,0,-1);
            HudQuads::observe(c,3,1);
            HudQuads::observe(c,0,2);
        }
        HudQuads::observe(c,0,1);
    }
};

// Exhaust the readback precisely on the widest supported sprite and
// then submit more draws. No overwrite or change in game bindings is
// permitted, including with a large, invalid base vertex.
void fullPass(ID3D11Device* d,ID3D11DeviceContext* c){
    HudQuads capture;
    HudQuadBatch batch;
    auto edge=[](void*,ID3D11DeviceContext*,bool,bool) noexcept {return true;};
    capture.begin(c,nullptr,edge);
    {
        // Start with a bound glyph page, then reuse that resource for
        // a run of suballocated vertex buffers like the game does.
        PlateDraws{d,c}.send(Part::Text,rangeQuad(31,140,131,161,18,.9f));
        RangeDraws draws(d,c);
        for(unsigned i=1;i<HudQuadBatch::limit-1;i++)
            draws.send(rangeQuad(48,120,108,140,27,.9f),true);
        PlateDraws{d,c}.send(Part::Fill,sprite(Part::Fill,428,208,104,12,434,218,14));
        HudQuads::observe(c,0,INT_MAX);
        HudQuads::observe(c,0,0);
        HudQuads::boundary(c);
    }
    capture.transfer(c,1000,batch);
    expect(batch.count==HudQuadBatch::limit && batch.isolated==batch.count,
           "Full native batch lost its boundary");
    expect(batch.over==1 && !batch.late,"Wrong count of draws beyond the limit");
    c->Flush();
    std::vector<WorldCaption> labels;
    for(unsigned n=0;n<400 && !batch.decode(c,960,540,labels);++n)Sleep(1);
    expect(labels.size()==HudQuadBatch::limit && labels[0].left==31 && labels[1].left==48 &&
           labels.back().kind==Part::Fill && labels.back().left==428 &&
           std::abs(labels.back().metres-14)<.001f,"Last sprite overwrote a readback");
    expect(d->GetDeviceRemovedReason()==S_OK,"Device lost while filling the label batch");
    c->ClearState();
}

constexpr unsigned W=896,H=896;
struct Color {
    double x{},y{};
    unsigned count{};
    void add(unsigned u,unsigned v) {x+=u+.5;y+=v+.5;++count;}
    float cx() const {return float(x/count);}
    float cy() const {return float(y/count);}
};
struct Result {
    Color skill,nearName,farName;
    unsigned center{};
};
struct Fixture {
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> c;
    ComPtr<ID3D11Texture2D> dst,read;
    ComPtr<ID3D11RenderTargetView> rt;
    HudDraw draw;
    Settings settings{};
    Sample sample;
    std::shared_ptr<HudFrame> f;
    bool open(bool warp) {
        if(!test::create(warp,nullptr,0,&d,&c) || (!warp&&!test::hardware(d.Get())))return false;
        D3D11_TEXTURE2D_DESC desc{};
        desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Width=W;desc.Height=H;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        check(d->CreateTexture2D(&desc,nullptr,&dst),"Eye texture");
        check(d->CreateRenderTargetView(dst.Get(),nullptr,&rt),"Eye target");
        desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(d->CreateTexture2D(&desc,nullptr,&read),"Eye readback");
        desc.Width=960;desc.Height=540;
        desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;desc.CPUAccessFlags=0;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        std::vector<unsigned> art(desc.Width*desc.Height);
        auto fill=[&](unsigned l,unsigned t,unsigned r,unsigned b,unsigned rgba){
            for(unsigned y=t;y<b;y++)
                std::fill(art.data()+y*desc.Width+l,art.data()+y*desc.Width+r,rgba);
        };
        fill(387,490,573,524,0xff0000ffu); // red skill bar
        fill(408,224,462,238,0xff00ff00u); // green name
        fill(488,242,556,256,0xffff0000u); // blue name
        D3D11_SUBRESOURCE_DATA initial{art.data(),4*desc.Width,0};
        ComPtr<ID3D11Texture2D> isolated;
        check(d->CreateTexture2D(&desc,&initial,&isolated),"Artwork");
        check(d->CreateShaderResourceView(isolated.Get(),nullptr,&sample.hudColor),"Interface texture");
        f=std::make_shared<HudFrame>();
        f->width=sample.info.width=desc.Width;f->height=sample.info.height=desc.Height;
        f->time=1200;f->sequence=1;f->generation=sample.info.generation=7;
        f->lens={1,.5625f};f->camera.up[1]=1;f->camera.front[2]=1;
        f->skills=SkillArea::fallback(f->width,f->height);
        f->labels={{405,221,466,241,2.25f},{485,239,559,259,12.f}};
        f->coverage.resize(240*135);
        f->coverage[125*240+120]=16;
        f->coverage[58*240+110]=0x80;
        sample.info.cameraOnly=true;sample.hud=f;
        return true;
    }
    Result eye(Eye desk,Eye world,const good_render::Camera& anchor,const HudDraw::Pair& pair,bool show=true,float ipd=0) {
        const float black[4]{0,0,0,1};
        c->ClearRenderTargetView(rt.Get(),black);
        expect(draw.draw(c.Get(),rt.Get(),W,H,desk,world,anchor,pair,ipd)==show,"Unexpected HUD submission");
        return imageResult();
    }
    Result imageResult(){
        c->CopyResource(read.Get(),dst.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        check(c->Map(read.Get(),0,D3D11_MAP_READ,0,&m),"Read eye");
        Result r{};
        for(unsigned y=0;y<H;y++){
            auto row=static_cast<const unsigned char*>(m.pData)+m.RowPitch*y;
            for(unsigned x=0;x<W;x++){
                auto p=row+4*x;
                if(p[0]>128)r.skill.add(x,y);
                if(p[1]>128)r.nearName.add(x,y);
                if(p[2]>128)r.farName.add(x,y);
                if(x==W/2 && y==H/2)r.center=p[0]+p[1]+p[2];
            }
        }
        c->Unmap(read.Get(),0);
        return r;
    }
    // Render the very same client texel as the HUD, inventory, popup and
    // dialog in successive full atlas frames. A centroid from each real eye
    // distinguishes physical relief from a larger or brighter mono mark.
    void windowRelief() {
        constexpr unsigned page=540,rows=192;
        constexpr float focal=1280.f;
        enum class Lift {None,Popup,Early,Late,Away,Globe,Marker,Tab,Item};
        struct Case {const char* name; Lift lift; bool lateInk; float scale;};
        const Case views[]={
            {"HUD",Lift::None,false,1}, {"inventory",Lift::None,true,1},
            {"popup",Lift::Popup,true,.970f}, {"HUD behind popup",Lift::Popup,false,1},
            {"other window",Lift::Away,true,1},
            {"primary dialog",Lift::Early,false,.955f}, {"window above primary",Lift::Early,true,1},
            {"late dialog",Lift::Late,true,.955f}, {"HUD under dimmer",Lift::Late,false,1},
            {"health",Lift::Globe,false,.972f}, {"symbol",Lift::Marker,false,.980f},
            {"tab",Lift::Tab,true,.975f}, {"slot",Lift::Item,true,.978f},
            {"inventory again",Lift::None,true,1}
        };
        HudDraw panels;
        uint64_t serial=0;
        using Stereo=std::array<std::vector<UINT>,2>;
        auto render=[&](const Case& v,float curve,bool lift,float ipd,float scale,unsigned gain) {
            auto frame=std::make_shared<HudFrame>();
            frame->width=960;frame->height=frame->extraRows=page;
            frame->lowerWindow=frame->separateWindows=true;
            frame->window={0,0,960,page};
            frame->sequence=++serial;frame->time=1200+serial;frame->generation=7;
            frame->camera.up[1]=1;frame->camera.front[2]=1;frame->lens={1,.5625f};
            frame->modal=v.lift==Lift::Early || v.lift==Lift::Late;
            if(lift) {
                if(v.lift>=Lift::Globe){
                    auto kind=HudDetail::Kind(unsigned(v.lift)-unsigned(Lift::Globe));
                    expect(frame->detail.add(960,page,kind,480,270,31,31),"Lost control");
                    expect(std::abs(frame->contactScale(.5f,.5f)-v.scale)<.0001f &&
                           frame->contactScale(.35f,.5f)==1,"Control and ray depth differ");
                }
                if(v.lift==Lift::Popup)frame->relief.popup(420,210,540,330);
                if(v.lift==Lift::Away)frame->relief.popup(20,24,240,170);
                if(frame->modal)frame->relief.modal(420,210,540,330,v.lift==Lift::Late);
            }
            // Mark boundaries lie >=54 desktop pixels inside the chosen box.
            // Green on the HUD and blue in the window are >=46 pixels outside.
            std::vector<UINT> art(frame->width*frame->rows());
            if(frame->modal) {
                const auto top=v.lift==Lift::Late?page:0u;
                fill(art,0,top,960,top+page,0x80000000u);
            }
            fill(art,586,264,598,276,0xff00ff00u);
            fill(art,362,page+264,374,page+276,0xffff0000u);
            const unsigned at=v.lateInk?page:0;
            fill(art,474,at+264,486,at+276,0xff0000ffu);
            D3D11_TEXTURE2D_DESC td{};
            td.Width=frame->width;td.Height=frame->rows();td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
            td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;td.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA src{art.data(),td.Width*4,0};
            ComPtr<ID3D11Texture2D> texture;
            check(d->CreateTexture2D(&td,&src,&texture),"Window relief atlas");
            Sample data{};
            data.hud=frame;data.info.generation=frame->generation;data.info.cameraOnly=true;
            data.info.width=frame->width;data.info.height=page;data.info.capturedMs=frame->time;
            check(d->CreateShaderResourceView(texture.Get(),nullptr,&data.hudColor),"Window relief view");
            Settings opt{};
            opt.gameHud=true;opt.worldLabels=false;opt.worldScale=scale;opt.hudSize=100;
            opt.hudCurve=curve;opt.skillDrop=P::defaultArc/P::rad;
            opt.hudLift=opt.hudForward=opt.hudBulge=0;
            auto pair=panels.prepare(c.Get(),data,opt,frame->time+1);
            expect(pair.image && pair.hud && !pair.displayOnly && std::abs(pair.panel.sine)<1.e-5f,
                   "Unusable or tilted relief fixture");
            auto eyeAt=[&](float x) {
                auto e=pose(x/scale);
                e.right=.5f*W/focal;e.left=-e.right;e.up=.5f*rows/focal;e.down=-e.up;
                return e;
            };
            const Eye desk[2]={eyeAt(-ipd*.5f),eyeAt(ipd*.5f)};
            const WorldStereo world(desk[0],desk[1],gain);
            Stereo pictures;
            for(unsigned side=0;side<2;++side) {
                constexpr float grey[4]{.04f,.04f,.04f,1};
                c->ClearRenderTargetView(rt.Get(),grey);
                expect(panels.draw(c.Get(),rt.Get(),W,rows,desk[side],world.eyes[side],frame->camera,
                                  pair,world.offset(side).scene),"Window relief submission");
                const D3D11_BOX box{0,0,0,W,rows,1};
                c->CopySubresourceRegion(read.Get(),0,0,0,0,dst.Get(),0,&box);
                auto& pixels=pictures[side];pixels.resize(W*rows);
                D3D11_MAPPED_SUBRESOURCE map{};
                check(c->Map(read.Get(),0,D3D11_MAP_READ,0,&map),"Read relief eye");
                for(unsigned y=0;y<rows;++y)
                    std::memcpy(pixels.data()+y*W,static_cast<const char*>(map.pData)+y*map.RowPitch,4*W);
                c->Unmap(read.Get(),0);
            }
            return pictures;
        };
        auto measure=[&](const Case& v,float curve,float ipd,const Stereo& pixels) {
            double x[2][3]{};
            for(unsigned side=0;side<2;++side) {
                double weight[3]{},vertical[3]{};
                int peak[3]{};
                // .04 linear grey in the eye is ~56 sRGB, ~39 behind
                // half-alpha primary black or ~23 behind a display-space dimmer.
                const int background=v.lift==Lift::Early?39:v.lift==Lift::Late?23:56;
                for(unsigned y=0;y<rows;++y)for(unsigned i=0;i<W;++i) {
                    const auto rgba=pixels[side][W*y+i];
                    const int rgb[3]{int(rgba&255),int((rgba>>8)&255),int((rgba>>16)&255)};
                    for(unsigned k=0;k<3;++k) {
                        if(y==5 || y==rows-6)
                            expect(std::abs(rgb[k]-background)<=3,"Gap or repeated dimmer");
                        const int a=std::max(0,rgb[k]-std::max(rgb[(k+1)%3],rgb[(k+2)%3]));
                        peak[k]=std::max(peak[k],a);
                        weight[k]+=a;x[side][k]+=a*(i+.5);vertical[k]+=a*(y+.5);
                    }
                }
                for(unsigned k=0;k<3;++k) {
                    const bool dim=v.lift==Lift::Late && (k==1 || (!k && !v.lateInk));
                    expect(weight[k]>90000 && std::abs(peak[k]-(dim?127:255))<=3,"Wrong ink or dimmer layer");
                    x[side][k]/=weight[k];
                    expect(std::abs(vertical[k]/weight[k]-.5*rows)<.25,"Window moved vertically");
                }
            }
            // No yaw or tilt. The marks have known physical ranges.
            // Check both signs, both magnitudes, and both untouched neighbours.
            const auto panel=P::fit(960.f/page,100,P::defaultArc/P::rad,curve);
            const auto outside=panel.placed(592.f/960,.5f).z;
            const double observed=x[0][0]-x[1][0],target=focal*ipd/(2.2*v.scale);
            std::printf("Window %s curve %.0f IPD %.1f mm, measured %.3f expected %.3f px.\n",
                        v.name,curve,1000*ipd,observed,target);
            expect(std::abs(x[0][0]-.5*W-.5*target)<.13 && std::abs(x[1][0]-.5*W+.5*target)<.13 &&
                   std::abs(observed-target)<.20,"Wrong physical window depth or shared eye shift");
            expect(x[0][1]>.75*W && x[0][2]<.25*W,"Lost off-centre reference marks");
            for(unsigned k:{1u,2u})
                expect(std::abs(x[0][k]-x[1][k]-focal*ipd/outside)<.20,"Window relief moved a neighbour");
        };
        for(float curve:{0.f,100.f}) {
            Stereo inventory;
            for(const auto& v:views) {
                const auto both=render(v,curve,true,.064f,1,100);
                measure(v,curve,.064f,both);
                if(v.lift==Lift::None && v.lateInk) {
                    if(inventory[0].empty())inventory=both;
                    else expect(inventory==both,"Closing a dialog left stale window relief");
                }
                if(v.scale==1)continue;
                const auto mono=render(v,curve,true,0,1,100);
                expect(mono[0]==mono[1] && mono==render(v,curve,false,0,1,100),
                       "Zero IPD changed the original HUD image");
                expect(both==render(v,curve,true,.064f,1,120),"World stereo gain changed menu depth");
                expect(both==render(v,curve,true,.064f,2,100),"World scale changed physical relief");
                measure(v,curve,.056f,render(v,curve,true,.056f,1,100));
            }
        }
    }
    // A crop looking at each control, using the measured Frame focal
    // lengths. Keep the real 1440p source positions and subpixel sampling.
    // Compare to the exact same page with the detail field disconnected.
    void controlOptics() {
        using D=HudDetail;
        constexpr unsigned w=2560,h=1440;
        struct Mark {D::Kind kind;const char* name;unsigned x,y,r;};
        const Mark marks[]={{D::Globe,"globe",1280,1364,55},{D::Marker,"compass",2330,1274,14},
                            {D::Tab,"tab",474,382,22},{D::Item,"slot",1346,884,21}};
        std::vector<UINT> pixels(w*h*2);
        for(const auto& m:marks){
            const auto top=m.y+(m.kind>=D::Tab?h:0);
            for(int y=-8;y<8;++y)for(int x=-8;x<8;++x){
                const float square=(x+.5f)*(x+.5f)+(y+.5f)*(y+.5f);
                const auto k=unsigned(255.f*std::exp(-square/14.f)+.5f);
                pixels[size_t(top+y)*w+m.x+x]=k*0x01010101u;
            }
        }
        D3D11_TEXTURE2D_DESC desc{};desc.Width=w;desc.Height=h*2;
        desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA raw{pixels.data(),w*4,0};
        ComPtr<ID3D11Texture2D> image;
        Sample data{};
        check(d->CreateTexture2D(&desc,&raw,&image),"Control atlas");
        check(d->CreateShaderResourceView(image.Get(),nullptr,&data.hudColor),"Control source");
        data.info.generation=9;data.info.width=w;data.info.height=h;
        data.info.lens={1,.5625f};data.info.camera.up[1]=data.info.camera.front[2]=1;
        data.world=data.color=data.depth=data.hudColor;
        Settings opt{};opt.gameHud=opt.hud=true;opt.worldScale=2.f;
        opt.hudSize=92;opt.hudForward=.16f;opt.hudCurve=61;opt.skillDrop=44.8f;
        opt.depthLayout.curve=70;opt.depthLayout.stereoDepth=120;opt.depthLayout.worldLabels=true;
        auto lens=[&](unsigned i){
            const auto& l=audit::frameLenses[i];
            Eye e=pose(l.x/opt.worldScale);
            e.left=l.left;e.right=l.right;e.down=l.down;e.up=l.up;
            return e;
        };
        Theater theater;
        expect(theater.fit(lens(0),lens(1),opt.worldScale,float(w)/h,opt.depthLayout),"Control theater");
        HudDraw panels;
        unsigned stamp=0;
        for(bool seated:{false,true})for(unsigned res:{1821u,3036u}){
            float flat[D::Kinds]{};
            data.info.cameraOnly=!seated;
            for(bool lifted:{false,true}){
                auto f=std::make_shared<HudFrame>();
                f->width=w;f->height=f->extraRows=h;f->generation=data.info.generation;
                f->window={0,0,w,h};f->lowerWindow=f->separateWindows=true;
                f->time=data.info.capturedMs=1400+(++stamp);f->sequence=stamp;
                f->camera=data.info.camera;f->lens=data.info.lens;
                if(lifted)for(const auto& m:marks)
                    expect(f->detail.add(w,h,m.kind,float(m.x),float(m.y),float(m.r),float(m.r)),"Control field");
                data.hud=f;
                auto pair=panels.prepare(c.Get(),data,opt,f->time+1,seated?&theater:nullptr);
                expect(pair.image && pair.hud,"Controls not submitted");
                for(const auto& m:marks){
                    const float u=float(m.x)/w,v=float(m.y)/h;
                    auto a=pair.panel.placed(u,v);
                    const float range=std::hypot(a.x,a.y,a.z);
                    const float ratio=f->contactScale(u,v,&pair.panel);
                    float disparity=0,ideal=0;
                    for(unsigned side=0;side<2;++side){
                        const auto& l=audit::frameLenses[side];
                        const float focal=res/(l.right-l.left),fy=res/(l.up-l.down);
                        auto e=pose(0,-std::atan2(a.x,a.z)/P::rad,std::atan2(a.y,std::hypot(a.x,a.z))/P::rad);
                        const auto offset=Theater::rotate(e.orientation,{l.x/(seated?1.f:opt.worldScale),0,0});
                        e.position[0]=offset.x;e.position[1]=offset.y;e.position[2]=offset.z;
                        // Small crop around the fixation, unchanged pixel density.
                        e.right=.5f*W/focal;e.left=-e.right;
                        e.up=.5f*H/fy;e.down=-e.up;
                        constexpr float black[4]{};
                        c->ClearRenderTargetView(rt.Get(),black);
                        expect(panels.draw(c.Get(),rt.Get(),W,H,e,e,f->camera,pair),"Control eye");
                        const D3D11_BOX crop{W/2-48,H/2-24,0,W/2+48,H/2+24,1};
                        c->CopySubresourceRegion(read.Get(),0,0,0,0,dst.Get(),0,&crop);
                        D3D11_MAPPED_SUBRESOURCE mm{};
                        check(c->Map(read.Get(),0,D3D11_MAP_READ,0,&mm),"Control readback");
                        double sum=0,total=0;
                        for(int y=0;y<48;++y){
                            auto row=static_cast<const unsigned char*>(mm.pData)+y*mm.RowPitch;
                            for(int x=0;x<96;++x){
                                const double k=double(row[4*x]);
                                total+=k;sum+=k*(x+.5-48);
                            }
                        }
                        c->Unmap(read.Get(),0);
                        expect(total>200,"Control outside eye crop");
                        disparity+=(side?-1.f:1.f)*float(sum/total);
                        ideal+=(side?1.f:-1.f)*l.x*focal/(range*ratio);
                    }
                    if(!lifted)flat[m.kind]=disparity;
                    else {
                        std::printf("Controls %s %u %s. Stereo gain %.3f px. Range gain %.2f mm. Contact error %.3f px.\n",
                            seated?"theater":"world",res,m.name,disparity-flat[m.kind],1000*range*(1-ratio),disparity-ideal);
                        // One pixel threshold would reject mild relief. These lower
                        // bounds reject all four weak G43 world-space accents while
                        // scaling with sampling density, including the 60% profile.
                        constexpr float minimum[D::Kinds]{.39f,.15f,.30f,.30f};
                        expect(disparity>flat[m.kind]+minimum[m.kind]*res/1821.f && std::abs(disparity-ideal)<.18f,
                               "Insufficient stereo or ray misses control");
                    }
                }
            }
        }
    }
    void theaterNames() {
        // Project identical marks through the world shader and the label
        // shader independently. A flat duplicate or a second application
        // of the eye offset pulls the two centroids apart.
        Project project;
        project.init(d.Get());
        Sample data=sample;
        data.info.cameraOnly=false;data.info.lens=f->lens;data.info.camera=f->camera;data.info.zFar=32;
        data.color=data.world=data.hudColor;
        std::vector<float> z(960*540);
        for(unsigned y=0;y<540;++y)for(unsigned x=0;x<960;++x)
            z[y*960+x]=(x<476?2.25f:12.f)/data.info.zFar;
        D3D11_TEXTURE2D_DESC desc{};
        desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Width=960;desc.Height=540;desc.Format=DXGI_FORMAT_R32_FLOAT;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{z.data(),4*desc.Width,0};
        ComPtr<ID3D11Texture2D> texture;
        check(d->CreateTexture2D(&desc,&init,&texture),"Depth test image");
        check(d->CreateShaderResourceView(texture.Get(),nullptr,&data.depth),"Depth test view");
        Settings s;
        s.hud=true;s.gameHud=false;s.worldLabels=false;
        s.hudCurve=73;s.skillDrop=66;s.nameSize=200;
        Theater theater;
        auto prep=[&]{return draw.prepare(c.Get(),data,s,1210,&theater);};
        expect(!prep().image,"Theater without an aperture accepted names");
        float worst=0;
        for(unsigned strength:{100u,118u})for(int trial=0;trial<4;++trial){
            auto& t=s.depthLayout;
            if(!trial){t={};s.worldScale=1.f;}
            t.stereoDepth=strength;
            s.stereoDepth=strength==100?118:100;
            if(trial) {
                s.worldScale=trial==1?.8f:1.25f;
                t.size=trial==3?77.f:106.f;t.down=trial==2?-6.f:8.f;
                t.forward=trial==1?-.15f:.5f;t.curve=trial==2?100.f:trial==1?40.f:0.f;
            }
            Eye l=pose(-.032f/s.worldScale,trial?-8.f:0,trial?4.f:0),r=l;
            r.position[0]=.032f/s.worldScale;
            if(trial)l.position[0]+=.08f,r.position[0]+=.08f;
            expect(theater.fit(l,r,s.worldScale,16.f/9,t),"No theater for label test");
            const auto pair=prep();
            expect(pair.image && pair.names && pair.hud && pair.nameScale==1 && pair.theater==&theater,
                "True VR options leaked into Depth Mode");
            Result labels[2]{};
            for(unsigned i=0;i<2;++i){
                const auto& e=theater.eyes[i];
                project.draw(c.Get(),rt.Get(),W,H,e,data,false,false,false,theater.aperture,
                             theater.sceneScale,theater.center,&theater.panel);
                const auto world=imageResult();
                labels[i]=eye(e,e,f->camera,pair);
                const auto compare=[&](Color a,Color b){
                    expect(a.count>20 && b.count>20,"Missing theater label or depth mark");
                    const float miss=std::hypot(a.cx()-b.cx(),a.cy()-b.cy());
                    if(miss>1.5f)std::printf("Theater %d eye %u world %.2f %.2f, label %.2f %.2f\n",
                                             trial,i,a.cx(),a.cy(),b.cx(),b.cy());
                    expect(miss<=1.5f,"Name detached from depth in the theater");
                    worst=std::max(worst,miss);
                };
                compare(world.nearName,labels[i].nearName);compare(world.farName,labels[i].farName);
            }
            if(!trial) {
                const auto& a=labels[0];const auto& b=labels[1];
                const float pixels=.064f*W/3.5f;
                const float scenePixels=pixels*(float(strength)/100.f);
                std::printf("Depth %u%%. Skill %.3f, near %.3f, far %.3f px.\n",strength,
                            a.skill.cx()-b.skill.cx(),a.nearName.cx()-b.nearName.cx(),a.farName.cx()-b.farName.cx());
                expect(a.skill.count>100 && b.skill.count>100 &&
                       std::abs(a.skill.cx()-b.skill.cx()-pixels/Theater::distance)<1 &&
                       std::abs(a.nearName.cx()-b.nearName.cx()-scenePixels/2.25f)<1 &&
                       std::abs(a.farName.cx()-b.farName.cx()-scenePixels/12.f)<1,
                       "Flat copy, missing skill bar or incorrect theater stereo");
                s.hud=false;
                const auto alone=eye(l,l,f->camera,prep());
                expect(!alone.skill.count && alone.farName.count==a.farName.count,"Hiding HUD hid the deep names");
                s.hud=true;t.nameSize=150;
                expect(eye(l,l,f->camera,prep()).farName.count>1.8f*a.farName.count,"Theater name size ignored");
                t.nameSize=100;
            }
        }
        s.depthLayout.worldLabels=false;
        expect(!prep().image,"Disabled depth labels drew a second UI");
        {
            auto flat=std::make_shared<HudFrame>(*data.hud);
            flat->labels.clear();flat->flatText=true;
            flat->detail.add(960,540,HudDetail::Globe,480,500,31,31);
            const auto old=data.hud;
            data.hud=flat;
            auto held=prep();
            expect(held.image && held.hud && !held.names,"Theater lost controls with ordinary flat names");
            s.depthLayout.worldLabels=true;
            expect(!prep().image,"A flat HUD reached a later split name frame");
            data.hud=old;
        }
        s.depthLayout.worldLabels=true;data.info.panel=GamePanel::Loading;
        expect(!prep().image,"Names on a loading screen");
        data.info.panel=GamePanel::Ordinary;++data.info.generation;
        expect(!prep().image,"Another map's names appeared in Depth Mode");
        std::printf("Theater depth and name centroids, largest difference %.2f px across 16 comparisons.\n",worst);
    }
    // Two parts of the same plate, far from its contact. Each coloured
    // patch has a known fixed position in the scene. Screen-space offsets
    // can get the contact exactly right and still shear these patches.
    void checkPanels(const HudSource& image,bool modal) {
        expect(image.layout->sparse,"Missing HUD occupancy");
        D3D11_TEXTURE2D_DESC desc{};
        image.color->GetDesc(&desc);
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> src;
        check(d->CreateTexture2D(&desc,nullptr,&src),"HUD tile copy");
        c->CopyResource(src.Get(),image.color);
        Sample data;
        data.info.cameraOnly=true;
        data.info.width=image.layout->width;
        data.info.height=image.layout->height;
        data.info.generation=image.layout->generation;
        check(d->CreateShaderResourceView(src.Get(),nullptr,&data.hudColor),"Panel tiles view");
        auto all=std::make_shared<HudFrame>(*image.layout);
        all->sparse=false;
        D3D11_QUERY_DESC q{D3D11_QUERY_PIPELINE_STATISTICS,0};
        ComPtr<ID3D11Query> stats;
        d->CreateQuery(&q,&stats);
        uint64_t shaded[2]{};
        float area[2]{};
        Settings options{};
        auto readback=[&](bool sparse,Eye e) {
            data.hud=sparse?image.layout:all;
            auto pair=draw.prepare(c.Get(),data,options,all->decodedMs);
            expect(pair.hud && pair.image,"Tile frame rejected");
            area[sparse]=draw.panelArea();
            const float clear[4]{.17f,.09f,.5f,1};
            c->ClearRenderTargetView(rt.Get(),clear);
            if(stats)c->Begin(stats.Get());
            expect(draw.draw(c.Get(),rt.Get(),W,H,e,e,all->camera,pair),"Failed panel comparison");
            if(stats)c->End(stats.Get());
            c->CopyResource(read.Get(),dst.Get());
            D3D11_MAPPED_SUBRESOURCE m{};
            check(c->Map(read.Get(),0,D3D11_MAP_READ,0,&m),"HUD tile read");
            std::vector<uint8_t> rgba(W*H*4);
            for(unsigned y=0;y<H;y++)std::memcpy(rgba.data()+W*y*4,
                static_cast<const uint8_t*>(m.pData)+m.RowPitch*y,W*4);
            c->Unmap(read.Get(),0);
            D3D11_QUERY_DATA_PIPELINE_STATISTICS result{};
            if(stats && c->GetData(stats.Get(),&result,sizeof result,0)==S_OK)
                shaded[sparse]+=result.PSInvocations;
            return rgba;
        };
        unsigned peak=0,changed=0;
        for(float curve:{0.f,P::defaultCurve,65.f,100.f})for(float side:{-.032f,.032f}){
            options.hudCurve=curve;
            const auto e=pose(side,side*410.f,-9);
            const unsigned was=changed;
            auto full=readback(false,e),tiled=readback(true,e);
            for(size_t i=0;i<tiled.size();i++) {
                const unsigned error=unsigned(std::abs(int(full[i])-tiled[i]));
                peak=std::max(peak,error);
                changed+=error!=0;
            }
            if(changed>was)std::printf("Curve %.0f, side %.3f, changes %u, peak %u\n",curve,side,changed-was,peak);
        }
        std::printf("Panels modal %u, normalized %.3f -> %.3f, pixels shaded %llu -> %llu. Changed %u channels, peak %u.\n",
                    unsigned(modal),area[0],area[1],shaded[0],shaded[1],changed,peak);
        expect(peak<=1 && changed<300,"Panel culling lost visible artwork");
        if(!modal)expect(area[1]<area[0]*.65f,"Ordinary HUD shaded the entire eye");
    }
    void billboard(){
        std::vector<UINT> art(960*540);
        auto hud=std::make_shared<HudFrame>(*f);
        hud->labels.clear();
        for(unsigned x:{391u,559u}){
            for(unsigned y=210;y<222;++y)
                std::fill(art.begin()+960*y+x,art.begin()+960*y+x+12,x<480?0xff00ff00u:0xffff0000u);
            WorldCaption q{x,210,x+12,222,4.f};
            q.contact={480,270};hud->labels.push_back(q);
        }
        ComPtr<ID3D11Resource> image;
        sample.hudColor->GetResource(&image);
        c->UpdateSubresource(image.Get(),0,nullptr,art.data(),4*960,0);
        sample.hud=hud;sample.info.cameraOnly=true;
        Settings s;s.worldLabels=true;s.gameHud=false;s.nameSize=100;
        const auto pair=draw.prepare(c.Get(),sample,s,hud->time+5);
        double sum=0;
        float worst=0;
        unsigned observations=0;
        for(float yaw:{-26.f,0.f,27.f})for(float roll:{-25.f,0.f,31.f,90.f})for(float side:{-.032f,.032f}){
            Eye e=pose(0,yaw,11);
            const float cs=std::cos(roll*.5f*P::rad),sn=std::sin(roll*.5f*P::rad);
            auto& q=e.orientation;
            const auto origin=e;
            const auto* a=origin.orientation;
            q[0]=a[0]*cs+a[1]*sn;q[1]=a[1]*cs-a[0]*sn;
            q[2]=a[2]*cs+a[3]*sn;q[3]=a[3]*cs-a[2]*sn;
            e.position[0]=side*(1-2*(q[1]*q[1]+q[2]*q[2]));
            e.position[1]=side*2*(q[0]*q[1]+q[2]*q[3]);
            e.position[2]=side*2*(q[0]*q[2]-q[1]*q[3]);
            e.left=-1.17f+side;e.right=1.17f+side;e.up=1.2f;e.down=-1.1f;
            const auto result=eye(e,e,hud->camera,pair,true,side);
            float matrix[16];
            expect(eyePointMatrix({hud->lens,1,0,.08f},e,matrix),"Cannot project marker");
            auto measure=[&](const Color& c0,float x){
                expect(c0.count>14,"Lost label corner");
                auto clip=[&](int j){return (x/480-1)*4*matrix[j]+.8f*matrix[j+4]+matrix[j+8]+4*matrix[j+12];};
                const float dx=c0.cx()-.5f*W*(1+clip(0)/clip(3));
                const float dy=c0.cy()-.5f*H*(1-clip(1)/clip(3));
                const float err=std::hypot(dx,dy);
                worst=std::max(worst,err);sum+=err*err;++observations;
            };
            measure(result.nearName,397);measure(result.farName,565);
        }
        std::printf("Off-centre plate parts, %u samples, RMS %.3f px, peak %.3f px.\n",
                    observations,std::sqrt(sum/observations),worst);
        expect(worst<.85f && sum<observations*.12,"Label rotated with the eyes or slid off its body");
    }
    void lettering(){
        // Most of two labels occupy the same desktop rectangle. A
        // sideways observer should see both in full at different depths.
        auto hud=std::make_shared<HudFrame>(*f);
        hud->nameRows=540;hud->namePass=true;
        hud->letterWidth=512;hud->letterRows=256;
        hud->labels={{432,234,522,262,10.f},{438,234,528,262,2.f}};
        for(auto& q:hud->labels){q.isolated=true;q.contact={float(q.left+45),262};}
        hud->labels[0].ink={16,20,1};
        hud->labels[1].ink={310,20,1};
        std::vector<UINT> art(960*hud->rows());
        auto fill=[&](unsigned x,unsigned y,unsigned n,UINT shade){
            for(unsigned j=0;j<28;++j)std::fill_n(art.data()+(y+j)*960+x,n,shade);
        };
        // The game's picture shows both, letter beside letter.
        const auto print=[&]{for(unsigned i=0;i<96;++i)fill(432+i,774,1,i&2?0xffff0000u:0xff00ff00u);};
        print();
        fill(16,1100,90,0xffff0000u);
        fill(310,1100,90,0xff00ff00u);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=960;desc.Height=hud->rows();desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA initial{art.data(),4*desc.Width,0};
        ComPtr<ID3D11Texture2D> tex;
        check(d->CreateTexture2D(&desc,&initial,&tex),"Lettering");
        sample.hudColor.Reset();
        check(d->CreateShaderResourceView(tex.Get(),nullptr,&sample.hudColor),"Individual runs");
        sample.hud=hud;sample.info.cameraOnly=true;
        Settings s;s.worldLabels=true;s.gameHud=false;s.nameSize=100;
        const auto pair=draw.prepare(c.Get(),sample,s,hud->time+10);
        auto moved=hud->camera;moved.position[0]=1.3f;
        for(float x:{-.032f,.032f}){
            auto e=pose(x);
            const auto both=eye(e,e,moved,pair);
            std::printf("Overlapping labels, %u, %u, desktop ink %u.\n",
                        both.nearName.count,both.farName.count,both.skill.count);
            expect(both.nearName.count>600 && both.farName.count>600 && !both.skill.count &&
                   std::abs(both.nearName.cx()-both.farName.cx())>90,"Clipped or duplicated aligned lettering");
            // A depth-rejected section must not be filled by a retained page.
            fill(432,774,48,0);
            c->UpdateSubresource(tex.Get(),0,nullptr,art.data(),4*desc.Width,0);
            const auto masked=eye(e,e,moved,pair);
            expect(masked.nearName.count>both.nearName.count*.32 &&
                   masked.nearName.count<both.nearName.count*.7 &&
                   masked.farName.count<both.farName.count*.65,"Invisible name ink revealed");
            print();
            c->UpdateSubresource(tex.Get(),0,nullptr,art.data(),4*desc.Width,0);
        }
        // A page without the colour of its text. The picture has the last word.
        hud=std::make_shared<HudFrame>(*hud);
        hud->labels.resize(1);hud->labels[0]={432,234,522,262,2.f};
        hud->labels[0].isolated=true;hud->labels[0].contact={477,262};
        hud->labels[0].ink={16,20,.7f};
        const auto count=[&](UINT page,UINT picture) {
            fill(16,1100,90,0);fill(432,774,96,0);
            for(unsigned i=0;i<90;i+=6){fill(16+i,1100,3,page);fill(432+i,774,3,picture);}
            c->UpdateSubresource(tex.Get(),0,nullptr,art.data(),4*desc.Width,0);
            sample.hud=std::make_shared<HudFrame>(*hud);
            const auto e=pose();
            std::array<unsigned,2> n{};
            for(const UINT v:look(e,hud->camera,draw.prepare(c.Get(),sample,s,hud->time+10))) {
                const int r=v&255,g=(v>>8)&255,b=(v>>16)&255;
                n[0]+=g>r+40 && g>b+40;n[1]+=g>90 && std::abs(g-r)<25 && std::abs(g-b)<25;
            }
            return n;
        };
        // Green of GW2's friendly names at 70% over a dark ground.
        const auto good=count(0xff59f261u,0xa73ca743u),bad=count(0xffe0e0e0u,0xa73ca743u);
        std::printf("Friendly name, green / grey pixels. Coloured page %u/%u, grey page %u/%u.\n",good[0],good[1],bad[0],bad[1]);
        expect(good[0]>100 && !good[1] && !bad[1] && bad[0]*10>good[0]*9,"A name lost the game's colour");
    }
    // Exact pixels of one eye with a narrow lens, for small rectangles.
    std::vector<UINT> look(const Eye& e,const good_render::Camera& anchor,const HudDraw::Pair& pair,
                           const HudDraw::Scene* scene=nullptr) {
        const float black[4]{0,0,0,1};
        c->ClearRenderTargetView(rt.Get(),black);
        expect(draw.draw(c.Get(),rt.Get(),W,H,e,e,anchor,pair,0,scene),"Nothing drawn");
        c->CopyResource(read.Get(),dst.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        check(c->Map(read.Get(),0,D3D11_MAP_READ,0,&m),"Read close view");
        std::vector<UINT> out(W*H);
        for(unsigned y=0;y<H;++y)std::memcpy(out.data()+y*W,static_cast<const char*>(m.pData)+y*m.RowPitch,4*W);
        c->Unmap(read.Get(),0);
        return out;
    }
    static Eye narrow() {
        // Four eye pixels per interface pixel around the middle.
        Eye e=pose();
        e.right=W/8.f/480;e.left=-e.right;e.up=H/8.f/480;e.down=-e.up;
        return e;
    }
    // The eye pixel of an interface point at some distance, seen from an
    // observer who stepped to the right.
    static UINT at(const std::vector<UINT>& seen,float x,float y,float z=1,float step=0) {
        const float u=(x-480)*4+W*.5f-step/z*1920,v=(y-270)*4+H*.5f;
        return u>=0 && v>=0 && u<W && v<H ? seen[unsigned(v)*W+unsigned(u)]&0xffffff:0;
    }
    HudDraw::Pair present(const std::shared_ptr<HudFrame>& hud,const std::vector<UINT>& art) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=hud->width;desc.Height=hud->rows();desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA initial{art.data(),4*desc.Width,0};
        ComPtr<ID3D11Texture2D> tex;
        check(d->CreateTexture2D(&desc,&initial,&tex),"Overlap artwork");
        sample.hudColor.Reset();
        check(d->CreateShaderResourceView(tex.Get(),nullptr,&sample.hudColor),"Overlap view");
        sample.hud=hud;sample.info.cameraOnly=true;
        Settings s;s.worldLabels=true;s.gameHud=false;s.nameSize=100;
        return draw.prepare(c.Get(),sample,s,hud->time+10);
    }
    std::shared_ptr<HudFrame> nameFrame() {
        auto hud=std::make_shared<HudFrame>(*f);
        hud->nameRows=540;hud->namePass=true;hud->letterWidth=512;hud->letterRows=256;
        hud->labels.clear();
        return hud;
    }
    static WorldCaption plate(unsigned l,unsigned t,unsigned r,unsigned b,float z,Part kind,float x,float y) {
        WorldCaption q{l,t,r,b,z};
        q.isolated=true;q.kind=kind;q.contact={x,y};
        return q;
    }
    static void fill(std::vector<UINT>& art,unsigned l,unsigned t,unsigned r,unsigned b,UINT shade) {
        for(unsigned y=t;y<b;++y)std::fill(art.begin()+960*y+l,art.begin()+960*y+r,shade);
    }
    // A tiny source-camera translation across a pixel boundary must not
    // move the ink in either eye when viewing the same stationary point.
    // The native quad centre is fractional, the pixels in the atlas are not.
    void fractionalPlate(){
        Result prior[2]{};
        float word=0,bar=0;
        std::shared_ptr<HudFrame> previous;
        for(unsigned step=0;step<2;++step){
            auto hud=nameFrame();
            hud->time+=20*step;hud->decodedMs=hud->time;hud->sequence=1+step;
            const float phase=step?.51f:.49f;
            const unsigned x=480+step,y=270+step;
            hud->camera.position[0]=-phase*20/480;
            hud->camera.position[1]=phase*20/480;
            hud->viewKnown=true;
            hud->labels={
                plate(x-40,y-24,x+40,y-8,20,Part::Text,480+phase,262+phase),
                plate(x-45,y-8,x+45,y,20,Part::Fill,480+phase,270+phase)};
            hud->labels[0].region=21;
            hud->labels[0].ink={16,20,1};
            hud->nativeLabels=2;
            HudTrack::stabilize(*hud,previous.get());
            std::vector<UINT> art(960*hud->rows());
            fill(art,x-40,540+y-24,x+40,540+y-8,0xff00ff00);
            fill(art,x-45,540+y-8,x+45,540+y,0xffff0000);
            fill(art,16,1080+20,96,1080+36,0xff00ff00);
            const auto pair=present(hud,art);
            for(unsigned i=0;i<2;++i){
                auto e=narrow();
                e.position[0]=i?.032f:-.032f;
                const auto result=eye(e,e,f->camera,pair,true,e.position[0]);
                expect(result.nearName.count && result.farName.count,"Missing name or bar across a texel");
                if(step){
                    const auto shift=[](const Color& a,const Color& b){
                        return std::hypot(a.cx()-b.cx(),a.cy()-b.cy());
                    };
                    word=std::max(word,shift(result.nearName,prior[i].nearName));
                    bar=std::max(bar,shift(result.farName,prior[i].farName));
                }
                prior[i]=result;
            }
            previous=std::move(hud);
        }
        std::printf("Fixed plate over a source texel boundary, 4x magnification. Name %.3f px, bar %.3f px.\n",word,bar);
        expect(word<.51f && bar<.51f,"Artwork moved around a stationary plate contact");
    }
    // A name reaches into the bar below it, and the marker around the
    // selected target covers the bars of others. Neither may cut a bar.
    void overlaps(){
        auto hud=nameFrame();
        hud->labels={plate(440,250,520,266,20,Part::Text,480,274),plate(430,261,530,274,20,Part::Fill,480,274)};
        hud->labels[0].ink={16,20,1};
        std::vector<UINT> art(960*hud->rows());
        fill(art,430,540+261,530,540+274,0xffff0000);   // the bar alone, no letter over it
        auto pair=present(hud,art);
        auto seen=look(narrow(),hud->camera,pair);
        unsigned rows=0;
        for(unsigned y=261;y<274;++y) {
            unsigned n=0;
            for(unsigned x=431;x<529;++x)n+=at(seen,x+.5f,y+.5f)==0xff0000;
            rows+=n==98;
        }
        std::printf("Bar under its own name, %u of 13 rows whole.\n",rows);
        expect(rows==13,"A name cut its own bar");

        hud=nameFrame();
        hud->labels={plate(440,262,540,275,32,Part::Fill,490,275),plate(490,220,588,318,25,Part::Art,539,318)};
        std::fill(art.begin(),art.end(),0);
        fill(art,490,540+220,588,540+318,0xff0000ff);
        fill(art,440,540+262,540,540+275,0xffff0000);
        pair=present(hud,art);
        auto side=hud->camera;side.position[0]=.6f;
        seen=look(narrow(),side,pair);
        unsigned whole=0,marker=0;
        // The nearer marker moves over the last two columns, as it should.
        for(unsigned y=262;y<275;++y)for(unsigned x=441;x<537;++x)whole+=at(seen,x+.5f,y+.5f,32,.6f)==0xff0000;
        for(unsigned y=222;y<260;++y)for(unsigned x=492;x<570;++x)marker+=at(seen,x+.5f,y+.5f,25,.6f)==0x0000ff;
        std::printf("Bar under a marker, %u of %u pixels at its own distance, marker %u of %u.\n",whole,13*96,marker,38*78);
        expect(whole==13*96 && marker==38*78,"A marker took part of a farther bar");
    }
    // A name of somebody else crosses a bar. Painted later it hides a part
    // that can be computed again. Painted before, the bar was over it.
    void foreignNames(){
        for(unsigned kind=0;kind<3;++kind) {
            auto hud=nameFrame();
            hud->labels={plate(430,255,530,268,32,Part::Fill,480,268),plate(440,250,520,266,8,Part::Text,480,266)};
            hud->labels[0].order=5;hud->labels[1].order=kind==1?2:9;
            hud->labels[1].ink={16,20,.5f};
            if(kind==2) {
                hud->labels.push_back(hud->labels[1]);
                hud->labels[2].metres=9;hud->labels[2].order=10;
            }
            std::vector<UINT> art(960*hud->rows());
            fill(art,16,540*2+20,96,540*2+36,0xff00ff00);  // the letters, one solid block
            // What was recovered from the picture is never quite the letter.
            fill(art,440,540+250,520,540+266,0x70007000);
            fill(art,430,540+258,530,540+268,0xffff0000);  // three clear rows above the bar
            if(kind!=1)fill(art,440,540+258,520,540+266,0xff7f7000);
            const auto pair=present(hud,art);
            auto side=hud->camera;side.position[0]=.6f;
            const auto seen=look(narrow(),side,pair);
            // The near name moved 27 pixels to the left of the bar.
            unsigned bar=0,ghost=0,name=0;
            for(unsigned x=496;x<519;++x) {
                for(unsigned y=258;y<268;++y) {
                    const UINT p=at(seen,x+.5f,y+.5f,32,.6f);
                    bar+=(p>>16)>=250 && (p&0xffff)<0x0800;
                }
                for(unsigned y=255;y<257 && x>498;++y)ghost+=(at(seen,x+.5f,y+.5f,32,.6f)&0xf8f8f8)!=0;
            }
            for(unsigned x=441;x<519;++x)name+=((at(seen,x+.5f,253.5f,8,.6f)>>8)&255)>0x60;
            std::printf("Bar %s, %u of 230 pixels back, %u ghost letters, name %u of 78.\n",
                        kind==1?"over another name":kind?"under two names":"under another name",bar,ghost,name);
            expect(name==78 && !ghost && bar==(kind==2?46u:230u),"A foreign name cut a bar or left its letters on it");
        }
    }
    // A health bar is thin paint. A white name painted before it shines
    // through, and must not stay on the bar when the two move apart.
    void nameUnderBar(){
        for(bool own:{false,true}) {
            auto hud=nameFrame();
            hud->labels={plate(440,250,520,266,8,Part::Text,480,266),plate(430,255,530,268,32,Part::Fill,480,268)};
            hud->labels[0].order=2;hud->labels[1].order=5;
            hud->labels[0].ink={16,20,1};
            std::vector<UINT> art(960*hud->rows());
            // Every other column is a stroke.
            for(unsigned x=0;x<80;x+=2)fill(art,16+x,540*2+20,17+x,540*2+36,0xffcccccc);
            fill(art,430,540+258,530,540+268,0xb30d0d8c);
            for(unsigned x=440;x<520;x+=2) {
                fill(art,x,540+250,x+1,540+258,0xffcccccc);
                fill(art,x,540+258,x+1,540+266,0xff4a4ac9);
            }
            if(own) { // and the bar's own name over all of that
                hud->labels.push_back(plate(445,248,515,262,32,Part::Text,480,268));
                hud->labels[2].order=6;hud->labels[2].ink={16,60,1};
                for(unsigned x=1;x<70;x+=4)fill(art,16+x,540*2+60,17+x,540*2+74,0xffffffff);
                for(unsigned x=446;x<515;x+=4) {
                    fill(art,x,540+248,x+1,540+262,0xffffffff);
                    fill(art,x+2,540+250,x+3,540+262,0xff335980); // its thin edge over a white stroke
                }
            }
            const auto pair=present(hud,art);
            auto side=hud->camera;side.position[0]=.6f;
            const auto seen=look(narrow(),side,pair);
            unsigned bar=0,light=0,scraps=0,n=0;
            for(unsigned x=497;x<514;++x) {
                for(unsigned y=own?262:258;y<266;++y) {
                    const UINT p=at(seen,x+.5f,y+.5f,32,.6f);
                    ++n;bar+=(p&255)>150;light+=((p>>8)&255)>40;
                }
                // Between the strokes of its own name nothing is painted.
                for(unsigned y=own?255:254;y<258;++y)
                    if(!own || (x-446)%4==2)scraps+=(at(seen,x+.5f,y+.5f,32,.6f)&0xe0e0e0)!=0;
            }
            std::printf("Bar over a white name%s, %u of %u pixels red, %u still white, %u scraps above it.\n",own?" and under its own":"",bar,n,light,scraps);
            expect(bar==n && !light && !scraps,"A name stays on the bar painted over it");
        }
    }
    // Depth of a scene for one eye, from a function of the sight line.
    template<class Metres> ComPtr<ID3D11ShaderResourceView> scenery(const Eye& e,Metres&& metres,unsigned size=W,bool raw=false) {
        std::vector<float> data(size_t(size)*size);
        for(unsigned y=0;y<size;++y)for(unsigned x=0;x<size;++x) {
            const float z=metres(e.left+(x+.5f)/size*(e.right-e.left),e.up+(y+.5f)/size*(e.down-e.up));
            data[size_t(y)*size+x]=raw?z:z>0?.08f/z:0;
        }
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=desc.Height=size;desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R32_FLOAT;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA init{data.data(),4*size,0};
        ComPtr<ID3D11Texture2D> image;ComPtr<ID3D11ShaderResourceView> view;
        check(d->CreateTexture2D(&desc,&init,&image),"Scene depth");
        check(d->CreateShaderResourceView(image.Get(),nullptr,&view),"Scene depth view");
        return view;
    }
    static unsigned lit(const std::vector<UINT>& seen) {
        return unsigned(std::count_if(seen.begin(),seen.end(),[](UINT p){return ((p>>8)&255)>128;}));
    }
    // One name at 20 m. GW2 lets scenery cover it from 18.73 m on.
    std::shared_ptr<HudFrame> plain(Part kind=Part::Text) {
        auto hud=nameFrame();
        hud->labels={plate(440,262,520,278,20,kind,480,278)};
        if(kind==Part::Text)hud->labels[0].ink={16,20,1};
        hud->labels[0].band=1.27f;
        return hud;
    }
    std::vector<UINT> plainArt(const HudFrame& hud,unsigned from=440) {
        std::vector<UINT> art(960*hud.rows());
        fill(art,16,540*2+20,96,540*2+36,0xff00ff00);
        fill(art,from,540+262,520,540+278,0xff00ff00);
        return art;
    }
    // Same world and the same visible word, two moving cut-outs in the
    // original camera. Only the intervening leaves in *this* eye may cut it.
    void displacedCover() {
        NameCover keep;
        auto hud=plain();
        const auto full=plainArt(*hud);
        auto first=full,second=full;
        for(unsigned y=262;y<278;++y)for(unsigned x=440;x<520;++x){
            if((x+y*2)%13<6)first[(540+y)*960+x]=0;
            if((x+y*2+6)%13<6)second[(540+y)*960+x]=0;
        }
        unsigned changed=0,control=0;
        for(int sign:{-1,1}) {
            auto eye=narrow();eye.position[0]=sign*.032f;eye.position[2]=-5.7f;
            const auto leaves=scenery(eye,[&](float x,float y){
                return x+eye.position[0]/5.f>.22f*y ? 5.f : 70.f;
            },W/2);
            const HudDraw::Scene scene{leaves.Get(),eye,true};
            const auto reference=look(eye,hud->camera,present(hud,full),&scene);
            const auto a=look(eye,hud->camera,present(hud,first),&scene);
            const auto b=look(eye,hud->camera,present(hud,second),&scene);
            expect(lit(reference)>3000 && lit(reference)<17000,"Invalid leaf reference");
            for(size_t i=0;i<a.size();++i)changed+=a[i]!=reference[i] || b[i]!=reference[i];
            // The masks must cross strokes that an eye can actually see.
            // Keep the old policy as a positive control on the same input.
            NameCover restore;
            lab::nameCover=lab::bothMasks;
            const auto old=look(eye,hud->camera,present(hud,full),&scene);
            const auto firstOld=look(eye,hud->camera,present(hud,first),&scene);
            const auto secondOld=look(eye,hud->camera,present(hud,second),&scene);
            unsigned affected=0;
            for(size_t i=0;i<old.size();++i)affected+=firstOld[i]!=old[i] || secondOld[i]!=old[i];
            expect(affected>0,"The test mask missed the visible strokes of one eye");
            control+=affected;
        }
        std::printf("Changing the source-camera cutout changed %u samples in stationary eyes, %u with both masks.\n",changed,control);
        expect(!changed,"Moving desktop leaves stamped a second hole into the name");
        const auto eye=narrow();
        auto empty=scenery(eye,[](float,float){return 0.f;});
        const HudDraw::Scene unknown{empty.Get(),eye,false};
        const auto original=look(eye,hud->camera,present(hud,first));
        expect(look(eye,hud->camera,present(hud,first),&unknown)==original,
               "Unmeasured rays must preserve the game's own lettering");
        auto clear=scenery(eye,[](float,float){return 50.f;});
        const HudDraw::Scene open{clear.Get(),eye,true};
        hud=plain();hud->labels[0].unseen=true;
        expect(!lit(look(eye,hud->camera,present(hud,full),&open)),
               "A wholly unprinted name was introduced by ordinary restoration");
        hud=plain();hud->labels[0].ink={};
        // The measured print has different antialiasing than the glyph
        // page. Compare with the same unavailable page in both paths.
        const auto measured=look(eye,hud->camera,present(hud,first));
        expect(lit(measured)>3000 && lit(measured)<17000 &&
               look(eye,hud->camera,present(hud,first),&open)==measured,
               "Missing artwork should retain the actual printed samples");
    }
    void cover(){
        NameCover keep;
        const auto e=narrow();
        const unsigned whole=80*16*16;
        const auto about=[&](unsigned n,float share){return std::abs(float(n)/whole-share)<.007f;};
        const auto count=[&](unsigned mode,const std::shared_ptr<HudFrame>& hud,const std::vector<UINT>& art,
                             const HudDraw::Scene& scene) {
            lab::nameCover=mode;
            return lit(look(scene.eye,hud->camera,present(hud,art),&scene));
        };
        auto hud=plain();
        const auto open=scenery(e,[](float,float){return 60.f;});
        const auto right=scenery(e,[](float x,float){return x>0?10.f:60.f;});
        const auto sky=scenery(e,[](float,float){return 0.f;});
        // The game camera had something in front of the left half.
        const auto half=plainArt(*hud,480),full=plainArt(*hud);
        const HudDraw::Scene clear{open.Get(),e,false},behind{right.Get(),e,false},empty{sky.Get(),e,false},blue{sky.Get(),e,true};
        unsigned a=count(1,hud,half,clear),b=count(2,hud,half,clear),was=count(0,hud,half,clear);
        std::printf("Cover for the game alone: %u before, %u hiding, %u restoring of %u.\n",was,a,b,whole);
        expect(about(was,.5f) && about(a,.5f) && about(b,1),"Name still cut by the game's camera");
        // Something stands before the right half for this eye alone.
        a=count(1,hud,full,behind);b=count(2,hud,full,behind);was=count(0,hud,full,behind);
        std::printf("Cover for the eye alone: %u before, %u hiding, %u restoring.\n",was,a,b);
        expect(about(was,1) && about(a,.5f) && about(b,.5f),"Name shows through what this eye sees");
        // Nothing drawn is sky only in a complete picture.
        a=count(1,hud,half,blue);b=count(2,hud,half,blue);
        const unsigned c0=count(1,hud,half,empty),c1=count(2,hud,half,empty);
        std::printf("Against the sky: hiding %u, restoring %u. In an incomplete picture %u and %u.\n",a,b,c0,c1);
        expect(about(a,.5f) && about(b,1) && about(c0,.5f) && about(c1,.5f),"Sky or a missing surface misread");
        // A name the game hid completely, with ink of others at its place.
        hud=plain();hud->labels[0].unseen=true;
        a=count(1,hud,full,clear);b=count(2,hud,full,clear);
        const unsigned missing=count(2,hud,full,empty),covered=count(2,hud,full,behind);
        std::printf("Hidden by the game: hiding %u, restoring %u, half covered %u, nothing known %u.\n",a,b,covered,missing);
        // Past the edge of a moved picture nothing is known, not even sky.
        const auto past=scenery(e,[](float,float){return -.08f;},W,true);
        expect(!count(2,hud,full,{past.Get(),e,true}),"A hidden name shows past the edge of the picture");
        expect(!a && about(b,1) && about(covered,.5f) && !missing,"A name nobody saw is drawn without proof");
        // A wall that ends 5 m away covers more of the name for one eye.
        hud=plain();
        for(unsigned mode:{1u,2u}) {
            unsigned seen[2]{};
            for(int i=0;i<2;++i) {
                auto eye=e;eye.position[0]=i?.032f:-.032f;
                const auto post=[&](float x,float){const float at=eye.position[0]+5*x;return at>.03f?5.f:60.f;};
                const auto view=scenery(eye,post);
                seen[i]=count(mode,hud,full,{view.Get(),eye,false});
                // The label spans +-1.667 m at 20 m.
                float open_=0;
                for(int k=0;k<3200;++k) {
                    const float x=(-1.6666f+3.3333f*(k+.5f)/3200-eye.position[0])/20;
                    open_+=post(x,0)>18.7f;
                }
                expect(about(seen[i],open_/3200),"Cover of one eye used for the other");
            }
            std::printf("Wall before the name: left eye %u, right eye %u of %u.\n",seen[0],seen[1],whole);
            expect(seen[0]>seen[1]+800,"Both eyes had the same cover");
        }
        // The tested point is two metres below the name, and the camera
        // looks down. Scenery just beyond it must not even dim the name.
        hud=plain();
        const float pitch=-.3f;
        hud->camera.front[1]=std::sin(pitch);hud->camera.front[2]=std::cos(pitch);
        hud->camera.up[1]=std::cos(pitch);hud->camera.up[2]=-std::sin(pitch);
        hud->labels[0].sight.goal=2;
        const float limit=20-2*std::sin(pitch)-1.27f;
        lab::nameCover=0;
        const auto reference=look(e,hud->camera,present(hud,full));
        for(unsigned mode:{1u,2u}) {
            lab::nameCover=mode;
            const auto beyond=scenery(e,[&](float,float){return limit+.1f;}),before=scenery(e,[&](float,float){return limit-.1f;});
            const HudDraw::Scene s0{beyond.Get(),e,true},s1{before.Get(),e,true};
            expect(look(e,hud->camera,present(hud,full),&s0)==reference,"Scenery behind the tested point dimmed the name");
            expect(!lit(look(e,hud->camera,present(hud,full),&s1)),"Scenery before the tested point did not hide the name");
        }
        // Four metres ahead of the game's camera the same point counts.
        hud=plain();
        auto ahead=e;ahead.position[2]=-4;
        for(float off:{-.1f,.1f}) {
            const auto view=scenery(ahead,[&](float,float){return 16-1.27f+off;});
            lab::nameCover=1;
            const HudDraw::Scene from{view.Get(),ahead,true};
            expect((lit(look(ahead,hud->camera,present(hud,full),&from))>0)==(off>0),"The place of the eye is not used in full");
        }
        // From 20 m to the side the margin is a smaller share of the way.
        // The plate faces the eye, so a flat wall there cuts it in half.
        auto aside=e;aside.position[0]=20;aside.left-=1;aside.right-=1;
        hud->labels[0].sight.goal=0;
        const auto wide=scenery(aside,[](float,float){return 60.f;});
        const auto level=scenery(aside,[](float,float){return 20*(1-1.27f/std::hypot(20.f,20.f));});
        const float all=float(count(1,hud,full,{wide.Get(),aside,true})),part=float(count(1,hud,full,{level.Get(),aside,true}));
        std::printf("From the side %.3f of the name stands before the wall.\n",part/all);
        expect(all>1000 && std::abs(part/all-.5f)<.07f,"A step to the side counts wrongly");
        // Damage numbers, bubbles and prompts are drawn without that test.
        const auto wall=scenery(e,[](float,float){return 3.f;});
        for(unsigned mode:{1u,2u})for(Part kind:{Part::Number,Part::Art}) {
            hud=plain(kind);hud->labels[0].band=-1;hud->labels[0].isolated=false;
            auto art=std::vector<UINT>(960*hud->rows());
            fill(art,440,262,520,278,0xff00ff00);
            expect(about(count(mode,hud,art,{wall.Get(),e,true}),1),"A number or a prompt behind a wall vanished");
            hud=plain(Part::Fill);
            expect(!count(mode,hud,full,{wall.Get(),e,true}),"A bar shows through a wall");
        }
        std::puts("Exact at the tested point. Numbers and prompts stay before a wall, bars do not.");
    }
    // From the game's own camera, GW2's rule and the eye's must agree. A
    // rough scene around the test distance, letters all over the name.
    void sameAsGame(){
        NameCover keep;
        auto hud=plain();
        const float pitch=.2f;
        hud->camera.front[1]=std::sin(pitch);hud->camera.front[2]=std::cos(pitch);
        hud->camera.up[1]=std::cos(pitch);hud->camera.up[2]=-std::sin(pitch);
        hud->labels[0].sight.goal=1.6f;
        const float limit=20-1.6f*std::sin(pitch)-1.27f;
        const auto e=narrow();
        std::vector<float> rough(60*60);
        uint32_t seed=7;
        for(auto& z:rough){seed=seed*1664525+1013904223;z=limit+((seed>>16)%400-200.f)*.01f;}
        const auto metres=[&](float x,float y){
            const int i=std::clamp(int((x*480+60)/6),0,59),j=std::clamp(int((60-y*480)/6),0,59);
            return rough[size_t(j)*60+i];
        };
        const auto view=scenery(e,metres);
        auto game=plainArt(*hud);
        for(unsigned y=262;y<278;++y)for(unsigned x=440;x<520;++x)
            if(metres((x+.5f-480)/480,(269.5f-y)/480)<limit)game[(540+y)*960+x]=0;
        lab::nameCover=0;
        const auto mask=look(e,hud->camera,present(hud,game));
        lab::nameCover=2;
        const HudDraw::Scene scene{view.Get(),e,true};
        const auto mine=look(e,hud->camera,present(hud,plainArt(*hud)),&scene);
        unsigned wrong=0,tested=0,edge=0;
        for(unsigned y=262;y<278;++y)for(unsigned x=440;x<520;++x)for(int k=0;k<4;++k) {
            const float u=x+.375f+.25f*(k&1),v=y+.375f+.25f*(k>>1);
            const bool a=(at(mask,u,v)>>8&255)>128,b=(at(mine,u,v)>>8&255)>128;
            // One pixel around an edge depends on filtering.
            bool even=true;
            for(int j=-1;j<=1;++j)for(int i=-1;i<=1;++i)
                even&=(metres((x+i+.5f-480)/480,(269.5f-y-j)/480)<limit)==(metres((x+.5f-480)/480,(269.5f-y)/480)<limit);
            if(!even){++edge;continue;}
            ++tested;wrong+=a!=b;
        }
        std::printf("From the game's camera %u of %u samples differ from its own mask, %u at edges left out.\n",wrong,tested,edge);
        expect(tested>400 && wrong*100<=tested,"The eye test is not the game's rule");
    }
    // Small head movements around a name. Scenery close to the limit must
    // not switch it on and off, and a cover's edge must glide.
    void steadyCover(bool gpu){
        NameCover keep;
        const auto hud=plain();
        const auto art=plainArt(*hud);
        const auto pose_=[](unsigned n){
            const float t=n*.21f;
            Eye eye=pose(.02f*std::sin(t),2*std::sin(.7f*t),1.5f*std::sin(1.3f*t+1));
            eye.position[1]=.01f*std::sin(1.7f*t);eye.position[2]=.02f*std::cos(.9f*t);
            const auto lens=narrow();
            eye.left=2*lens.left;eye.right=2*lens.right;eye.up=2*lens.up;eye.down=2*lens.down;
            return eye;
        };
        // A wall is level with the game's picture, so for a turned eye its
        // distance along the sight line changes. Intersect it properly.
        const auto flat=[](const Eye& eye,float at,float l,float r){
            const auto& q=eye.orientation;
            float m[9]{1-2*(q[1]*q[1]+q[2]*q[2]),2*(q[0]*q[1]-q[2]*q[3]),2*(q[0]*q[2]+q[1]*q[3]),
                       2*(q[0]*q[1]+q[2]*q[3]),1-2*(q[0]*q[0]+q[2]*q[2]),2*(q[1]*q[2]-q[0]*q[3]),
                       2*(q[0]*q[2]-q[1]*q[3]),2*(q[1]*q[2]+q[0]*q[3]),1-2*(q[0]*q[0]+q[1]*q[1])};
            return [=](float x,float y){
                const float dz=m[6]*x+m[7]*y-m[8],dx=m[0]*x+m[1]*y-m[2];
                const float t=(-at-eye.position[2])/dz,hit=eye.position[0]+t*dx;
                return t>0 && hit>l && hit<r?t:60.f;
            };
        };
        lab::nameCover=1;
        const auto pair=present(hud,art);
        const auto show=[&](const Eye& eye,auto metres){
            const auto view=scenery(eye,metres);
            const HudDraw::Scene scene{view.Get(),eye,true};
            const auto seen=look(eye,hud->camera,pair,&scene);
            double sum=0;
            for(UINT p:seen){const float v=((p>>8)&255)/255.f;sum+=v<=.04045f?v/12.92f:std::pow((v+.055f)/1.055f,2.4f);}
            return sum;
        };
        unsigned flips=0;
        double jump=0,worst=0,last=0;
        for(unsigned n=0;n<40;++n) {
            // The software device is slow, a few poses must do there.
            if(gpu || n%8==0) {
                const auto eye=pose_(n);
                const double whole=show(eye,[](float,float){return 60.f;});
                const double beyond=show(eye,flat(eye,18.73f+.15f,-9,9)),before=show(eye,flat(eye,18.73f-.15f,-9,9));
                flips+=std::abs(beyond-whole)>.001*whole;flips+=before>.001*whole;
            }
            if(!gpu && n>9)continue;
            // The edge of a post at 5 m, in very small steps.
            auto step=pose_(0);step.position[0]=-.01f+n*.0005f;
            const double part=show(step,flat(step,5.f,-9,.02f))/show(step,[](float,float){return 60.f;});
            const double right=(1.6667-step.position[0])/20,edge=(.02-step.position[0])/5;
            worst=std::max(worst,std::abs(part-(right-edge)/(3.3333/20)));
            if(n)jump=std::max(jump,std::abs(part-last));
            last=part;
        }
        std::printf("Moving head: %u changes at a wall 15 cm off the limit. Post edge off by %.4f of the name at most, step %.4f.\n",flips,worst,jump);
        expect(!flips,"A name flickers when the head moves");
        // The depth itself moves by whole pixels, one is .0063 here.
        expect(worst<.009 && jump<.0075,"The edge of a cover jumps");
        // The world can be drawn smaller than the picture. Its depth pixels,
        // eight wide here, must not show as steps on a name.
        const auto e=narrow();
        const auto post=[&](float x,float y){return x+y*.3f<0?5.f:60.f;};
        const auto coarse=scenery(e,post,W/8);
        const HudDraw::Scene scene{coarse.Get(),e,true};
        const auto seen=look(e,hud->camera,pair,&scene);
        unsigned soft=0,rows=0;
        for(unsigned y=H/2-28;y<H/2+28;++y,++rows)for(unsigned x=0;x<W;++x) {
            const unsigned v=(seen[y*W+x]>>8)&255;
            soft+=v>40 && v<240;
        }
        std::printf("Depth of an eighth the size, edge %.1f pixels wide.\n",double(soft)/rows);
        expect(soft>=5*rows && soft<=9*rows,"Pixels of a small depth show as steps");
    }
    // Water and glass are in the depth of an eye, but not in the one GW2
    // tests names against. What swims must keep its name.
    void underWater(){
        NameCover keep;
        lab::nameCover=1;
        EyeWarp warp;
        expect(warp.init(d.Get()),"Cannot move a picture");
        const auto a=narrow();
        const auto target=[&](unsigned w,unsigned h,DXGI_FORMAT format){
            struct Image {ComPtr<ID3D11Texture2D> texture;ComPtr<ID3D11RenderTargetView> target;ComPtr<ID3D11ShaderResourceView> view;} out;
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=w;desc.Height=h;desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
            desc.Format=format;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
            check(d->CreateTexture2D(&desc,nullptr,&out.texture),"Water image");
            check(d->CreateRenderTargetView(out.texture.Get(),nullptr,&out.target),"Water target");
            check(d->CreateShaderResourceView(out.texture.Get(),nullptr,&out.view),"Water view");
            return out;
        };
        const auto colour=target(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        const auto kept=target(W,H,DXGI_FORMAT_R16_FLOAT),solid=target(W,H,DXGI_FORMAT_R16_FLOAT),reached=target(W,H,DXGI_FORMAT_R16_FLOAT);
        const auto tiles=EyeWarp::tiles({W,H});
        const auto nearest=target(tiles.width,tiles.height,DXGI_FORMAT_R32_FLOAT);
        const auto hud=plain();
        const auto pair=present(hud,plainArt(*hud));
        // A post on the left, a river bed behind the name, its surface before.
        const auto bed=scenery(a,[](float x,float){return x<-.04f?5.f:30.f;});
        const auto river=scenery(a,[](float x,float){return x<-.04f?5.f:12.f;});
        for(float step:{-.02f,0.f,.02f}) {
            auto b=a;b.position[0]=step;b.position[2]=2*step;
            unsigned n[3]{};
            for(int k=0;k<3;++k) { // dry, wet, and wet without the bed
                expect(warp.store(c.Get(),(k?river:bed).Get(),{W,H},kept.target.Get(),nearest.target.Get()) &&
                       warp.copy(c.Get(),bed.Get(),{W,H},solid.target.Get()),"Cannot keep depth");
                const EyeWarp::Picture picture{colour.view.Get(),kept.view.Get(),nearest.view.Get(),{W,H},a,k==1?solid.view.Get():nullptr};
                expect(warp.draw(c.Get(),rt.Get(),W,H,b,picture,reached.target.Get()),"Cannot move the picture");
                const HudDraw::Scene scene{reached.view.Get(),b,true};
                n[k]=lit(look(b,hud->camera,pair,&scene));
            }
            std::printf("Name behind water, head %+.0f mm: %u pixels, dry %u, tested against the surface %u.\n",step*1000,n[1],n[0],n[2]);
            expect(n[0]>10000 && n[0]<20000 && !n[2] && std::abs(int(n[1])-int(n[0]))<200,"Water hides the name of what is in it");
        }
    }
    // The headset thread shows the stored picture from a newer pose. The
    // edge of what covers a name must stay where that picture has it.
    void slidingCover(bool gpu){
        NameCover keep;
        lab::nameCover=1;
        EyeWarp warp;
        expect(warp.init(d.Get()),"Cannot move a picture");
        const auto a=narrow();
        struct Image {ComPtr<ID3D11Texture2D> texture;ComPtr<ID3D11RenderTargetView> target;ComPtr<ID3D11ShaderResourceView> view;};
        const auto image=[&](unsigned w,unsigned h,DXGI_FORMAT format,const void* data){
            Image out;
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=w;desc.Height=h;desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
            desc.Format=format;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
            const D3D11_SUBRESOURCE_DATA init{data,4*w,0};
            check(d->CreateTexture2D(&desc,data?&init:nullptr,&out.texture),"Moved picture");
            check(d->CreateRenderTargetView(out.texture.Get(),nullptr,&out.target),"Moved target");
            check(d->CreateShaderResourceView(out.texture.Get(),nullptr,&out.view),"Moved view");
            return out;
        };
        std::vector<UINT> colours(W*H);
        for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W;++x)colours[y*W+x]=x<W/2?0xff0000ffu:0xffff0000u;
        const auto colour=image(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,colours.data());
        const auto kept=image(W,H,DXGI_FORMAT_R16_FLOAT,nullptr),reached=image(W,H,DXGI_FORMAT_R16_FLOAT,nullptr);
        const auto tiles=EyeWarp::tiles({W,H});
        const auto nearest=image(tiles.width,tiles.height,DXGI_FORMAT_R32_FLOAT,nullptr);
        const auto depth=scenery(a,[](float x,float){return x<0?5.f:60.f;});
        expect(warp.store(c.Get(),depth.Get(),{W,H},kept.target.Get(),nearest.target.Get()),"Cannot keep depth");
        const EyeWarp::Picture picture{colour.view.Get(),kept.view.Get(),nearest.view.Get(),{W,H},a};
        const auto hud=plain();
        const auto pair=present(hud,plainArt(*hud));
        int worst=0;
        for(float step:{-.02f,-.01f,0.f,.01f,.02f}) {
            if(!gpu && std::abs(step)<.02f)continue;
            auto b=a;b.position[0]=step;
            int edge[2]{};
            for(int names=0;names<2;++names) {
                expect(warp.draw(c.Get(),rt.Get(),W,H,b,picture,reached.target.Get()),"Cannot move the picture");
                const HudDraw::Scene scene{reached.view.Get(),b,true};
                if(names)expect(draw.draw(c.Get(),rt.Get(),W,H,b,b,hud->camera,pair,0,&scene),"No name");
                c->CopyResource(read.Get(),dst.Get());
                D3D11_MAPPED_SUBRESOURCE m{};
                check(c->Map(read.Get(),0,D3D11_MAP_READ,0,&m),"Read moved picture");
                const auto* row=reinterpret_cast<const UINT*>(static_cast<const char*>(m.pData)+size_t(m.RowPitch)*(H/2));
                for(unsigned x=300;x<600;++x) {
                    const bool there=names ? ((row[x]>>8)&255)>128 : ((row[x]>>16)&255)>128;
                    if(there){edge[names]=int(x);break;}
                }
                c->Unmap(read.Get(),0);
            }
            std::printf("Head %+.0f mm: cover ends at %d, name starts at %d.\n",step*1000,edge[0],edge[1]);
            worst=std::max(worst,std::abs(edge[0]-edge[1]));
        }
        expect(worst<=1,"The cover of a name slides across the picture");
    }
    // More labels than one draw holds. The farthest stay away, all else shows.
    void tooMany(){
        auto hud=nameFrame();
        std::vector<UINT> art(960*hud->rows());
        for(unsigned i=0;i<HudDraw::mostLabels+8;++i) {
            const unsigned x=400+8*(i%20),y=230+6*(i/20);
            hud->labels.push_back(plate(x,y,x+6,y+4,100.f-.25f*i,Part::Art,x+3.f,y+4.f));
        }
        fill(art,400,540+230,560,540+290,0xff00ff00);
        const auto before=HudDraw::without.load();
        const auto pair=present(hud,art);
        expect(pair.names && HudDraw::without==before,"Too many labels lost the whole interface");
        const auto seen=look(narrow(),hud->camera,pair);
        unsigned shown=0;
        for(size_t i=0;i<hud->labels.size();++i) {
            const auto& a=hud->labels[i];
            const bool on=at(seen,a.left+3.f,a.top+2.f)==0x00ff00;
            shown+=on;
            expect(on==(i>=8),"Dropped a near label before a far one");
        }
        std::printf("Too many labels, %u of %u shown.\n",shown,unsigned(hud->labels.size()));
        auto none=sample;none.hud.reset();
        (void)draw.prepare(c.Get(),none,Settings{},hud->time+10);
        expect(HudDraw::without==before+1,"A refresh without a layout was not counted");
    }
    void minification(){
        // At half scale a one-pixel stripe should contribute the same
        // coverage on either phase, well below a pixel of head motion.
        std::vector<UINT> art(960*540);
        for(unsigned j=246;j<294;++j)for(unsigned i=400;i<560;i+=2)art[j*960+i]=0xffffffff;
        ComPtr<ID3D11Resource> image;
        sample.hudColor->GetResource(&image);
        c->UpdateSubresource(image.Get(),0,nullptr,art.data(),4*960,0);
        auto hud=std::make_shared<HudFrame>(*f);
        hud->labels={{400,246,560,294,4.f}};
        hud->labels[0].contact={480,270};
        sample.hud=hud;sample.info.cameraOnly=true;
        Settings s;s.gameHud=false;s.worldLabels=true;
        const auto pair=draw.prepare(c.Get(),sample,s,hud->time+10);
        unsigned lo=1024,hi=0;
        for(unsigned n=0;n<16;++n){
            auto e=pose(n*.0009f);
            e.right=e.up=W/480.f;e.left=e.down=-e.right;
            const unsigned value=eye(e,e,hud->camera,pair).center;
            lo=std::min(lo,value);hi=std::max(hi,value);
        }
        std::printf("Half-resolution label stripe, centre over 16 poses %u..%u.\n",lo,hi);
        // Linear half-coverage white over black encodes to ~188 per sRGB channel.
        expect(lo>=555 && hi<=573 && hi-lo<9,"Label strokes shimmer with subpixel motion");
    }
    void run() {
        auto prep=[&](uint64_t now=1202){return draw.prepare(c.Get(),sample,settings,now);};
        auto pair=prep();
        expect(pair.hud && pair.names && pair.image,"No UI pair");
        FrameInfo pointer=sample.info;
        pointer.mapped=true;pointer.grid.width=1920;pointer.grid.height=1080;
        pointer.grid.x=960.5f/1920;pointer.grid.y=1000.5f/1080;
        pointer.cursorX=.023f;pointer.cursorY=.27f;
        expect(pair.onControl(pointer) && pointer.cursorX==pointer.grid.x &&
               pointer.cursorY==pointer.grid.y && pair.over(pointer.cursorX,pointer.cursorY)==&pair.panel,
               "Looking down pulled the click away from its button");
        pointer.cursorX=-1;
        expect(!pair.onControl(pointer),"Hidden cursor resurfaced over skills after a drag");
        pointer.grid.x=440.5f/960;pointer.grid.y=232.5f/540;
        pointer.cursorX=.12f;pointer.cursorY=.3f;
        expect(!pair.onControl(pointer) && pointer.cursorX==.12f && pointer.cursorY==.3f,
               "A detached world label stole the physical mouse");
        pointer.cursorX=960.5f/1920;pointer.cursorY=1000.5f/1080;
        expect(pair.over(pointer.cursorX,pointer.cursorY) && !pair.control(pointer) && !pair.onControl(pointer),
               "Compensation projected a free world pointer onto the skill bar");
        const Eye le=pose(-.032f),re=pose(.032f);
        auto l=eye(le,le,f->camera,pair);
        auto r=eye(re,re,f->camera,pair);
        expect(!l.center && !r.center && l.skill.count>500 && r.skill.count>500 &&
               l.skill.cy()>H*.775f && l.skill.cy()<H*.84f && std::abs(l.skill.cy()-r.skill.cy())<.25f,
               "Skill row or center clearance");
        expect(l.nearName.count>20 && r.nearName.count>20 && l.farName.count>20 && r.farName.count>20,
               "Missing world labels");
        auto distance=[](const Color& left,const Color& right) {return left.cx()-right.cx();};
        const float nearD=distance(l.nearName,r.nearName),farD=distance(l.farName,r.farName);
        const float stereo=.064f*W/3.5f;
        expect(std::abs(nearD-stereo/2.25f)<1.1f && std::abs(farD-stereo/12.f)<1.1f && nearD>3*farD,
               "Labels used a common plane or swapped eyes");
        expect(std::abs(l.nearName.cy()-r.nearName.cy())<.1f,"Vertical mismatch");
        // Move the virtual observer independently of the recentered desk.
        auto moved=f->camera;moved.position[0]=.5f;
        auto m=eye(le,le,moved,pair);
        expect(m.nearName.count && m.farName.count && std::abs(m.skill.cx()-l.skill.cx())<.1f &&
               std::abs(l.nearName.cx()-m.nearName.cx()-W/3.5f*.5f/2.25f)<1.1f &&
               std::abs(l.farName.cx()-m.farName.cx()-W/3.5f*.5f/12.f)<1.1f,"Labels detached from the world");
        auto overlap=std::make_shared<HudFrame>(*f);
        // An older label overlaps the middle of the green name. Moving
        // the observer should still produce one copy at precisely 2.25 m.
        overlap->labels.insert(overlap->labels.begin(),{416,228,457,237,15.f});
        sample.hud=overlap;
        auto clipped=eye(le,le,moved,prep());
        expect(clipped.nearName.count==m.nearName.count &&
               std::abs(clipped.nearName.cx()-m.nearName.cx())<.05f,"Overlap drew the same glyph twice");
        sample.hud=f;pair=prep();
        auto turned=eye(pose(-.032f,0,-29.f),pose(-.032f,0,-29.f),f->camera,pair);
        expect(turned.skill.count>100 && turned.skill.cy()<l.skill.cy()-150,"Skill row followed a nod");
        settings.worldLabels=false;
        auto flat=eye(le,le,f->camera,prep());
        expect(!flat.nearName.count && !flat.farName.count && flat.skill.count==l.skill.count,
               "Disabled labels left duplicate text on the panel");
        settings.worldLabels=true;settings.gameHud=false;
        auto words=eye(le,le,f->camera,prep());
        expect(words.nearName.count==l.nearName.count && words.farName.count==l.farName.count && !words.skill.count,
               "World labels depended on flat HUD");
        settings.worldLabels=false;
        expect(!prep().image,"Disabled all UI");
        settings.gameHud=settings.worldLabels=true;
        expect(!prep(1199).image && !prep(1381).image && prep(1321).names,"Split HUD and label lifetime");
        f->decodedMs=1325;
        for(uint64_t now=1325;now<=1465;now+=20){
            auto held=prep(now);
            expect(held.image && held.names && eye(le,le,f->camera,held).nearName.count==l.nearName.count,
                   "Labels vanished while the coherent HUD was still available");
        }
        expect(!prep(1466).image,"Retained labels beyond the handoff");
        // Replay both observed startup gaps. One pair consumed an
        // already-pending new layout, the other only had the last one.
        f->decodedMs=f->time;
        sample.info.capturedMs=f->time;
        const auto resume=[&](uint64_t time) {
            auto delayed=prep(time);
            expect(delayed.displayOnly && delayed.image && delayed.names &&
                   !delayed.over(960.5f/1920,1000.5f/1080) &&
                   !sample.hud->current(time,sample.info.generation),"Expired HUD accepted input");
            auto a=eye(le,le,f->camera,delayed),b=eye(re,re,f->camera,delayed);
            expect(a.nearName.count==l.nearName.count && b.nearName.count==r.nearName.count &&
                   a.skill.count==l.skill.count && b.skill.count==r.skill.count,
                   "Missing name or skills on first pair after a stall");
            expect(!prep(time+1).image && !prep(time+20).image,"Repeated stale interface");
        };
        expect(prep().image,"Missing initial UI");
        resume(1575);
        // At 62 or 78 ms the packet was fresh, then both producers
        // stalled. The display missed less than one packet lifetime.
        expect(prep(1262).image,"Missing UI before 157 ms stall");
        resume(1419);
        expect(prep(1278).image,"Missing UI before 109 ms stall");
        resume(1387);
        expect(prep().image,"Missing repeated UI");
        auto newer=std::make_shared<HudFrame>(*f);
        ++newer->sequence;
        newer->decodedMs=newer->time=sample.info.capturedMs=1247;
        sample.hud=newer;
        resume(1575);
        expect(prep(1248).image,"Missing fresh UI");
        sample.hud=f;sample.info.capturedMs=f->time;
        expect(!prep(1500).image,"Rewound the UI after a stall");
        expect(prep().image && !prep(1601).image,"Unbounded stall");
        expect(prep().image,"Missing UI before interrupt");
        draw.interrupt();
        expect(!prep(1500).image,"Interrupted view retained UI");
        expect(prep().image,"Missing UI before map change");
        ++sample.info.generation;
        expect(!prep(1500).image,"Resumed across generation");
        --sample.info.generation;
        expect(prep().image,"Missing UI before game refresh");
        sample.info.capturedMs=1480;
        expect(!prep(1500).image,"Extended stale UI over a fresh game frame");
        sample.info.capturedMs=0;
        std::puts("PASS: One noninteractive pair with names and skills after stalls of 109 to 375 ms.");
        f->decodedMs=0;
        ++sample.info.generation;
        expect(!prep().image,"Different map drew previous labels");
        --sample.info.generation;sample.info.cameraOnly=false;
        expect(!prep().image,"Depth Mode double rendered the interface");
        std::printf("W=%u skill=%.1f%%, near/far disparity=%.2f/%.2f pixels.\n",W,100*l.skill.cy()/H,nearD,farD);
    }
};

// Run a second compute pass immediately after the HUD callback without
// rebinding anything. Merely checking the colour target misses failures
// that leave the next minimap black.
struct NextPass {
    ComPtr<ID3D11DeviceContext1> ctx;
    ComPtr<ID3D11ComputeShader> shader;
    ComPtr<ID3D11Texture2D> result,read;
    ComPtr<ID3D11UnorderedAccessView> dst;
    ComPtr<ID3D11Buffer> buffer;
    ComPtr<ID3D11SamplerState> sampler;
    UINT start{},count{};
    void bind(ID3D11Device* d,ID3D11DeviceContext* c,ID3D11ShaderResourceView* source) {
        check(c->QueryInterface(IID_PPV_ARGS(&ctx)),"Test context");
        constexpr char code[]=R"(
            cbuffer Window : register(b1) {uint stamp;}
            Texture2D<float> back : register(t8);
            SamplerState state : register(s0);
            RWTexture2D<uint> result : register(u1);
            [numthreads(1,1,1)]
            void main(){result[uint2(0,0)]=stamp + (back.SampleLevel(state,.01,0)>0 ? 1:0);}
        )";
        ComPtr<ID3DBlob> blob;
        check(D3DCompile(code,sizeof(code)-1,nullptr,nullptr,nullptr,"main","cs_5_0",0,0,&blob,nullptr),"Test shader");
        check(d->CreateComputeShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&shader),"Next pass shader");
        D3D11_TEXTURE2D_DESC t{};
        t.Width=t.Height=t.MipLevels=t.ArraySize=t.SampleDesc.Count=1;
        t.Format=DXGI_FORMAT_R32_UINT;t.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        check(d->CreateTexture2D(&t,nullptr,&result),"Next pass texture");
        check(d->CreateUnorderedAccessView(result.Get(),nullptr,&dst),"Next pass UAV");
        t.BindFlags=0;t.Usage=D3D11_USAGE_STAGING;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(d->CreateTexture2D(&t,nullptr,&read),"Next pass staging texture");
        D3D11_SAMPLER_DESC s{};
        s.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
        s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        s.ComparisonFunc=D3D11_COMPARISON_NEVER;s.MaxAnisotropy=1;
        check(d->CreateSamplerState(&s,&sampler),"Next pass sampler");
        UINT words[128]{};
        words[0]=101;words[64]=207;
        D3D11_BUFFER_DESC cb{};
        cb.ByteWidth=sizeof words;cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SUBRESOURCE_DATA data{words,0,0};
        check(d->CreateBuffer(&cb,&data,&buffer),"Next pass constants");
        D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
        if(SUCCEEDED(d->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS,&options,sizeof options))
            && options.ConstantBufferOffsetting){
            start=16;count=16;
            ctx->CSSetConstantBuffers1(1,1,buffer.GetAddressOf(),&start,&count);
        } else ctx->CSSetConstantBuffers(1,1,buffer.GetAddressOf());
        ctx->CSSetSamplers(0,1,sampler.GetAddressOf());
        ctx->CSSetShaderResources(8,1,&source);
        ctx->CSSetUnorderedAccessViews(1,1,dst.GetAddressOf(),nullptr);
        ctx->CSSetShader(shader.Get(),nullptr,0);
    }
    void verify() {
        ComPtr<ID3D11ComputeShader> bound;
        ctx->CSGetShader(&bound,nullptr,nullptr);
        expect(bound==shader,"HUD replaced the next pass's compute program");
        ctx->Dispatch(1,1,1);
        ctx->CopyResource(read.Get(),result.Get());
        D3D11_MAPPED_SUBRESOURCE data{};
        check(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&data),"Next pass readback");
        const UINT value=*static_cast<UINT*>(data.pData);
        ctx->Unmap(read.Get(),0);
        ctx->ClearState();
        expect(value==(start?208u:102u),"Next pass lost a view, sampler or constant-buffer range");
    }
};

// Exercise the actual capture API with world, HUD and window moments on
// one D3D11 immediate context. Glyph-shaped test marks deliberately sit on
// sky with tagged geometry BELOW them at several different ranges.
struct Scene {
    static constexpr UINT w=960,h=540;
    using Image=ComPtr<ID3D11Texture2D>;
    using Target=ComPtr<ID3D11RenderTargetView>;
    ID3D11Device* d;
    ID3D11DeviceContext* c;
    std::vector<UINT> art=std::vector<UINT>(w*h,0xff494949),mask=std::vector<UINT>(w*h,0);
    std::vector<float> z=std::vector<float>(w*h,1);
    struct Cue {unsigned x,y,colour; float distance;};
    // Text colours span other players, hostiles, objects, NPCs and damage.
    const Cue cues[5]{{247,150,0xffb9b816,8},{405,216,0xff2014ef,14},
                      {619,150,0xff29d9ff,20},{734,244,0xff1bc03b,25},{312,302,0xffffffff,4.5f}};
    Image create(const void* data,DXGI_FORMAT format,Target* target=nullptr,ComPtr<ID3D11ShaderResourceView>* view=nullptr) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=w;desc.Height=h;desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Format=format;
        desc.BindFlags=(target?UINT(D3D11_BIND_RENDER_TARGET):0u)|
                       (view?UINT(D3D11_BIND_SHADER_RESOURCE):0u);
        D3D11_SUBRESOURCE_DATA start{data,4*w,0};
        Image tex;
        check(d->CreateTexture2D(&desc,&start,&tex),"Scene test texture");
        if(target)check(d->CreateRenderTargetView(tex.Get(),nullptr,target->GetAddressOf()),"Scene test target");
        if(view)check(d->CreateShaderResourceView(tex.Get(),nullptr,view->GetAddressOf()),"Scene test view");
        return tex;
    }
    void text(unsigned x,unsigned y,UINT color,bool digits=false) {
        int wide=digits?16:33;
        for(int j=-9;j<=8;++j) for(int i=-wide;i<wide;++i){
            const int col=(i+wide)%8;
            if(col==7)continue;
            const bool lit=j>=-7 && j<7 && (col==1 || col==2 || (col<6 && (j==-6 || j==0 || j==5)));
            art[(y+j)*w+x+i]=lit?color:0xff020202;
        }
    }
    void actorBelow(unsigned x,unsigned y,float distance,bool tagged) {
        for(unsigned j=y+17;j<std::min(h,y+60);++j)for(unsigned i=x-8;i<x+9;++i){
            z[j*w+i]=distance/1000;
            if(tagged)mask[j*w+i]=5u<<24;
        }
    }
    // Class art behind the skill bar: tongues of flame with soft edges and
    // varying colour, a glow, a tinted panel, icons on top. Recover the
    // opacity, then move the world and compare with the true picture.
    void softArt() {
        Target start,hud,full;
        const auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
        const auto hash=[](int x,int y){unsigned n=unsigned(x)*374761393u+unsigned(y)*668265263u;n=(n^(n>>13))*1274126177u;return float((n^(n>>16))&0xffff)/65535.f;};
        const auto value=[&](float x,float y){
            const int i=int(std::floor(x)),j=int(std::floor(y));float u=x-i,v=y-j;
            u=u*u*(3-2*u);v=v*v*(3-2*v);
            return (hash(i,j)*(1-u)+hash(i+1,j)*u)*(1-v)+(hash(i,j+1)*(1-u)+hash(i+1,j+1)*u)*v;
        };
        const auto ground=[&](unsigned x,unsigned y,int k){
            const float n=.45f*value(x/23.f+k,y/19.f)+.35f*value(x/6.f,y/5.f+k)+.2f*value(x/2.1f+9*k,y/1.9f);
            return std::clamp((k==0?.18f:k==1?.32f:.12f)+.42f*(n-.3f),0.f,1.f);
        };
        std::vector<float> alpha(w*h),ink(3*w*h);
        for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x) {
            float a=0,c[3]{};
            const auto over=[&](float r,float g,float b,float o){const float v[3]{r,g,b};for(int k=0;k<3;++k)c[k]=v[k]*o+c[k]*(1-o);a=o+a*(1-o);};
            if(y>330 && y<520 && x>200 && x<760) {
                const float n=value(x/34.f,y/46.f)*.6f+value(x/11.f,y/17.f)*.4f;
                const float t=std::clamp((y-335.f-60*value(x/27.f,3))/110.f,0.f,1.f);
                const float side=std::clamp(std::min(x-200.f,760.f-x)/40.f,0.f,1.f);
                over(.85f*(.5f+n),.35f*(.4f+n),.45f*(1.2f-n),std::clamp(1.3f*t-.9f*(1-n),0.f,1.f)*side*.9f);
            }
            if(x>60 && x<180 && y>60 && y<140)over(.06f,.05f,.09f,.5f*std::min(1.f,std::min({x-60.f,180.f-x,y-60.f,140.f-y})/16.f));
            for(int i=0;i<6;++i)if(x>=unsigned(270+i*74) && x<unsigned(322+i*74) && y>=440 && y<492) {
                const float n=value(x/7.f+i,y/7.f);over(.2f+.6f*n,.25f+.5f*(1-n),.1f*i+.3f*n,1);
            }
            alpha[y*w+x]=a;for(int k=0;k<3;++k)ink[3*(y*w+x)+k]=c[k];
        }
        const auto paint=[&](bool art_) {
            for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x) {
                UINT v=0xff000000;
                for(int k=0;k<3;++k) {
                    float b=std::round(255*ground(x,y,k))/255;
                    if(art_)b=ink[3*(y*w+x)+k]+b*(1-alpha[y*w+x]);
                    v|=UINT(std::lround(255*std::clamp(b,0.f,1.f)))<<(8*k);
                }
                art[y*w+x]=v;
            }
        };
        paint(false);create(art.data(),format,&start);
        paint(true);create(art.data(),format,&hud);create(art.data(),format,&full);
        ComPtr<ID3D11ShaderResourceView> linear;
        create(z.data(),DXGI_FORMAT_R32_FLOAT,nullptr,&linear);
        good_render::Camera cam{};cam.front[2]=1;cam.up[1]=1;cam.fov=1.1f;cam.aspect=float(w)/h;
        good_render::Moment m{};m.context=c;m.camera=&cam;m.linear_depth=linear.Get();m.z_far=1000;m.width=w;m.height=h;
        Bridge bridge;HudExtract extract;
        for(unsigned i=0;i<36 && !extract.counts().ready;++i){
            c->OMSetRenderTargets(1,start.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_WORLD_FINISHED;bridge.onWorld(m);extract.observe(m,bridge,1000+i);
            c->OMSetRenderTargets(1,hud.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_BEFORE_WINDOWS;extract.observe(m,bridge,1000+i);
            c->OMSetRenderTargets(1,full.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_UI_FINISHED;extract.observe(m,bridge,1000+i);
            c->Flush();Sleep(1);
        }
        c->OMSetRenderTargets(0,nullptr,nullptr);
        const auto latest=extract.current(1040,bridge.generation());
        expect(latest.color && latest.layout,"No capture of soft art");
        D3D11_TEXTURE2D_DESC desc{};latest.color->GetDesc(&desc);
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        Image read;check(d->CreateTexture2D(&desc,nullptr,&read),"Art transfer");
        c->CopyResource(read.Get(),latest.color);
        D3D11_MAPPED_SUBRESOURCE data{};check(c->Map(read.Get(),0,D3D11_MAP_READ,0,&data),"Art read");
        const auto pixel=[&](unsigned x,unsigned y){return reinterpret_cast<const UINT*>(static_cast<const uint8_t*>(data.pData)+data.RowPitch*y)[x];};
        double wrong=0,opacity=0,solid=0,seam=0,inside=0;unsigned n=0,solidN=0,seams=0,others=0,bad=0;
        const unsigned extra=latest.layout->extraRows;
        const auto at=[&](unsigned x,unsigned y,int k){
            // Compose the two rows like the headset does.
            const UINT low=pixel(x,y),high=extra && y+extra>=h ? pixel(x,y+extra):0;
            const float ha=(high>>24)/255.f,a=(low>>24)/255.f;
            if(k==3)return ha+a*(1-ha);
            return ((high>>(8*k))&255)/255.f+((low>>(8*k))&255)/255.f*(1-ha);
        };
        for(unsigned y=40;y<530;++y)for(unsigned x=40;x<800;++x) {
            const float a=alpha[y*w+x],got=at(x,y,3);
            if(a<=0 && got<=0)continue;
            float error=0;
            for(int k=0;k<3;++k) {
                const float moved=ground((x+137)%w,(y+211)%h,k);
                error=std::max(error,std::abs(at(x,y,k)+moved*(1-got)-ink[3*(y*w+x)+k]-moved*(1-a)));
            }
            wrong+=error;opacity+=std::abs(got-a);++n;bad+=error>.1f;
            if(a>.999f) {solid+=error;++solidN;}
            const float jump=std::abs((at(x+1,y,3)-alpha[y*w+x+1])-(got-a));
            if(x%4==3) {seam+=jump;++seams;} else {inside+=jump;++others;}
        }
        c->Unmap(read.Get(),0);
        const double ratio=(seam/seams)/std::max(1e-6,inside/others);
        std::printf("Soft art, %u texels. Picture error %.4f, opacity error %.4f, icons %.4f, visibly wrong %.2f%%, block seams %.2f of 1.\n",
                    n,wrong/n,opacity/n,solid/solidN,100.*bad/n,ratio);
        expect(wrong/n<.013 && solid/solidN<.012 && bad*50<n && ratio<1.35,"Translucent art lost its shape or shows blocks");
    }
    // The tracked quest: a faint coloured backing over smooth sky with white
    // lettering on it. The backing beside a letter is as faint as the backing
    // between the lines, not a solid patch of the flat picture's sky.
    void tintedText() {
        Target start,hud,full;
        const auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
        const float sky[3]{.09f,.35f,.57f},tint[3]{.42f,.46f,.18f},strength=.22f;
        const auto boxed=[&](unsigned x,unsigned y){return x>=200 && x<520 && y>=100 && y<220;};
        // Strokes two texels wide, six apart, in rows of text twelve high.
        const auto letter=[&](unsigned x,unsigned y){return boxed(x,y) && x>=216 && x<504 && (y-100)%20>=4 && (y-100)%20<16 && ((x+y/20)%6<2 || (y-100)%20==9);};
        const auto paint=[&](bool art_) {
            for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x) {
                UINT v=0xff000000;
                for(int k=0;k<3;++k) {
                    float b=sky[k]+.02f*float(y)/h;
                    if(art_ && boxed(x,y))b=letter(x,y)?1.f:tint[k]*strength+b*(1-strength);
                    v|=UINT(std::lround(255*std::clamp(b,0.f,1.f)))<<(8*k);
                }
                art[y*w+x]=v;
            }
        };
        paint(false);create(art.data(),format,&start);
        paint(true);create(art.data(),format,&hud);create(art.data(),format,&full);
        ComPtr<ID3D11ShaderResourceView> linear;
        create(z.data(),DXGI_FORMAT_R32_FLOAT,nullptr,&linear);
        good_render::Camera cam{};cam.front[2]=1;cam.up[1]=1;cam.fov=1.1f;cam.aspect=float(w)/h;
        good_render::Moment m{};m.context=c;m.camera=&cam;m.linear_depth=linear.Get();m.z_far=1000;m.width=w;m.height=h;
        Bridge bridge;HudExtract extract;
        for(unsigned i=0;i<36 && !extract.counts().ready;++i){
            c->OMSetRenderTargets(1,start.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_WORLD_FINISHED;bridge.onWorld(m);extract.observe(m,bridge,1000+i);
            c->OMSetRenderTargets(1,hud.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_BEFORE_WINDOWS;extract.observe(m,bridge,1000+i);
            c->OMSetRenderTargets(1,full.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_UI_FINISHED;extract.observe(m,bridge,1000+i);
            c->Flush();Sleep(1);
        }
        c->OMSetRenderTargets(0,nullptr,nullptr);
        const auto latest=extract.current(1040,bridge.generation());
        expect(latest.color && latest.layout,"No capture of tinted text");
        D3D11_TEXTURE2D_DESC desc{};latest.color->GetDesc(&desc);
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        Image read;check(d->CreateTexture2D(&desc,nullptr,&read),"Tint transfer");
        c->CopyResource(read.Get(),latest.color);
        D3D11_MAPPED_SUBRESOURCE data{};check(c->Map(read.Get(),0,D3D11_MAP_READ,0,&data),"Tint read");
        const auto opacity=[&](unsigned x,unsigned y){return (reinterpret_cast<const UINT*>(static_cast<const uint8_t*>(data.pData)+data.RowPitch*y)[x]>>24)/255.f;};
        double beside=0,between=0,letters=0;unsigned besideN=0,solidBeside=0,betweenN=0,lettersN=0;
        for(unsigned y=104;y<216;++y)for(unsigned x=220;x<500;++x) {
            const float got=opacity(x,y);
            if(letter(x,y)) {letters+=got;++lettersN;continue;}
            // A block of four by four that holds a letter, or none in reach.
            bool shared=false,reach=false;
            for(unsigned v=y&~3u;v<(y&~3u)+4;++v)for(unsigned u=x&~3u;u<(x&~3u)+4;++u)shared=shared || letter(u,v);
            for(int v=-2;v<=2;++v)for(int u=-2;u<=2;++u)reach=reach || letter(x+u,y+v);
            if(shared) {beside+=got;++besideN;solidBeside+=got>.6f;}
            else if(!reach) {between+=got;++betweenN;}
        }
        c->Unmap(read.Get(),0);
        std::printf("Tinted backing of strength %.2f under lettering: opacity beside a letter %.3f (%u texels, %.1f%% over 0.6), between the lines %.3f (%u), letters %.3f.\n",
                    strength,beside/std::max(1u,besideN),besideN,100.*solidBeside/std::max(1u,besideN),
                    between/std::max(1u,betweenN),betweenN,letters/std::max(1u,lettersN));
        expect(besideN>2000 && lettersN>2000,"The tinted text holds no letters");
        expect(letters/lettersN>.9,"Letters on a tinted backing lost their opacity");
        expect(beside/besideN<.45 && solidBeside*10<besideN,"A faint backing came out solid beside its letters");
    }
    // Go through the same interception, asynchronous read, coverage votes,
    // transform reconstruction and publication as a live game frame. No
    // test-only assignment of the height field or the decoded rectangles.
    void nativeDetails(bool flatText,bool cross=false) {
        const auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
        Target game,desk,window;
        create(art.data(),format,&game);
        auto patch=[&](unsigned l,unsigned t,unsigned r,unsigned b,UINT ink){
            for(unsigned y=t;y<b;++y)std::fill(art.data()+w*y+l,art.data()+w*y+r,ink);
        };
        patch(448,460,512,524,0xff1717eb);
        patch(856,416,960,520,0xff696458);   // compass
        patch(872,432,904,464,0xff191811);   // marker outline
        patch(876,436,900,460,0xfff6b110);   // marker body
        patch(864,472,952,476,0xffeeeeee);   // road
        create(art.data(),format,&desk);
        patch(94,80,540,406,0xff161418);
        auto output=create(art.data(),format,&window);
        for(int i=-2;i<=4;++i)patch(143,186+44*i,175,218+44*i,0xffaabbaa);
        for(int j=0;j<3;++j)for(int i=0;i<4;++i)
            patch(220+47*i,174+47*j,264+47*i,218+47*j,0xff508953);
        Image resolve;
        Target full;
        if(cross){
            auto bgra=art;
            for(auto& px:bgra)px=(px&0xff00ff00u)|((px&255)<<16)|((px>>16)&255);
            resolve=create(bgra.data(),DXGI_FORMAT_B8G8R8A8_UNORM,&full);
        }
        ComPtr<ID3D11ShaderResourceView> linear;
        create(z.data(),DXGI_FORMAT_R32_FLOAT,nullptr,&linear);
        good_render::Camera cam{};cam.front[2]=1;cam.up[1]=1;cam.fov=1.1f;cam.aspect=float(w)/h;
        good_render::Moment m{};m.context=c;m.camera=&cam;m.linear_depth=linear.Get();m.z_far=1000;m.width=w;m.height=h;
        Bridge bridge;
        HudExtract extract;
        const D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
        c->RSSetViewports(1,&vp);c->RSSetState(nullptr);
        PlateDraws draws{d,c};
        auto quad=[&](int l,int t,int dx,int dy,int iw,int ih,bool map=false){
            draws.send(Part::Fill,sprite(Part::Fill,l,t,dx,dy,l,t+dy,0),map,false,iw,ih);
        };
        for(unsigned i=0;i<36 && !extract.counts().ready;++i){
            auto mark=[&](const Target& view,auto stage){
                c->OMSetRenderTargets(1,view.GetAddressOf(),nullptr);
                m.moment=stage;
                if(stage==good_render::MOMENT_WORLD_FINISHED)bridge.onWorld(m);
                extract.observe(m,bridge,1000+i,{},true,flatText);
            };
            mark(game,good_render::MOMENT_WORLD_FINISHED);
            c->OMSetRenderTargets(1,desk.GetAddressOf(),nullptr);
            quad(856,416,104,104,256,256,true);
            for(int side:{74,64,74,64})quad(480-side/2,492-side/2,side,side,128,128);
            mark(desk,good_render::MOMENT_BEFORE_WINDOWS);
            c->OMSetRenderTargets(1,window.GetAddressOf(),nullptr);
            quad(138,84,42,96,512,64);quad(138,224,42,180,512,64);
            quad(98,180,82,44,1024,1024);
            mark(window,good_render::MOMENT_UI_FINISHED);
            expect(extract.awaitingGame(),"Tab rail failed to defer the window");
            for(int n=-2;n<=4;++n)quad(143,186+44*n,32,32,32,32);
            for(int j=0;j<3;++j)for(int u=0;u<4;++u)
                quad(220+47*u,174+47*j,44,44,128,128);
            if(cross){
                // Finish the native window, then resolve through a separate
                // fullscreen surface. No native controls are drawn on it.
                c->OMSetRenderTargets(1,full.GetAddressOf(),nullptr);
                HudQuads::boundary(c,3);
            }
            c->OMSetRenderTargets(0,nullptr,nullptr);
            c->UpdateSubresource(output.Get(),0,nullptr,art.data(),4*w,0);
            extract.endGame(cross?resolve.Get():output.Get(),bridge,1000+i);
            c->Flush();Sleep(1);
        }
        auto result=extract.current(1040,bridge.generation());
        expect(result.layout && result.color,"No control snapshot");
        if(cross)expect(extract.counts().tailSeparate && extract.counts().tailReordered,
                        "Never exercised the separately resolved window");
        const auto& f=*result.layout;
        const auto* n=f.detail.count;
        std::printf("Native controls. Flat %u, globe %u, symbols %u, tabs %u, slots %u.\n",
                    unsigned(flatText),n[0],n[1],n[2],n[3]);
        expect(n[0]==1 && n[1]==1 && n[2]==1 && n[3]==12,"Lost native controls in transfer");
        const auto at=[&](float x,float y){return f.contactScale(x/w,y/h);};
        expect(at(480,492)<1 && at(888,448)<1 && at(159,202)<1 && at(242,196)<1,
               "Lost native control contact");
        expect(at(159,246)==1 && at(890,474)==1 && at(460,310)==1,"Raised a neighboring element");
    }
    enum class End { Same, Different, Swizzle, Missing, Size, Format, Foreign, Ordinary, Cleared, Unrelated };
    void lateIcons(bool flatText,Fixture& eyes,End kind=End::Same) {
        // The ordinary and fallback cases put all icons in the early frame,
        // then overwrite that target. The headset must not need its address
        // (or an earlier frame) to show the controls.
        const bool current=kind==End::Same || kind==End::Different || kind==End::Swizzle;
        const bool ordinary=kind==End::Ordinary;
        // The native Hero control paints its dark backing first, then
        // resumes painting icons AFTER the service's UI_FINISHED marker.
        // The host draws its overlays later still. Only include the middle.
        const auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
        Target game,desk,window;
        create(art.data(),format,&game);
        text(441,491,0xff2211ff);
        create(art.data(),format,&desk);
        for(unsigned y=104;y<377;y++)for(unsigned x=304;x<739;x++)art[y*w+x]=0xff101010;
        auto output=create(art.data(),format,&window);
        auto partial=art;
        for(unsigned i=0;i<7;i++)for(unsigned y=0;y<19;y++)for(unsigned x=0;x<18;x++)
            art[(124+30*i+y)*w+314+x]=0xfffcfcfc;
        auto complete=art;
        // A red witness distinguishes an SRV format conversion from a
        // byte-for-byte copy between incompatible R8 and B8 resources.
        for(unsigned y=124;y<143;++y)for(unsigned x=338;x<356;++x)complete[y*w+x]=0xff2110ff;
        if(!current)partial=complete;
        Image presented;
        ComPtr<ID3D11Device> foreign;
        if(kind==End::Foreign){
            check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
                                    &foreign,nullptr,nullptr),"Other game device");
        }
        if(kind==End::Same)presented=output;
        else if(kind!=End::Missing && !ordinary){
            D3D11_TEXTURE2D_DESC pd{};output->GetDesc(&pd);
            if(kind==End::Size)--pd.Width;
            if(kind==End::Format)pd.Format=DXGI_FORMAT_R10G10B10A2_UNORM;
            if(kind==End::Swizzle) {
                pd.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
                for(auto& v:complete)v=(v&0xff00ff00u)|((v&255u)<<16)|((v>>16)&255u);
            }
            check((foreign?foreign.Get():d)->CreateTexture2D(&pd,nullptr,&presented),"Distinct presentation");
            if(kind==End::Cleared || kind==End::Unrelated) {
                // Same dimensions, format and device can still carry a
                // cleared or unrelated game image. Protect the earlier UI.
                std::vector<UINT> foreignPixels(w*h,0xff000000);
                if(kind==End::Unrelated)for(size_t i=0;i<foreignPixels.size();++i)
                    foreignPixels[i]|=UINT((i*0x9e3779b9u)&0xffffffu);
                c->UpdateSubresource(presented.Get(),0,nullptr,foreignPixels.data(),4*w,0);
            }
        }
        for(unsigned y=0;y<19;y++)for(unsigned x=0;x<180;x++)art[(132+y)*w+234+x]=0xff44ea33;
        ComPtr<ID3D11ShaderResourceView> linear;
        create(z.data(),DXGI_FORMAT_R32_FLOAT,nullptr,&linear);
        good_render::Camera cam{};cam.front[2]=1;cam.up[1]=1;cam.fov=1.1f;cam.aspect=float(w)/h;
        good_render::Moment m{};m.context=c;m.camera=&cam;m.linear_depth=linear.Get();m.z_far=1000;m.width=w;m.height=h;
        Bridge bridge;
        HudExtract extract;
        const D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
        c->RSSetViewports(1,&vp);c->RSSetState(nullptr);
        auto begin=[&](unsigned now,bool any){
            c->OMSetRenderTargets(1,game.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_WORLD_FINISHED;bridge.onWorld(m);
            extract.observe(m,bridge,now,{},true,flatText);
            c->OMSetRenderTargets(1,desk.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_BEFORE_WINDOWS;extract.observe(m,bridge,now,{},true,flatText);
            c->UpdateSubresource(output.Get(),0,nullptr,partial.data(),4*w,0);
            c->OMSetRenderTargets(1,window.GetAddressOf(),nullptr);
            HudQuads::boundary(c,24); // incidental geometry also occurs on a bare desk
            if(any)PlateDraws{d,c}.send(Part::Fill,sprite(Part::Fill,304,104,435,273,304,377,0));
            m.moment=good_render::MOMENT_UI_FINISHED;extract.observe(m,bridge,now,{},true,flatText);
            // Only armed windows queue work. Under driver back-pressure
            // there can also be no free asynchronous slot this frame.
            if(!any || now<1000)expect(any==extract.awaitingGame(),"Wrong control finish path");
            c->OMSetRenderTargets(0,nullptr,nullptr);
        };
        begin(400,true);bridge.discardWorld();
        expect(!extract.endGame(output.Get(),bridge,402),"Accepted a removed world");
        begin(500,true);expect(!extract.endGame(output.Get(),bridge,681),"Kept an expired interval");
        begin(850,true);bridge.reset();
        expect(!extract.endGame(output.Get(),bridge,852),"Accepted across scene reset");
        begin(900,true);extract.finish();
        expect(!extract.counts().submitted,"Stale UI escaped");
        expect(!extract.awaitingGame() && !extract.endGame(output.Get(),bridge,901),"Carried stale window");
        // Keep alternating buffers live long enough to cycle every
        // readback slot. A single successful picture cannot pass a dropout.
        const unsigned rounds=kind==End::Same?3:36;
        c->CSSetShaderResources(11,1,linear.GetAddressOf());
        for(unsigned i=0;i<36 && (i<rounds || !extract.counts().ready);++i) {
            begin(1000+i,!ordinary);
            if(current)c->UpdateSubresource(presented.Get(),0,nullptr,complete.data(),4*w,0);
            else c->UpdateSubresource(output.Get(),0,nullptr,art.data(),4*w,0);
            if(!ordinary && extract.awaitingGame())
                expect(extract.endGame(presented.Get(),bridge,1000+i),"No current HUD submitted");
            c->UpdateSubresource(output.Get(),0,nullptr,art.data(),4*w,0);
            expect(!extract.endGame(output.Get(),bridge,1000+i),"Duplicated add-on menus");
            ComPtr<ID3D11ShaderResourceView> existing;
            c->CSGetShaderResources(11,1,&existing);
            expect(existing.Get()==linear.Get(),"Overwrote game compute bindings");
            c->Flush();Sleep(1);
        }
        const auto src=extract.current(1040,bridge.generation());
        const auto counters=extract.counts();
        std::printf("Window handoff %u. Submitted %u of %u, ready %u, compared %u, excluded %u.\n",
                    unsigned(kind),counters.submitted,counters.ui-4,counters.ready,counters.lateWindows,counters.lostWindows);
        const bool offered=current || kind==End::Cleared || kind==End::Unrelated;
        expect(counters.lostWindows==3 && counters.tailExpired==3 && counters.rejected==0,
               "Lost a current HUD or accepted a stale one");
        expect(counters.submitted==counters.directHud+counters.lateWindows+counters.savedHud,
               "Queued a HUD twice");
        if(ordinary)expect(counters.directHud && !counters.savedHud,"Incidental geometry deferred a HUD");
        if(!ordinary && !offered)expect(counters.savedHud && !counters.directHud,"Missing the early backup");
        if(kind!=End::Same)expect(counters.ready>1 && src.layout && src.layout->sequence>3,
                                  "Stuck on a single fallback frame");
        if(kind==End::Missing)expect(counters.tailAbsent==counters.savedHud,"Missing image handling");
        if(kind==End::Foreign)expect(counters.tailDevice==counters.savedHud,"Mixed devices");
        if(kind==End::Size)expect(counters.tailShape==counters.savedHud,"Mixed sizes");
        if(kind==End::Format)expect(counters.tailFormat==counters.savedHud,"Mixed unsupported formats");
        expect(src.layout && src.color && src.layout->lowerWindow && (counters.lateWindows!=0)==offered,
               "Lost the window with late icons");
        expect(src.layout->flatText==flatText && (!flatText || src.layout->labels.empty()),
               "Wrong name state on the completed desktop");
        D3D11_TEXTURE2D_DESC desc{};src.color->GetDesc(&desc);
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        Image read;
        check(d->CreateTexture2D(&desc,nullptr,&read),"Icon transfer");c->CopyResource(read.Get(),src.color);
        D3D11_MAPPED_SUBRESOURCE data{};
        check(c->Map(read.Get(),0,D3D11_MAP_READ,0,&data),"Icon read");
        const auto* red=static_cast<const BYTE*>(data.pData)+(132+src.layout->extraRows)*data.RowPitch+346*4;
        expect(red[0]>210 && red[2]<60,"HUD channels interchanged");
        for(unsigned i=0;i<7;i++){
            const auto* p=static_cast<const BYTE*>(data.pData)+(132+30*i+src.layout->extraRows)*data.RowPitch+322*4;
            expect(p[0]>221 && p[1]>221 && p[2]>221 && p[3]>221,"An icon was missing or covered by host ink");
        }
        c->Unmap(read.Get(),0);
        // Verify the complete output, not just the source atlas. The
        // synthetic column is the only white content, so a row cluster
        // cannot be supplied by the empty panel or by an add-on menu.
        desc.Usage=D3D11_USAGE_DEFAULT;desc.CPUAccessFlags=0;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        Image atlas;
        check(d->CreateTexture2D(&desc,nullptr,&atlas),"Late icons atlas");
        c->CopyResource(atlas.Get(),src.color);
        Sample packet{};
        packet.hud=src.layout;
        packet.info.width=w;packet.info.height=h;
        packet.info.generation=packet.hud->generation;
        packet.info.capturedMs=packet.hud->time;
        packet.info.camera=cam;packet.info.lens={1.f,float(h)/w};
        packet.info.zFar=m.z_far;
        check(d->CreateShaderResourceView(atlas.Get(),nullptr,&packet.hudColor),"Late icons view");
        packet.depth=linear;
        packet.color=packet.world=packet.hudColor;
        Settings prefs;
        prefs.hud=prefs.gameHud=true;
        prefs.depthLayout.worldLabels=prefs.worldLabels=!flatText;
        for(bool depth:{false,true}) {
            if(!depth && flatText)continue; // This source policy applies only to Depth.
            packet.info.cameraOnly=!depth;
            Eye desk[]{pose(-.032f),pose(.032f)};
            Theater room;
            expect(room.fit(desk[0],desk[1],prefs.worldScale,float(w)/h,prefs.depthLayout),"Late icons room");
            const auto pair=eyes.draw.prepare(c,packet,prefs,1040,depth?&room:nullptr);
            expect(pair.hud && pair.image && !pair.displayOnly,"Lost Hero view");
            for(unsigned side=0;side<2;++side){
                const auto& eye=depth?room.eyes[side]:desk[side];
                auto rgba=eyes.look(eye,cam,pair);
                unsigned rows=0,run=0;
                for(unsigned y=0;y<H;++y){
                    unsigned ink=0;
                    for(unsigned x=0;x<W;++x){
                        const auto p=rgba[y*W+x];
                        ink+=(p&255)>210 && ((p>>8)&255)>210 && ((p>>16)&255)>210;
                    }
                    if(ink>=3)++run;
                    else {rows+=run>=3;run=0;}
                }
                rows+=run>=3;
                std::printf("Late controls. Theater %u, flat lettering %u, eye %u, rows %u.\n",
                            unsigned(depth),unsigned(flatText),side,rows);
                expect(rows==7,"Lost or merged a Hero icon in one eye");
            }
        }
        if(ordinary)begin(1041,false);
    }
    void confirmation(bool late,bool controls,bool unrelated=false,Fixture* eyes=nullptr) {
        // Draw a textured scene, a skill strip, then a modal dimmer and
        // its buttons. Verify both possible sides of BEFORE_WINDOWS.
        Target start,hud,full;
        const auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
        for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++)
            art[y*w+x]=0xff000000 | ((x%101+80)<<16) | ((y%105+60)<<8) | (x%103+92);
        auto bg=create(art.data(),format,&start);
        if(late)text(440,500,0xff2211ff);
        if(late)create(art.data(),format,&hud);
        for(auto& p:art)p=unrelated?0xff9832e7:0xff000000|((p&0xfefefe)>>1);
        if(controls) {
            for(unsigned y=211;y<321;y++)for(unsigned x=300;x<660;x++)
                art[y*w+x]=0xff1c1b19;
            text(447,235,0xffffffff);
            text(405,286,0xff38d3fc);text(530,286,0xff38d3fc);
        }
        if(!late)create(art.data(),format,&hud);
        create(art.data(),format,&full);
        ComPtr<ID3D11ShaderResourceView> linear;
        create(z.data(),DXGI_FORMAT_R32_FLOAT,nullptr,&linear);
        good_render::Camera cam{};cam.front[2]=1;cam.up[1]=1;cam.fov=1.1f;cam.aspect=float(w)/h;
        good_render::Moment m{};m.context=c;m.camera=&cam;m.linear_depth=linear.Get();m.z_far=1000;m.width=w;m.height=h;
        Bridge bridge;
        HudExtract extract;
        for(unsigned i=0;i<36 && !extract.counts().ready && !extract.counts().rejected;++i){
            c->OMSetRenderTargets(1,start.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_WORLD_FINISHED;bridge.onWorld(m);
            extract.observe(m,bridge,1000+i);
            c->OMSetRenderTargets(1,hud.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_BEFORE_WINDOWS;extract.observe(m,bridge,1000+i);
            c->OMSetRenderTargets(1,full.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_UI_FINISHED;extract.observe(m,bridge,1000+i);
            c->Flush();Sleep(1);
        }
        c->OMSetRenderTargets(0,nullptr,nullptr);
        const auto latest=extract.current(1040,bridge.generation());
        if(!controls || unrelated) {
            expect(!latest.layout && extract.counts().rejected,"A plain fade or unrelated scene became a dialog");
            return;
        }
        expect(latest.color && latest.layout && latest.layout->modal && extract.counts().modals,
               "A real dimmer and buttons erased the interface");
        expect(latest.layout->over(405.f/w,286.f/h)==HudPlane::Panel &&
               latest.layout->over(.02f,.95f)==HudPlane::Panel,"Ground target leaked through modal UI");
        {
            const auto& relief=latest.layout->relief;
            const auto& a=relief.regions[0];
            const auto profile=latest.layout->profile();
            expect(relief.count==1 && a.l==300 && a.r==660 &&
                   a.t>=208 && a.t<=212 && a.b>=320 && a.b<=324 &&
                   a.rise==(late?relief.dialogRise:-relief.dialogRise),
                   "Confirmation relief missed the prompt or chose its other page");
            expect(profile.scale(405.f/w,286.f/h)<1 && profile.scale(530.f/w,286.f/h)<1 &&
                   profile.scale(82.f/w,92.f/h)==1 && profile.scale(440.f/w,500.f/h)==1,
                   "Confirmation relief missed the buttons or lifted the scrim or skill strip");
        }
        if(eyes)eyes->checkPanels(latest,true);
        D3D11_TEXTURE2D_DESC desc{};latest.color->GetDesc(&desc);
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        Image read;
        check(d->CreateTexture2D(&desc,nullptr,&read),"Dialog transfer");
        c->CopyResource(read.Get(),latest.color);
        D3D11_MAPPED_SUBRESOURCE data{};
        check(c->Map(read.Get(),0,D3D11_MAP_READ,0,&data),"Dialog read");
        auto pixel=[&](unsigned x,unsigned y){
            const auto* bytes=static_cast<const uint8_t*>(data.pData);
            return reinterpret_cast<const UINT*>(bytes+data.RowPitch*y)[x];
        };
        unsigned buttons=0;
        for(unsigned y=275;y<300;++y)for(unsigned x=360;x<570;++x)
            buttons+=(pixel(x,y+(late?h:0))&255)>200;
        const UINT alpha=pixel(82,92+(late?h:0))>>24;
        c->Unmap(read.Get(),0);
        printf("Dialog %s, %u bright button pixels, dimmer %u/255.\n",late?"late":"base",buttons,alpha);
        expect(buttons>190 && alpha>=118 && alpha<=145,"Dialog controls vanished or dimmer hid the world");
    }
    void combat(bool readable,bool gap) {
        Target start,ui;
        const auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
        std::fill(art.begin(),art.end(),0xff000000);
        auto bg=create(art.data(),format,&start);
        ComPtr<ID3D11ShaderResourceView> source,linear;
        auto output=create(art.data(),format,&ui,readable?std::addressof(source):nullptr);
        auto depth=create(z.data(),DXGI_FORMAT_R32_FLOAT,nullptr,&linear);
        good_render::Camera cam{};cam.front[2]=1;cam.up[1]=1;cam.fov=1.1f;cam.aspect=float(w)/h;
        good_render::Moment m{};m.context=c;m.camera=&cam;
        m.linear_depth=linear.Get();m.z_far=1000;m.width=w;m.height=h;
        Bridge bridge;
        HudExtract extract;
        PlateDraws draws{d,c};
        // The fixture paints via UpdateSubresource. A compute invocation
        // in this interval can only come from the in-draw observer.
        D3D11_QUERY_DESC query{D3D11_QUERY_PIPELINE_STATISTICS,0};
        ComPtr<ID3D11Query> work;
        check(d->CreateQuery(&query,&work),"Combat pipeline query");
        HudSource latest;
        auto paint=[&](unsigned x,unsigned y,unsigned width,unsigned height,UINT rgba){
            D3D11_BOX box{x,y,0,x+width,y+height,1};
            std::vector<UINT> data(width*height,rgba);
            c->UpdateSubresource(output.Get(),0,&box,data.data(),4*width,0);
        };
        for(unsigned i=0;i<50 && !latest.color;++i){
            const auto now=2000+i;
            c->OMSetRenderTargets(1,start.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_WORLD_FINISHED;
            const auto view=DrawCamera::begin();
            bridge.onWorld(m);extract.observe(m,bridge,now,view);
            c->CopyResource(output.Get(),bg.Get());
            c->OMSetRenderTargets(1,ui.GetAddressOf(),nullptr);
            if(!i)c->Begin(work.Get());
            draws.send(Part::Art,sprite(Part::Art,428,208,104,12,434,218,14));
            paint(434,212,92,6,0xffff0000);
            if(gap) {
                // A native state break and an unrelated HUD element
                // between the bar backing and the rest of the name.
                HudQuads::boundary(c);
                paint(370,236,26,16,0xff00ff00);
                paint(443,196,5,8,0xff00ff00);
            }
            draws.send(Part::Fill,sprite(Part::Fill,428,208,104,12,434,218,14));
            paint(434,213,58,5,0xff00ff00);
            auto textQuad=rangeQuad(443,194,517,210,14,.9f);
        textQuad.ps[0]=textQuad.ps[1]=textQuad.ps[2]=1;
        for(unsigned k=0;k<4;++k){
            textQuad.vertex[k][6]=(10+(k&1)*74)/256.f;
            textQuad.vertex[k][7]=(14+(k>>1)*16)/256.f;
        }
        draws.send(Part::Text,textQuad);
            paint(443,194,74,16,0xff0000ff);
            // The next draw was depth-rejected and should contribute
            // no pixels, even though a different name lies under it.
            draws.send(Part::Text,rangeQuad(443,194,517,210,38,.9f));
            draws.send(Part::Text,rangeQuad(505,194,579,210,9,.9f));
            paint(505,194,74,16,0xffffff00);
            // Crowded PvP name runs can contain several badges on a
        // packed page, each between ordinary text draws. None of these
        // is a HUD boundary. The rejected ones must not acquire ink.
        for(int j=0;j<3;++j){
            draws.send(Part::Art,sprite(Part::Art,151+20*j,152,16,16,151+20*j,168,18),false,true);
            if(!j)paint(151,152,16,16,0xff0088ff);
            draws.send(Part::Text,rangeQuad(171,187,233,203,18,.9f));
        }
        draws.send(Part::Accent,sprite(Part::Accent,448,182,64,60,442,236,0));
            paint(452,220,12,9,0xff0000ff);
            for(int digit=2;digit>=0;--digit){
                if(gap && digit==1)HudQuads::boundary(c);
                const int x=459+14*digit;
                draws.send(Part::Digit,sprite(Part::Digit,x,196,14,25,442,236,0));
                paint(x+3,196,8,25,0xffffffff);
            }
            // A later HUD icon without a glyph must stay on the desk.
            draws.send(Part::Accent,sprite(Part::Accent,630,225,64,60,630,285,0));
            paint(630,225,64,60,0xff00ffff);
            HudQuads::boundary(c);
            if(!i)c->End(work.Get());
            ComPtr<ID3D11RenderTargetView> checkRT;
            c->OMGetRenderTargets(1,&checkRT,nullptr);
            expect(checkRT.Get()==ui.Get(),"Lost the game's output target");
            m.moment=good_render::MOMENT_BEFORE_WINDOWS;
            extract.observe(m,bridge,now);
            paint(512,180,80,35,0xff00ffff);
        if(!gap)paint(478,210,8,8,0xff00ff00);
            m.moment=good_render::MOMENT_UI_FINISHED;
            extract.observe(m,bridge,now);
            // Finish after submission, before collection. Give the next
            // frame a different answer to catch accidental "latest" use.
            auto measured=cam;measured.position[0]=.125f*(i+1);
            if(gap)view->publish(measured,true);
            c->Flush();
            latest=extract.current(now,bridge.generation());
            if(!latest.color)Sleep(1);
        }
        c->OMSetRenderTargets(0,nullptr,nullptr);
        ID3D11ShaderResourceView* empty[2]{};
        c->PSSetShaderResources(0,2,empty);
        expect(latest.layout && latest.layout->namePass && latest.color,"Missing native pass");
        auto& f=*latest.layout;
        const auto counts=extract.counts();
        expect(counts.correctedViews==(gap?counts.ready:0) &&
               counts.matchedViews==counts.correctedViews &&
               f.camera.position[0]==(gap?.125f*float(f.sequence):0.f),
               "HUD camera leaked across asynchronous readback frames");
        std::printf("Combat, readable %d gap %d. Ready %u, resumed %u, fills %u, paired %u, glyphs %u/%u, hits %u.\n",
                    int(readable),int(gap),counts.ready,counts.resumed,counts.bars,counts.attached,
                    counts.placedDigits,counts.digits,counts.numbers);
        expect(counts.resumed==(gap?counts.submitted:0u),"Missed or invented a second label run");
        expect(counts.bars==counts.ready && counts.attached==counts.ready &&
               counts.placedDigits==counts.ready*3 && counts.numbers==counts.ready,
               "Incorrect bar or hit counts");
        expect(f.labels.size()==f.nativeLabels+1 && f.nativeLabels==5u && f.labels[4].isolated && f.labels[4].kind==Part::Art &&
               f.labels[2].metres==f.labels[0].metres &&
               f.labels.back().kind==Part::Number && f.labels.back().glyphs==3,
               "Duplicate, missing or clipped number");
        const auto& hit=f.labels.back();
        expect(hit.left==448 && hit.top==182 && hit.right==512 && hit.bottom==242 &&
               hit.metres==f.labels[0].metres && f.labels[1].contact.y==f.labels[2].contact.y,
               "Hit missed its supporting target");
        expect(f.over(.68f,.46f)==HudPlane::Panel && f.over(.50f,.37f)==HudPlane::None,
               "Wrong ownership of combat text or a control");
        D3D11_TEXTURE2D_DESC desc{};latest.color->GetDesc(&desc);
        desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.BindFlags=0;
        Image copy;
        check(d->CreateTexture2D(&desc,nullptr,&copy),"Combat art readback");
        c->CopyResource(copy.Get(),latest.color);
        D3D11_MAPPED_SUBRESOURCE data{};
        check(c->Map(copy.Get(),0,D3D11_MAP_READ,0,&data),"Combat art");
        auto pixel=[&](unsigned x,unsigned y,bool name){
            const auto row=y+(name?f.height+f.extraRows:0);
            return static_cast<const UINT*>(data.pData)[size_t(row)*(data.RowPitch/4)+x];
        };
        expect(f.individual(f.labels[2]) && f.labels[2].ink.x==10 && f.labels[2].ink.y==14 &&
           std::abs(f.labels[2].ink.opacity-.7f)<.01f && counts.lettering==counts.ready &&
           counts.textRuns==2*counts.ready,"Wrong glyph page or alignment");
    expect(pixel(10,14+f.nameRows,true)==0x88001b88,"Did not preserve native glyph colour and opacity");
    expect(pixel(513,199,true)==0xffffff00,"Lost the later name before the control was painted");
        expect(pixel(480,215,true)==0xff00ff00 && pixel(480,215,false)==0xffffffff,
               "A damage glyph and a fill must occupy independent layers");
        expect(pixel(453,225,false)==0xff0000ff,"Lost hit marker");
    if(!gap)expect(f.separateWindows && f.over(480.5f/f.width,215.5f/f.height)==HudPlane::Panel &&
                   pixel(480,215+f.extraRows,false)==0xff00ff00,
                   "Window did not keep its pixels or hit priority over a digit");
        if(gap){
            expect(pixel(155,160,true)==0xff0088ff,"Lost inline badge after the split");
        expect(pixel(380,240,true)==0 && pixel(380,240,false)==0xff00ff00,
                   "An unrelated control entered the name texture");
            expect(pixel(445,198,true)==0xff0000ff && pixel(445,198,false)==0xff00ff00,
                   "A later name ate the earlier control");
        }
        c->Unmap(copy.Get(),0);
        D3D11_QUERY_DATA_PIPELINE_STATISTICS measured{};
        HRESULT ready=S_FALSE;
        for(unsigned i=0;i<400 && ready==S_FALSE;i++){
            ready=c->GetData(work.Get(),&measured,sizeof(measured),0);
            if(ready==S_FALSE)Sleep(1);
        }
        expect(ready==S_OK && !measured.CSInvocations,"Compute work inserted between label draws");
        expect(d->GetDeviceRemovedReason()==S_OK,"The game device was lost during combat");
    }
    // One case of everything that keeps a name out of the headset.
    void tally(bool gpu){
        const auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
        Target start,ui;
        std::fill(art.begin(),art.end(),0xff000000);
        auto bg=create(art.data(),format,&start);
        auto output=create(art.data(),format,&ui);
        ComPtr<ID3D11ShaderResourceView> linear;
        auto depth=create(z.data(),DXGI_FORMAT_R32_FLOAT,nullptr,&linear);
        good_render::Camera cam{};cam.front[2]=1;cam.up[1]=1;cam.fov=1.1f;cam.aspect=float(w)/h;
        good_render::Moment m{};m.context=c;m.camera=&cam;
        m.linear_depth=linear.Get();m.z_far=1000;m.width=w;m.height=h;
        Bridge bridge;
        HudExtract extract;
        PlateDraws draws{d,c};
        const auto paint=[&](int l,int t,int r,int b){
            l=std::max(l,0);t=std::max(t,0);r=std::min(r,int(w));b=std::min(b,int(h));
            const D3D11_BOX box{UINT(l),UINT(t),0,UINT(r),UINT(b),1};
            const std::vector<UINT> data(size_t(r-l)*(b-t),0xff00ff00);
            c->UpdateSubresource(output.Get(),0,&box,data.data(),4*(r-l),0);
        };
        const auto name=[&](int l,int t,int r,int b,float far_=20){
            draws.send(Part::Text,rangeQuad(l,t,r,b,far_));
            paint(l,t,r,b);
        };
        const auto submit=[&](uint64_t now){
            c->OMSetRenderTargets(1,start.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_WORLD_FINISHED;
            bridge.onWorld(m);extract.observe(m,bridge,now);
            c->CopyResource(output.Get(),bg.Get());
            c->OMSetRenderTargets(1,ui.GetAddressOf(),nullptr);
            auto letters=rangeQuad(443,194,517,210,14);
            letters.ps[0]=letters.ps[1]=letters.ps[2]=1;
            for(unsigned k=0;k<4;++k){
                letters.vertex[k][6]=(10+(k&1)*74)/256.f;
                letters.vertex[k][7]=(14+(k>>1)*16)/256.f;
            }
            draws.send(Part::Text,letters);paint(443,194,517,210);
            draws.send(Part::Text,rangeQuad(200,194,274,210,20));paint(200,194,220,210); // partly covered
            draws.send(Part::Text,rangeQuad(300,194,374,210,20));                        // hidden
            name(560,194,634,210,20);
            draws.send(Part::Text,rangeQuad(560,194,634,210,30));                        // same place again
            name(-11,100,60,116);name(400,-6,470,10);name(900,100,975,116);name(400,530,470,546);
            auto bad=rangeQuad(300,400,374,416,20);
            const auto refuse=[&](auto change){auto q=bad;change(q);draws.send(Part::Text,q);};
            refuse([](auto& q){q.ps[3]=0;});
            refuse([](auto& q){q.vs[1]=.1f;});
            refuse([](auto& q){q.ps[21]=q.ps[7];});
            refuse([](auto& q){q.vertex[2][0]=6;});
            draws.send(Part::Text,rangeQuad(300,400,302,416,20));
            paint(700,400,708,408);                                                      // nobody's ink
            HudQuads::boundary(c);
            name(200,240,274,256);
            HudQuads::boundary(c);
            name(300,300,374,316);                                                       // after both runs
            auto digit=sprite(Part::Digit,482,302,14,25,470,340,0);
            digit.vs[35]=.5f;
            draws.send(Part::Digit,digit);
            HudQuads::boundary(c);
            m.moment=good_render::MOMENT_BEFORE_WINDOWS;extract.observe(m,bridge,now);
            m.moment=good_render::MOMENT_UI_FINISHED;extract.observe(m,bridge,now);
        };
        uint64_t now=2000;
        submit(now);submit(now+=600); // far too late for the first one
        expect(extract.counts().expired==1 && !extract.counts().replaced,"Wrong count of expired layouts");
        // The first of two layouts that finish together is never shown. The
        // software device finishes one before it takes the next.
        const auto wait=[&]{c->Flush();for(unsigned i=0;i<200 && !extract.counts().ready;++i){Sleep(1);submit(++now);c->Flush();}};
        wait();
        bool replaced=false;
        for(unsigned i=0;i<(gpu?40u:1u) && !replaced;++i) {
            c->Flush();Sleep(20);
            submit(now+=1000);           // everything older has expired
            const auto before=extract.counts();
            submit(++now);
            const bool both=extract.counts().ready==before.ready;
            c->Flush();Sleep(20);
            submit(++now);
            const auto after=extract.counts();
            if(both && after.ready==before.ready+1) {
                replaced=true;
                expect(after.replaced==before.replaced+1,"Wrong count of replaced layouts");
            }
        }
        const auto n=extract.counts();
        std::printf("Lost names over %u layouts: hidden %u, partly %u, twice %u, borders %u %u %u %u, no letters %u, over %u, late %u, "
                    "rejected %u %u %u %u %u %u, loose %u. Replaced %u (tested %u), expired %u.\n",n.ready,n.hiddenText,n.coveredText,n.duplicates,
                    n.border[0],n.border[1],n.border[2],n.border[3],n.unpaged,n.overLimit,n.lateNames,n.rejects[1],n.rejects[2],
                    n.rejects[3],n.rejects[4],n.rejects[5],n.rejects[6],n.looseInk,n.replaced,unsigned(replaced),n.expired);
        expect(n.ready && !n.rejected && (replaced || !gpu),"No layout for the counters");
        expect(n.hiddenText==n.ready && n.coveredText==n.ready && n.duplicates==n.ready && n.looseInk==n.ready &&
               n.unpaged==7*n.ready && !n.overLimit && n.lateNames==n.ready,"Wrong counts of lost text");
        for(unsigned a:n.border)expect(a==n.ready,"Wrong counts at the borders");
        for(size_t i=1;i<n.rejects.size();++i)expect(n.rejects[i]==n.ready,"Wrong reason for a rejected draw");
        ID3D11ShaderResourceView* off[3]{};
        c->PSSetShaderResources(0,3,off);
        c->OMSetRenderTargets(0,nullptr,nullptr);
    }
    void namePass(unsigned mode){
        NameCover keep;
        lab::nameCover=mode;
        // The name and an early selection strip have already been
        // painted when an opaque HUD block covers half the name and
        // the entire strip. The level and title use the same range.
        const auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
        Target start,hud;
        auto bg=create(art.data(),format,&start);
        auto output=create(art.data(),format,&hud);
        ComPtr<ID3D11ShaderResourceView> linear,stamp;
        auto depths=create(z.data(),DXGI_FORMAT_R32_FLOAT,nullptr,&linear);
        {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=desc.Height=256;desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
            desc.Format=DXGI_FORMAT_B4G4R4A4_UNORM;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            const std::vector<uint16_t> ink(256*256,0xffff);
            const D3D11_SUBRESOURCE_DATA first{ink.data(),512,0};
            Image page;
            check(d->CreateTexture2D(&desc,&first,&page),"Letter page");
            check(d->CreateShaderResourceView(page.Get(),nullptr,&stamp),"Letter page view");
        }
        text(480,192,0xff00ff00);
        text(480,211,0xffffffff);
        for(unsigned y=221;y<227;y++)for(unsigned x=444;x<516;x++)
            art[y*w+x]=x<492?0xff0000ff:0xff111111;
        for(unsigned y=187;y<197;y++)for(unsigned x=516;x<526;x++)art[y*w+x]=0xff00ffff;
        auto paint=art;
        for(unsigned y=170;y<242;y++)for(unsigned x=(y<220?480u:424u);x<554;x++)
            art[y*w+x]=0xffff0000;
        good_render::Camera camera{};camera.front[2]=1;camera.up[1]=1;camera.fov=1.1f;camera.aspect=float(w)/h;
        good_render::Moment m{};m.context=c;m.camera=&camera;
        m.linear_depth=linear.Get();m.z_far=1000;m.width=w;m.height=h;
        Bridge bridge;
        HudExtract extract;
        RangeDraws draws(d,c);
        HudSource latest;
        for(unsigned i=0;i<40 && !latest.color;++i){
            const auto now=2000+i;
            c->OMSetRenderTargets(1,start.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_WORLD_FINISHED;
            bridge.onWorld(m);extract.observe(m,bridge,now);
            c->CopyResource(output.Get(),bg.Get());
            c->OMSetRenderTargets(1,hud.GetAddressOf(),nullptr);
            c->PSSetShaderResources(0,1,stamp.GetAddressOf());
            draws.send(rangeQuad(447,183,513,201,12.f),true);
            draws.send(rangeQuad(447,202,513,220,12.f),true);
            draws.send(rangeQuad(444,221,516,227,12.f),true);
            draws.send(rangeQuad(516,187,526,197,12.f),true);
            auto hidden=rangeQuad(447,228,513,240,20.f); // hidden by game
            hidden.ps[0]=hidden.ps[1]=hidden.ps[2]=1;
            for(unsigned k=0;k<4;++k){
                hidden.vertex[k][6]=(k&1)*66/256.f;
                hidden.vertex[k][7]=(k>>1)*12/256.f;
            }
            draws.send(hidden,true);
            c->UpdateSubresource(output.Get(),0,nullptr,paint.data(),4*w,0);
            HudQuads::boundary(c);
            c->UpdateSubresource(output.Get(),0,nullptr,art.data(),4*w,0);
            m.moment=good_render::MOMENT_BEFORE_WINDOWS;
            extract.observe(m,bridge,now);
            m.moment=good_render::MOMENT_UI_FINISHED;
            extract.observe(m,bridge,now);
            c->Flush();
            latest=extract.current(now,bridge.generation());
            if(!latest.color)Sleep(1);
        }
        ID3D11ShaderResourceView* off=nullptr;
        c->PSSetShaderResources(0,1,&off);
        c->OMSetRenderTargets(0,nullptr,nullptr);
        expect(latest.color && latest.layout && latest.layout->namePass,"Missing separate name artwork");
        const auto& f=*latest.layout;
        // The one nobody saw is kept for the eyes at most, never as visible.
        const bool kept=mode==2;
        expect(f.nativeLabels==4u+kept && f.labels.size()==f.nativeLabels && f.nameRows==h &&
               std::count_if(f.labels.begin(),f.labels.end(),[](auto& a){return a.unseen && a.metres==20;})==int(kept) &&
               extract.counts().nativeLabels==4*extract.counts().ready,"Lost covered label or revived an invisible one");
        for(const auto& a:f.labels)if(!a.unseen)expect(a.isolated && a.contact.x==480 && a.contact.y==227,
            "Lost grouping across name, bar, title and badge");
        expect(f.over(501.f/w,191.f/h)==HudPlane::Panel && f.over(451.f/w,192.f/h)==HudPlane::None,
               "A native label stole a control or turned into a button");
        D3D11_TEXTURE2D_DESC desc{};latest.color->GetDesc(&desc);
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        Image stage;
        check(d->CreateTexture2D(&desc,nullptr,&stage),"Name staging");
        c->CopyResource(stage.Get(),latest.color);
        D3D11_MAPPED_SUBRESOURCE data{};
        check(c->Map(stage.Get(),0,D3D11_MAP_READ,0,&data),"Read isolated ink");
        const auto pixel=[&](unsigned x,unsigned y) {
            return reinterpret_cast<const unsigned*>(static_cast<const char*>(data.pData)+y*data.RowPitch)[x];
        };
        const unsigned base=h+f.extraRows;
        unsigned exact=0;
        for(unsigned y=180;y<=228;y++)for(unsigned x=444;x<526;x++){
            if(paint[y*w+x]==0xff494949)continue;
            exact+=pixel(x,y+base)==paint[y*w+x];
        }
        std::printf("Separated %u exact solid name, title, badge and health pixels.\n",exact);
        expect(exact>850 && pixel(496,192+base)==0xff00ff00 &&
               pixel(478,223+base)==0xff0000ff && pixel(519,192+base)==0xff00ffff &&
               pixel(496,211+base)==0xffffffff && !pixel(465,231+base) &&
               !pixel(467,191) && pixel(493,191)>>24>245,"Colour or visibility crossed name layer");
        c->Unmap(stage.Get(),0);
        extract.reset();
    }
    void run(bool direct,int compass=0,Fixture* eyes=nullptr){
        const auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
        Target start,hud,full;
        // Alternating ground texture behind two controls. One panel
        // transmits half the background, the other is completely opaque.
        for(unsigned y=396;y<436;++y)for(unsigned x=730;x<814;++x)
            art[y*w+x]=((x+y)&1)?0xffb4b4b4:0xff484848;
        for(unsigned y=236;y<252;++y)for(unsigned x=50;x<74;++x)
            art[y*w+x]=((x+y)&1)?0xff818181:0xff727272;
        auto bg=create(art.data(),format,&start);
        // Dense but sub-threshold differences must not turn into an
        // opaque panel over the world, even on high contrast scenery.
        for(unsigned y=236;y<252;++y)for(unsigned x=50;x<74;++x)
            art[y*w+x]+=((x&1)?0x030303:0xfffcfcfd);
        for(unsigned y=396;y<436;++y)for(unsigned x=730;x<814;++x)
            art[y*w+x]=x<772?(((x+y)&1)?0xff5a5a5a:0xff242424):0xff706259;
        for(unsigned i=0;i<5;i++){
            auto a=cues[i];
            text(a.x,a.y,a.colour,i==4);
            // Put an unrelated actor behind the first name when range
            // quads are available. The quad must win over the silhouette.
            actorBelow(a.x,a.y,direct && i==0?43.f:a.distance,i!=2);
        }
        text(440,500,0xff2211ff);actorBelow(440,500,9,true); // skills
        text(110,421,0xffb9b816);actorBelow(110,421,9,true); // chat
        text(844,130,0xff29d9ff);actorBelow(844,130,9,true); // objective
        text(560,301,0xffb9b816); // no evidence anywhere below the name
        // A bottom map with no colour change, a genuinely black top map,
        // and a centre decoration with a deceptively similar shader.
        if(compass==2)for(unsigned y=4;y<108;++y)for(unsigned x=856;x<w;++x)
            art[y*w+x]=0xff000000;
        // A dark tinted popup transmits a quarter of the colour
        // underneath. Equal coverage over both sides of a contrast
        // edge must not turn into a copy of the object under it.
        for(unsigned y=272;y<296;y++)for(unsigned x=644;x<676;x++)
            art[y*w+x]=(x&1)?0xff909090:0xff282828;
        auto core=create(art.data(),format,&hud);
        for(unsigned y=272;y<296;y++)for(unsigned x=644;x<676;x++)
            art[y*w+x]=(x&1)?0xff40303c:0xff261622;
        text(500,196,0xffffff22);actorBelow(500,196,3,true); // tooltip after HUD
        // A window intersects the right end of the lower bar.
        for(unsigned y=430;y<512;y++)for(unsigned x=460;x<620;x++)
            art[y*w+x]=0xffb53714;
        auto end=create(art.data(),format,&full);
        ComPtr<ID3D11ShaderResourceView> linear,tags;
        auto depths=create(z.data(),DXGI_FORMAT_R32_FLOAT,nullptr,&linear);
        auto ids=create(mask.data(),format,nullptr,&tags);
        good_render::Camera camera{};camera.front[2]=1;camera.up[1]=1;camera.fov=1.1f;camera.aspect=float(w)/h;
        good_render::Moment m{};
        m.moment=good_render::MOMENT_WORLD_FINISHED;m.context=c;m.camera=&camera;
        m.linear_depth=linear.Get();m.mask=tags.Get();m.z_far=1000;m.width=w;m.height=h;
        Bridge bridge;
        HudExtract extract;
        NextPass next;
        if(compass==1)next.bind(d,c,linear.Get());
        const auto visible=rangeQuad(214,141,280,159,8.f,.9f);
        const auto hidden=rangeQuad(230,130,293,140,7.f);
        auto frame=[&](uint64_t now){
            RangeDraws draws(d,c);
            draws.send(visible); // outside the HUD interval
            c->OMSetRenderTargets(1,start.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_WORLD_FINISHED;
            bridge.onWorld(m);
            extract.observe(m,bridge,now);
            c->OMSetRenderTargets(1,hud.GetAddressOf(),nullptr);
            if(direct){
                draws.send(visible);
                draws.send(hidden);
                draws.send(rangeQuad(372,207,438,225,14.f));
                draws.send(rangeQuad(467,187,533,205,3.f)); // covered by a window
            }
            if(compass){
                const int l=compass==3?428:856, t=compass==2?4:416;
                PlateDraws{d,c}.send(Part::Fill,sprite(Part::Fill,l,t,104,104,l,t+104,1),true);
            }
            m.moment=good_render::MOMENT_BEFORE_WINDOWS;
            extract.observe(m,bridge,now);
            draws.send(visible); // controls cannot become native captions
            c->OMSetRenderTargets(1,full.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_UI_FINISHED;
            extract.observe(m,bridge,now);
            Target saved;
            c->OMGetRenderTargets(1,&saved,nullptr);
            expect(saved.Get()==full.Get(),"HUD pass did not restore original game target");
            c->Flush();
        };
        HudSource latest;
        for(unsigned i=0;i<36 && !latest.color;++i) {
            frame(1000+i);
            latest=extract.current(1000+i,bridge.generation());
            if(!latest.color)Sleep(1);
        }
        if(compass==1)next.verify();
        if(eyes && latest.layout)eyes->checkPanels(latest,false);
        expect(latest.color && latest.layout,"No GPU capture or GPU shader compilation failed");
        const auto counts=extract.counts();
        expect(counts.hud && counts.hud==counts.ui && counts.submitted==counts.masks &&
               counts.ready && !counts.rejected && counts.withLabels && counts.mostLabels==5,
               "Missing counts for scene capture, mask or detected labels");
        expect(counts.quads==counts.ready*(direct?4u:0u) &&
               counts.nativeLabels==counts.ready*(direct?2u:0u) &&
               latest.layout->nativeLabels==(direct?2u:0u),"Wrong interval or stale native draw inputs");
        const auto& list=latest.layout->labels;
        for(auto& item:list)
            std::printf("Client [%u,%u..%u,%u] at %.2f m\n",item.left,item.top,item.right,item.bottom,item.metres);
        for(const auto& a:cues){
            auto found=std::find_if(list.begin(),list.end(),[&](const WorldCaption& b){
                return b.left<=a.x && b.right>a.x && b.top<=a.y && b.bottom>a.y &&
                       std::abs(b.metres-a.distance)<.02f;
            });
            expect(found!=list.end(),"World label missing or at the wrong depth");
        }
        expect(list.size()==5,"HUD widget/tooltip leaked to world or one name split");
        auto hover=[&](float x,float y){return latest.layout->over((x+.5f)/w,(y+.5f)/h);};
        expect(hover(440,500)==HudPlane::Skills && hover(500,196)==HudPlane::Panel &&
               hover(110,421)==HudPlane::Panel && hover(247,150)==HudPlane::None &&
               hover(462,500)==HudPlane::Panel && latest.layout->lowerWindow &&
               hover(480,270)==HudPlane::None,"Cursor drifted between interface and world");
        expect(latest.layout->over(1,.5f)==HudPlane::None &&
               latest.layout->over(.5f,-1)==HudPlane::None,"Invalid mouse wrapped onto a button");
        expect(!extract.current(1300,bridge.generation()).color &&
               !extract.current(1050,bridge.generation()+1).color,"Stale scene reused");
        D3D11_TEXTURE2D_DESC desc{};latest.color->GetDesc(&desc);
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        Image staging;
        check(d->CreateTexture2D(&desc,nullptr,&staging),"Test HUD copy");
        c->CopyResource(staging.Get(),latest.color);
        D3D11_MAPPED_SUBRESOURCE data{};
        check(c->Map(staging.Get(),0,D3D11_MAP_READ,0,&data),"Read isolated HUD");
        auto pixel=[&](unsigned x,unsigned y) {return reinterpret_cast<const UINT*>(
            static_cast<const unsigned char*>(data.pData)+y*data.RowPitch)[x];};
        if(compass==1 || compass==2){
            const bool dark=compass==2;
            const unsigned y=dark?50:472;
            expect(counts.compasses && counts.darkCompasses==(dark?counts.compasses:0) &&
                   pixel(911,y)==(dark?0xff000000u:0xff494949u) && !pixel(836,y) &&
                   hover(911,float(y))==HudPlane::Panel,"Lost map colour, footprint or input priority");
        } else expect(!counts.compasses && !pixel(480,476),"Decorative sprite incorrectly taken for a map");
        expect(!pixel(380,340) && !pixel(480,270) && (pixel(440,500)>>24)>200 &&
               !pixel(500,196) && (pixel(500,196+latest.layout->extraRows)>>24)>200,
               "Upper window or skill panel not separate from the world");
        for(unsigned col:{658u,659u}){
            const unsigned ink=pixel(col,282+latest.layout->extraRows);
            expect(std::abs(int(ink>>24)-191)<=1 && (ink&0xffffff)==0x1c0c18,
                   "Tinted window picked up the contrast or coverage of a label behind it");
        }
        std::printf("Half-tone %08X/%08X, opaque %08X/%08X\n",
                    pixel(750,413),pixel(751,413),pixel(788,414),pixel(789,414));
        expect(std::abs(int(pixel(750,413)>>24)-128)<=2 && (pixel(750,413)&0xffffff)<2 &&
               (pixel(788,414)>>24)>252 && (pixel(789,414)>>24)>252 &&
               (pixel(788,414)&0xffffff)==0x706259,
               "Opaque widget or translucent panel lost coverage");
        expect((pixel(61,241)>>24)<9 && (pixel(62,241)>>24)<9,
               "Small scene quantization became an opaque overlay");
        expect(desc.Height==latest.layout->rows() && pixel(462,500)!=pixel(462,500+latest.layout->extraRows)
            && (pixel(462,500+latest.layout->extraRows)>>24)>200 &&
            !pixel(440,500+latest.layout->extraRows),"Window straddled the skill plane");
        c->Unmap(staging.Get(),0);
        c->OMSetRenderTargets(0,nullptr,nullptr);
        extract.reset();
        expect(!extract.current(1050,bridge.generation()).color,"Capture survived reset");
    }
};

// A compass cell can own opaque base art AND have a late control over it.
// Force one SIMD chunk, a scalar tail, and a padding word that is never valid.
void mapCellOwners() {
    constexpr unsigned across=35,down=26,pitch=41;
    for(unsigned variant=0;variant<3;++variant)for(unsigned bitset=0;bitset<4;++bitset) {
        HudFrame f{};
        f.width=139;f.height=104;f.extraRows=variant==2?32:f.height;
        f.tileStats=variant==1;f.separateWindows=f.extraRows==f.height;
        f.lens={1,.6f};f.time=1000;f.generation=1;
        f.camera.front[2]=1;f.camera.up[1]=1;
        std::vector<uint32_t> cells(pitch*down),stats(pitch*down);
        for(unsigned y=0;y<down;++y)for(unsigned x=across;x<pitch;++x)
            cells[y*pitch+x]=stats[y*pitch+x]=~0u;
        const unsigned row=variant==2?6:20;
        HudTiles mapTiles,lateTiles;
        for(unsigned x:{3u,17u,33u}) {
            const bool pane=x==17?(bitset&1)!=0:x==33 && (bitset&2)!=0;
            cells[row*pitch+x]=((x==17?18u:17u)<<16)|(pane?1u<<30:0);
            stats[row*pitch+x]=pane?16u<<21:0;
            mapTiles.mark(x,row);
            if(pane)lateTiles.mark(x,row);
        }
        const auto* mask=f.tileStats?stats.data():nullptr;
        auto vector=f;
        vector.window={f.width,f.height,0,0};vector.sparse=f.tileStats;
        vector.coverage.resize(across*down);
        vr::hud::Cells scan;
        expect(scan.scan(vector,cells.data(),pitch,mask)==48,"Changed compass coverage total");
        expect(scan.next(0,row,&vr::hud::Cells::Candidates::card)==int(across),
               "A compass cell became a label candidate");
        expect(HudLabels::separate(f,cells.data(),pitch,nullptr,{},mask),"Refused map-only compact input");
        for(const auto* frame:{&f,&vector}) {
            const bool visible=bitset && variant!=2;
            expect(frame->compassTiles==3 && frame->darkTiles==1 && frame->lowerWindow==visible,
                   "Changed map classification or dropped the late window flag");
            if(visible) {
                const auto& b=frame->window;
                expect(b.l==((bitset&1)?68u:132u) && b.r==((bitset&2)?136u:72u) &&
                       b.t==80 && b.b==84,"Missing vector or tail window bound");
            }
            for(unsigned x:{3u,17u,33u})
                expect(frame->coverage[row*across+x]==0x50,"Lost saturated clickable compass coverage");
            if(f.tileStats)expect(frame->artwork==mapTiles && frame->windows==lateTiles,
                                 "Merged compass and late-window sparse blocks");
        }
    }
}

// Use the extracted texture in both the emitted sparse partition and a
// deliberately full atlas. Compare the automatic profile with the same
// texture at parent depth. Do not synthesize or repair the popup.
void mapEyes(Fixture& fixture,const HudSource& src,bool tint) {
    constexpr unsigned w=Scene::w,h=Scene::h,rows=288;
    constexpr float focal=1280.f;
    auto* c=fixture.c.Get();auto* d=fixture.d.Get();
    D3D11_TEXTURE2D_DESC desc{};src.color->GetDesc(&desc);
    desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    Scene::Image copy;
    check(d->CreateTexture2D(&desc,nullptr,&copy),"Map eye texture");
    c->CopyResource(copy.Get(),src.color);
    Sample data{};
    check(d->CreateShaderResourceView(copy.Get(),nullptr,&data.hudColor),"Map eye view");
    data.info.width=w;data.info.height=h;data.info.cameraOnly=true;
    data.info.generation=src.layout->generation;data.info.capturedMs=src.layout->time;
    Settings options{};
    options.gameHud=true;options.worldLabels=false;options.worldScale=1;
    options.hudSize=100;options.hudCurve=options.hudLift=options.hudBulge=options.hudForward=0;
    options.skillDrop=P::defaultArc/P::rad;
    HudDraw draw;
    for(unsigned mode:{0u,1u,2u}) {
        if(mode && !src.layout->profile().active())break;
        auto f=std::make_shared<HudFrame>(*src.layout);
        if(!mode)f->relief.clear();
        if(mode==2){f->sparse=false;f->window={0,0,w,h};}
        data.hud=f;
        const auto pair=draw.prepare(c,data,options,f->decodedMs);
        expect(pair.hud && pair.image && !pair.displayOnly,"Map pair rejected");
        const auto aim=pair.panel.placed(864.f/w,432.f/h);
        double x[2][2]{};
        for(unsigned side=0;side<2;++side) {
            auto e=pose(side?.032f:-.032f);
            e.left=aim.x/aim.z-.5f*W/focal;e.right=e.left+W/focal;
            e.down=aim.y/aim.z-.5f*rows/focal;e.up=e.down+rows/focal;
            constexpr float black[]{0,0,0,1};
            c->ClearRenderTargetView(fixture.rt.Get(),black);
            expect(draw.draw(c,fixture.rt.Get(),W,rows,e,e,f->camera,pair,e.position[0]),"Map eye draw");
            const D3D11_BOX box{0,0,0,W,rows,1};
            c->CopySubresourceRegion(fixture.read.Get(),0,0,0,0,fixture.dst.Get(),0,&box);
            D3D11_MAPPED_SUBRESOURCE m{};
            check(c->Map(fixture.read.Get(),0,D3D11_MAP_READ,0,&m),"Read map eye");
            double weight[2]{};
            for(unsigned y=0;y<rows;++y) {
                const auto* row=static_cast<const uint8_t*>(m.pData)+y*m.RowPitch;
                for(unsigned i=0;i<W;++i)for(unsigned k=0;k<2;++k) {
                    const int a=std::max(0,int(row[4*i+k])-std::max(row[4*i+1-k],row[4*i+2]));
                    weight[k]+=a;x[side][k]+=a*(i+.5);
                }
            }
            // Invert the independent flat desk projection at fixed eye pixels.
            // The 40/144 stripe pattern belongs to the map, even through a
            // raised window. Following the popup instead shifts this pattern
            // about 0.17 source pixel at this eye separation.
            int peak[3]{};
            unsigned samples[3]{};
            if(tint) {
                const auto* line=static_cast<const uint8_t*>(m.pData)+(rows/2)*m.RowPitch;
                const double pitch=2*focal*std::tan(35.75*P::rad)/h;
                for(unsigned i=0;i<W;++i) {
                    const double u=864+(i+.5-W*.5+focal*e.position[0]/2.2)/pitch;
                    const unsigned patch=u>=910 && u<914?0:u>=811 && u<815?1:
                                         u>=936 && u<942?2:3;
                    if(patch==3)continue;
                    const unsigned cell=unsigned(u-.5);
                    const double mix=u-.5-cell;
                    const double mapLevel=40+104*((cell&1)?1-mix:mix);
                    const int target=int(std::lround(patch==0?110+.5*mapLevel:patch==1?.5*mapLevel:mapLevel));
                    for(unsigned channel=0;channel<3;++channel)
                        peak[patch]=std::max(peak[patch],std::abs(int(line[4*i+channel])-target));
                    ++samples[patch];
                }
            }
            c->Unmap(fixture.read.Get(),0);
            if(tint) {
                std::printf("Map transmission mode %u eye %u, peak sRGB errors %d bright %d dark %d uncovered.\n",
                            mode,side,peak[0],peak[1],peak[2]);
                for(unsigned j=0;j<3;++j)
                    expect(samples[j]>=12 && peak[j]<=3,"Map transmission changed in eye space or followed the popup");
            }
            for(unsigned k=0;k<2;++k) {
                expect(weight[k]>180000,"Missing popup or map mark in one eye");
                x[side][k]/=weight[k];
            }
        }
        const auto pane=x[0][0]-x[1][0],map=x[0][1]-x[1][1];
        const double base=focal*.064/2.2;
        std::printf("Map mode %u, red popup %.3f green map %.3f px.\n",mode,pane,map);
        expect(std::abs(map-base)<.24 && std::abs(pane-base/(mode?.97:1))<.24,
               "Popup stayed on minimap or unchanged map moved to popup depth");
    }
}

// Send the same bracketed body even for the empty and seven-vote
// negatives. Only the simulated post-window pixels vary in those cases.
// No fallback to the late bounding box can pass the broad-atlas case.
void mapTipSignature(ID3D11Device* d,ID3D11DeviceContext* c,bool complete) {
    ComPtr<ID3D11RasterizerState> raster;
    c->RSGetState(&raster);
    constexpr UINT maximum=D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT saved[maximum]{};
    UINT n=maximum;c->RSGetViewports(&n,saved);
    const D3D11_VIEWPORT screen{0,0,float(Scene::w),float(Scene::h),0,1};
    c->RSSetState(nullptr);c->RSSetViewports(1,&screen);
    PlateDraws draws{d,c};
    // Match the live GW2 paint order and transforms. A masked picture
    // extends past the compass. Its visible body is still 800,376..928,488.
    draws.send(Part::Fill,sprite(Part::Fill,767,350,234,210,800,488,1),false,false,1024,1024);
    auto line=[&](int x,int y,int w,int h,bool turn=false) {
        auto q=sprite(Part::Digit,x,y,w,h,800,488,1);
        if(turn){std::swap(q.vs[16],q.vs[17]);std::swap(q.vs[20],q.vs[21]);}
        draws.send(Part::Digit,q,false,false,512,16);
    };
    line(800,479,128,18);line(800,367,128,18);line(791,376,18,112,true);
    if(complete)line(919,376,18,112,true);
    c->RSSetViewports(n,saved);c->RSSetState(raster.Get());
}

// Drive the real minimap classifier and the three extraction moments. A
// second far control can make the late bounding box span the compass even
// when there is no window ink at all over the map.
void mapTips(Fixture& eyes) {
    constexpr unsigned w=Scene::w,h=Scene::h;
    enum class Shape {Complete,Broken,Seven,Specks,DarkBody};
    struct Case {const char* name;bool popup,wide,dark,tint,dot,skip;Shape shape=Shape::Complete;};
    const Case cases[]={
        {"map",false,false,false,false,false,false},
        {"map only inside wide bounds",false,true,false,false,false,false},
        {"opaque on dark map",true,false,true,false,false,false},
        {"black tooltip, contrasting map",true,true,false,false,false,false,Shape::DarkBody},
        {"same black tooltip, matching map",true,true,true,false,false,false,Shape::DarkBody},
        {"tint inside wide bounds",true,true,false,true,false,false},
        {"late map change",false,false,false,false,true,false},
        {"seven late cells under a border",false,true,false,false,false,false,Shape::Seven},
        {"one pixel in every old sample",false,true,false,false,false,false,Shape::Specks},
        {"incomplete border",true,true,false,true,false,false,Shape::Broken},
        {"missing boundary",true,false,false,false,false,true}
    };
    auto* d=eyes.d.Get(); auto* c=eyes.c.Get();
    for(const auto& test:cases) {
        Scene s{d,c};
        Scene::Target start,core,end;
        constexpr auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
        s.create(s.art.data(),format,&start);
        for(unsigned y=336;y<528;++y)for(unsigned x=768;x<w;++x)
            s.art[y*w+x]=test.dark?0xff000000u:((x&1)?0xff909090u:0xff282828u);
        Fixture::fill(s.art,836,424,852,440,0xff00ff00u); // green map ink inside a transparent opening
        const auto before=s.art;
        s.create(before.data(),format,&core);
        if(test.popup) {
            for(unsigned y=376;y<488;++y)for(unsigned x=800;x<928;++x) {
                if(x>=824 && x<864 && y>=412 && y<452)continue;
                auto& p=s.art[y*w+x];
                p=test.tint?0xff000000u|((p&0xfefefeu)>>1):0xffc0c0c0u;
                // The opaque dark backing is numerically identical to the
                // night map. A crisp rim, two strokes and the button are
                // still present, at the very same coordinates in both cases.
                if(test.shape==Shape::DarkBody){
                    const bool rim=x<802 || x>=926 || y<378 || y>=486;
                    const bool text=x>=812 && x<892 && (y-392u<3 || y-400u<3);
                    p=rim || text ? 0xffb4b4b4u:0xff000000u;
                }
            }
            Fixture::fill(s.art,876,424,892,440,0xff0000ffu); // red popup, fully opaque
            // A one-texel opening on the transparent dimmer. Its 15
            // neighbours in this 4x4 tile change. Do not carry this
            // unchanged map texel as window pigment. The full-page
            // leak check below also tests this case on the broken border.
            if(test.tint)s.art[389*w+825]=before[389*w+825];
            // A 50% neutral 220 foreground over the same striped backing.
            if(test.tint)for(unsigned y=416;y<448;++y)for(unsigned x=896;x<928;++x) {
                const auto level=110u+(before[y*w+x]&255u)/2;
                s.art[y*w+x]=0xff000000u|level*0x10101u;
            }
        }
        if(test.dot)Fixture::fill(s.art,876,424,880,428,0xff0000ffu);
        // Exactly the first row of the 7 by 5 evidence grid. A full
        // compass supplies hit coverage everywhere, never the eighth vote.
        if(test.shape==Shape::Seven)for(unsigned x:{808u,824u,844u,864u,880u,900u,916u})
            Fixture::fill(s.art,x,384,x+4,388,0xff0000ffu);
        if(test.shape==Shape::Specks)for(unsigned j=0;j<5;++j)for(unsigned i=0;i<7;++i)
            s.art[(376+(2*j+1)*112/10)*w+800+(2*i+1)*128/14]=0xff0000ffu;
        if(test.wide) {
            Fixture::fill(s.art,40,80,104,132,0xffffffffu);
            Fixture::fill(s.art,936,240,956,260,0xffffffffu);
            Fixture::fill(s.art,68,524,108,536,0xffffffffu);
        }
        s.create(s.art.data(),format,&end);
        ComPtr<ID3D11ShaderResourceView> linear;
        s.create(s.z.data(),DXGI_FORMAT_R32_FLOAT,nullptr,&linear);
        good_render::Camera camera{};
        camera.front[2]=1;camera.up[1]=1;camera.fov=1.1f;camera.aspect=float(w)/h;
        good_render::Moment m{};
        m.context=c;m.camera=&camera;m.linear_depth=linear.Get();m.z_far=1000;m.width=w;m.height=h;
        Bridge bridge;
        HudExtract extract;
        HudSource src;
        for(unsigned i=0;i<36 && !src.color;++i) {
            c->OMSetRenderTargets(1,start.GetAddressOf(),nullptr);
            m.moment=good_render::MOMENT_WORLD_FINISHED;
            bridge.onWorld(m);extract.observe(m,bridge,1000+i);
            c->OMSetRenderTargets(1,core.GetAddressOf(),nullptr);
            PlateDraws{d,c}.send(Part::Fill,sprite(Part::Fill,768,336,192,192,768,528,1),true);
            if(!test.skip) {
                m.moment=good_render::MOMENT_BEFORE_WINDOWS;
                extract.observe(m,bridge,1000+i);
            }
            c->OMSetRenderTargets(1,end.GetAddressOf(),nullptr);
            if(!test.skip)mapTipSignature(d,c,test.shape!=Shape::Broken);
            m.moment=good_render::MOMENT_UI_FINISHED;
            extract.observe(m,bridge,1000+i);
            c->Flush();
            src=extract.current(1000+i,bridge.generation());
            if(!src.color)Sleep(1);
        }
        c->OMSetRenderTargets(0,nullptr,nullptr);
        expect(src.color && src.layout && !extract.counts().rejected,"No isolated map capture");
        const auto& f=*src.layout;
        const bool panes=!test.skip && (test.popup || test.dot || test.wide);
        std::printf("Map %s, compass %u dark %u, window [%u,%u..%u,%u].\n",test.name,
                    f.compassTiles,f.darkTiles,f.window.l,f.window.t,f.window.r,f.window.b);
        expect(f.extraRows==h && f.sparse && f.separateWindows==!test.skip && !f.modal && f.labels.empty(),
               "Map became a name, modal or incompatible atlas");
        // A two-pixel inset admits exactly [772,956) x [340,524).
        expect(f.compassTiles==46*46 && f.darkTiles==(test.dark?46*46-16:0) &&
               extract.counts().compasses && bool(extract.counts().darkCompasses)==test.dark,
               "Late popup changed base compass recognition or darkness");
        expect(f.lowerWindow==panes,"Late map pixels missing from window bounds");
        if(panes) {
            const auto r=f.windowArea();
            if(test.wide)expect(r.l==40 && r.t==80 && r.r==956 && r.b==536,"Lost wide window bounds");
            else if(test.dot)expect(r.l==876 && r.t==424 && r.r==880 && r.b==428,"Expanded a map update");
            else expect(r.l==800 && r.t==376 && r.r==928 && r.b==488,"Lost map-only popup bounds");
        }
        const bool raised=test.popup && !test.skip &&
            (test.shape==Shape::Complete || test.shape==Shape::DarkBody);
        if(raised) {
            const auto& a=f.relief.regions[0];
            expect(f.profile().active() && f.relief.count==1 && a.l==800 && a.t==376 &&
                   a.r==928 && a.b==488 && a.rise==HudRelief::menuRise,
                   "Lost automatic map popup or widened it to the late atlas");
            expect(f.contactScale(844.5f/w,432.5f/h)==1 &&
                   std::abs(f.contactScale(884.5f/w,432.5f/h)-.97f)<.00001f,
                   "Ray moved off the visible ink at a map window opening");
            expect(f.contactScale(796.5f/w,432.5f/h)==1,
                   "A distant control lifted a base-only shoulder over the compass");
        } else expect(!f.profile().active() && !f.relief.count,"Map detail or incomplete border gained relief");
        expect(f.over(844.5f/w,432.5f/h)==HudPlane::Panel && f.over(884.5f/w,432.5f/h)==HudPlane::Panel &&
               f.over(.5f,.5f)==HudPlane::None,"Map or gameplay input changed");
        HudTiles expected;
        if(!test.skip)for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)
            if(before[y*w+x]!=s.art[y*w+x])expected.mark(x/4,y/4);
        expect(f.windows==expected,"Wrong sparse occupancy of map and window");

        D3D11_TEXTURE2D_DESC desc{};src.color->GetDesc(&desc);
        expect(desc.Width==w && desc.Height==f.rows(),"Incorrect map atlas geometry");
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        Scene::Image read;
        check(d->CreateTexture2D(&desc,nullptr,&read),"Map atlas staging");
        c->CopyResource(read.Get(),src.color);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(c->Map(read.Get(),0,D3D11_MAP_READ,0,&mapped),"Read map atlas");
        auto pixel=[&](unsigned x,unsigned y) {
            const auto* row=static_cast<const uint8_t*>(mapped.pData)+mapped.RowPitch*y;
            return reinterpret_cast<const UINT*>(row)[x];
        };
        unsigned wrongBase=0,leaks=0,missing=0,peak=0;
        for(unsigned y=340;y<524;++y)for(unsigned x=772;x<956;++x) {
            const auto base=pixel(x,y),pane=pixel(x,y+h),final=s.art[y*w+x],old=before[y*w+x];
            wrongBase+=base!=(test.skip?final:old);
            if(old==final || test.skip)leaks+=pane!=0;
            else missing+=!(pane>>24);
            for(unsigned shift:{0u,8u,16u}) {
                const int shown=int(pane>>shift&255)+int(((base>>shift&255)*(255-(pane>>24))+127)/255);
                peak=std::max(peak,unsigned(std::abs(shown-int(final>>shift&255))));
            }
        }
        const auto center=pixel(480,270)|pixel(480,270+h),mark=pixel(884,432+h);
        const auto a=pixel(812,392+h),b=pixel(813,392+h);
        const auto bright=pixel(912,432+h),bright2=pixel(913,432+h);
        c->Unmap(read.Get(),0);
        expect(!center && !wrongBase && !leaks && !missing && peak<=2,
               "Duplicated, lost or recoloured map / popup ink");
        if(test.tint)for(auto shade:{a,b})
            expect(std::abs(int(shade>>24)-128)<=2 && !(shade&0xfefefeu),
                   "Translucent panel carried the map backing");
        if(test.popup && !test.skip) {
            expect(mark==0xff0000ffu,"Late mark not isolated");
            if(test.tint)for(auto sample:{bright,bright2}) {
                expect(std::abs(int(sample>>24)-128)<=2,"Bright map tint lost its opacity");
                for(unsigned shift:{0u,8u,16u})
                    expect(std::abs(int(sample>>shift&255)-110)<=2,"Map baked into window pigment");
            }
            mapEyes(eyes,src,test.tint);
        }
    }
}
}
// A bubble as GW2 draws it: a background, then the words over it. Things that
// already have a place in the world must not break it apart.
void bubbles() {
    constexpr unsigned w=320,h=180;
    enum Case {Plain,Border,Emblem,Number,OwnWords,LaterWords,LowName,Pane,Cases};
    for(unsigned kind=0;kind<Cases;++kind) {
        std::vector<uint32_t> cells(w*h),names(w*h);
        HudFrame f;
        f.generation=2;f.time=150;f.lens={1,.5625f};f.width=4*w;f.height=4*h;
        f.nameRows=f.height;f.namePass=true;f.camera.front[2]=f.camera.up[1]=1;f.camera.aspect=16/9.f;f.camera.fov=2*std::atan(.5625f);
        f.separateWindows=kind==Pane;f.extraRows=f.height;
        for(auto& c:cells)c=((131u-112u)<<10)|128; // 18 m
        const auto block=[&](std::vector<uint32_t>& to,unsigned l,unsigned t,unsigned r,unsigned b,uint32_t v){
            for(unsigned y=t;y<b;++y)for(unsigned x=l;x<r;++x)to[y*w+x]=v|(to[y*w+x]&0x2000ffffu);
        };
        const uint32_t back=16u<<16,letter=(16u<<16)|(6u<<21)|(5u<<26)|(1u<<31),pane=1u<<30;
        const unsigned nameTop=kind==LowName?64u:70u;
        std::vector<WorldCaption> quads;
        WorldCaption q{400,4*nameTop,520,4*nameTop+16,12};
        q.isolated=true;q.region=7;q.contact={460,4.f*nameTop+16};
        block(names,100,nameTop,130,nameTop+4,0xffff);
        quads.push_back(q);
        block(cells,92,44,142,66,back);
        for(unsigned y=47;y<62;y+=5)block(cells,97,y,136-(y-47),y+4,letter); // three lines
        block(cells,113,67,117,69,back); // the tail, one row apart
        if(kind==Border)for(unsigned y=43;y<66;y+=3)block(cells,144,y,145,y+2,back);
        if(kind==Emblem) { // a word of its own reaches the name pass as loose art
            block(names,120,58,124,62,0xffff);
            block(cells,136,60,140,64,back);
        }
        if(kind==Number) {
            WorldCaption n{480,200,500,228,0};
            n.kind=WorldCaption::Kind::Digit;n.contact={490,214};
            quads.push_back(n);
        }
        if(kind==OwnWords || kind==LaterWords) {
            WorldCaption a{388,188,544,204,12.2f}; // the same speaker, measured at another height
            a.region=9;a.contact={466,204};a.isolated=kind==OwnWords;
            if(a.isolated){block(names,97,47,136,51,0xffff);block(cells,97,47,136,51,back|pane);}
            quads.push_back(a);
        }
        if(kind==Pane)block(cells,130,50,142,60,back|pane);
        expect(HudLabels::separate(f,cells.data(),w,nullptr,quads,names.data()),"Bubble scene rejected");
        const WorldCaption* card=nullptr;
        for(const auto& a:f.labels)if(!a.isolated && a.tone==8 && a.left<=4*92 && a.right>=4*142 && a.top<=4*44 && a.bottom>=4*66)card=&a;
        if(!card)for(const auto& a:f.labels)std::printf("case %u label %u %u %u %u at %.2f\n",kind,a.left/4,a.top/4,a.right/4,a.bottom/4,a.metres);
        expect(card,"A bubble stayed on the flat interface or lost a part");
        if(std::abs(card->metres-12)>=.3f || card->band>=0)std::printf("case %u bubble at %.2f, band %.2f\n",kind,card->metres,card->band);
        expect(std::abs(card->metres-12)<.3f && card->band<0,"A bubble left its speaker");
        // All of it, with the tail, has left the interface for one distance.
        for(unsigned y=44;y<69;++y)for(unsigned x=92;x<142;++x) {
            if(y>=66 && (x<113 || x>=117))continue;
            if(!(f.coverage[y*w+x]&0x80))throw std::runtime_error("A part of a bubble stayed on the interface");
            if(kind==Number)continue; // a hit has a distance of its own
            for(const auto& a:f.labels)if(!a.isolated && a.left<=4*x && a.right>4*x && a.top<=4*y && a.bottom>4*y)
                expect(std::abs(a.metres-card->metres)<.3f,"Two distances in one bubble");
        }
    }
    std::puts("Speech bubbles. Tail, border, emblem, number, own words, low name and window. Whole at the speaker.");
}
int main(int argc,char** argv) try {
    if(argc==2 && std::string_view(argv[1])=="--tracking"){trackingMatrix();return 0;}
    if(argc==2 && std::string_view(argv[1])=="--hud-handoff"){
        Fixture eyes;
        expect(eyes.open(true),"No software eye target");
        unsigned failed=0;
        for(auto test:{Scene::End::Same,Scene::End::Different,Scene::End::Swizzle,Scene::End::Missing,
                       Scene::End::Size,Scene::End::Format,Scene::End::Foreign,Scene::End::Ordinary,
                       Scene::End::Cleared,Scene::End::Unrelated}){
            try {Scene{eyes.d.Get(),eyes.c.Get()}.lateIcons(false,eyes,test);}
            catch(const std::exception& e){++failed;std::printf("Case %u failed. %s\n",unsigned(test),e.what());}
        }
        for(bool flat:{false,true}) {
            try {Scene{eyes.d.Get(),eyes.c.Get()}.nativeDetails(flat,true);}
            catch(const std::exception& e){++failed;std::printf("Resolved controls failed. %s\n",e.what());}
        }
        return failed?1:0;
    }
    if(argc==2 && (std::string_view(argv[1])=="--control-depth" ||
                   std::string_view(argv[1])=="--control-depth-hardware")){
        Fixture eyes;
        const bool software=std::string_view(argv[1])=="--control-depth";
        if(!eyes.open(software)){
            expect(!software,"No software eye target");
            return 77;
        }
        eyes.controlOptics();
        return 0;
    }
    if(argc==2 && std::string_view(argv[1])=="--late-controls"){
        Fixture eyes;
        expect(eyes.open(true),"No software eye target");
        for(bool flat:{false,true}) {
            Scene{eyes.d.Get(),eyes.c.Get()}.lateIcons(flat,eyes);
            Scene{eyes.d.Get(),eyes.c.Get()}.nativeDetails(flat);
        }
        return 0;
    }
    panelTransition();sweepPanel();continuousDesk();placement();slide();movement();crowd();rangeChecks();turning();sourceCadence();verticalOffset();acquireAndOrbit();movingContact();headShake();emblems();unseenNames();floating();floating(2);bubbles();spriteChecks();
    Fixture f;
    const bool warp=test::software(argc,argv);
    if(!f.open(warp))return 77;
    f.windowRelief();mapCellOwners();mapTips(f);
    fullPass(f.d.Get(),f.c.Get());
    f.theaterNames();
    f.run();f.billboard();f.minification();f.lettering();f.fractionalPlate();f.overlaps();f.foreignNames();f.nameUnderBar();f.tooMany();f.displacedCover();f.cover();f.sameAsGame();f.steadyCover(argc==1);f.slidingCover(argc==1);f.underWater();
    Scene{f.d.Get(),f.c.Get()}.tally(argc==1);
    Scene{f.d.Get(),f.c.Get()}.softArt();
    Scene{f.d.Get(),f.c.Get()}.tintedText();
    Scene{f.d.Get(),f.c.Get()}.namePass(1);
    Scene{f.d.Get(),f.c.Get()}.namePass(2);
    for(bool late:{false,true}) {
        Scene{f.d.Get(),f.c.Get()}.confirmation(late,true,false,&f);
        Scene{f.d.Get(),f.c.Get()}.confirmation(late,false);
        Scene{f.d.Get(),f.c.Get()}.confirmation(late,true,true);
    }
    for(bool flat:{false,true}) {
        Scene{f.d.Get(),f.c.Get()}.lateIcons(flat,f);
        Scene{f.d.Get(),f.c.Get()}.nativeDetails(flat);
    }
    for(bool direct:{false,true})Scene{f.d.Get(),f.c.Get()}.run(direct);
    for(int i=1;i<=3;++i)Scene{f.d.Get(),f.c.Get()}.run(true,i,i==2?&f:nullptr);
    for(bool readable:{false,true})for(bool gap:{false,true})
        Scene{f.d.Get(),f.c.Get()}.combat(readable,gap);
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"HUD test failed: %s\n",e.what());
    return 1;
}
