// HeadView::place uses the player renderer's seat and world-pair types.
#ifndef GW2VR_LAB
#define GW2VR_LAB
#endif
#include "WalkAnchor.h"
#include "PointerRig.h"
#include "EyeWarp.h"
#include "WorldStereo.h"
#include "FrameLens.h"
#include "BoomClearance.h"
#include "CameraTrack.h"
#include "ViewHistory.h"
#include "ConeOverlap.h"
#include "HeadView.h"
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>

namespace {
using namespace DirectX;
using namespace vr;
void require(bool ok,const char* text) {if(!ok) throw std::runtime_error(text);}
XMVECTOR vec(const float* p) {return XMVectorSet(p[0],p[1],p[2],0);}
void store(float* p,FXMVECTOR v) {
    XMFLOAT3 xyz;
    XMStoreFloat3(&xyz,v);
    p[0]=xyz.x;p[1]=xyz.y;p[2]=xyz.z;
}
void same(FXMVECTOR v,FXMVECTOR u,const char* what) {
    require(XMVector3NearEqual(v,u,XMVectorReplicate(.0001f)),what);
}
XMVECTOR world(const good_render::Camera& c,FXMVECTOR v) {
    const auto up=vec(c.up),f=vec(c.front),r=XMVector3Cross(up,f);
    return XMVectorAdd(XMVectorScale(r,XMVectorGetX(v)),
        XMVectorSubtract(XMVectorScale(up,XMVectorGetY(v)),XMVectorScale(f,XMVectorGetZ(v))));
}
good_render::Camera camera(const WalkAvatar& a,float pitch,float yaw,float reach) {
    const auto axes=XMMatrixRotationRollPitchYaw(pitch,yaw,0);
    good_render::Camera c{};
    c.aspect=16.f/9.f;c.fov=XMConvertToRadians(70.f);
    store(c.front,axes.r[2]);store(c.up,axes.r[1]);
    auto pivot=XMVectorAdd(vec(a.position),XMVectorSet(0,1.9f,0,0));
    store(c.position,XMVectorSubtract(pivot,XMVectorScale(axes.r[2],reach)));
    return c;
}
// Compare the analytical bound with independently rotated finite segments.
// Source and tested arms differ because a readback can arrive during a turn.
void turnClearanceSweep() {
    constexpr unsigned n=BoomRay::side;
    std::array<float,n*n> depth{};
    BoomField field;
    WalkAnchor anchor;
    WalkAvatar avatar{{-17,3.8f,14},true};
    unsigned checks=0,permitted=0,restricted=0;
    constexpr float pi=3.14159265f;
    for(int i=0;i<384;++i) {
        const float yaw=(i-192)*pi/87, height=1.65f+float(i%9);
        const auto c=camera(avatar,.45f*std::cos(yaw),-yaw,12);
        const auto source=BoomRay::from(c,anchor.measure(c,avatar,16,height,yaw));
        require(source.length>=15.99f,"Invalid test arm");
        const float seat=3.5f+.25f*float(i%54);
        auto now=source;
        now.pivot[0]+=.12f*std::sin(yaw);
        now.pivot[2]+=.09f*std::cos(yaw);
        const float bias=.08f*std::sin(yaw*2);
        now.axis[0]=std::cos(bias)*source.axis[0]-std::sin(bias)*source.axis[2];
        now.axis[2]=std::sin(bias)*source.axis[0]+std::cos(bias)*source.axis[2];
        depth.fill(0);
        for(unsigned j=0;j<6;++j) depth[n*(n/2)+j]=.08f/26.f;
        const int x=int(n/2)+((i*29)%25)-12;
        const int y=int(n/2)+((i*37)%13)-6;
        const float z=seat-BoomRay::start+.29f*float(i%7-3);
        depth[n*y+x]=.08f/z;
        require(field.read(source,depth.data(),n*sizeof(float),1000),"Turn sweep probe failed");
        const float arc=field.turnArc(now,seat,1100);
        require(arc>=0 && arc<=.14901f,"Turn clearance out of range");
        if(!(arc>0))continue;
        ++permitted;
        if(arc<.148f) ++restricted;
        const float u=(float(2*x+1)/n-1)*BoomRay::xSlope;
        const float v=(1-float(2*y+1)/n)*BoomRay::ySlope;
        const auto f=vec(source.axis);
        const auto r=XMVector3Normalize(XMVector3Cross(XMVectorSet(0,1,0,0),f));
        const auto up=XMVector3Cross(f,r);
        const auto point=XMVectorAdd(XMVectorSubtract(vec(source.pivot),vec(now.pivot)),
            XMVectorAdd(XMVectorScale(f,z+BoomRay::start),
                        XMVectorAdd(XMVectorScale(r,z*u),XMVectorScale(up,z*v))));
        for(int a=-32;a<=32;++a) {
            const auto m=XMMatrixRotationY(arc*float(a)/32);
            const auto d=XMVector3TransformNormal(vec(now.axis),m);
            const float t=std::clamp(XMVectorGetX(XMVector3Dot(point,d)),BoomRay::start,seat);
            const auto gap=XMVector3Length(XMVectorSubtract(point,XMVectorScale(d,t)));
            require(XMVectorGetX(gap)+1e-4f>=.46f+.016f*(seat-BoomRay::start),
                    "Swept arm intersects measured obstruction");
            ++checks;
        }
    }
    require(permitted>=120 && restricted>=10 && checks>=7800,"Turn sweep lacks coverage");
}

void boomAngles() {
    turnClearanceSweep();
    WalkAvatar avatar{{29,5,6},true};
    WalkAnchor anchor;
    for(int i=-180;i<=180;i+=6) {
        float angle=XMConvertToRadians(float(i));
        auto c=camera(avatar,.62f*std::sin(angle),angle*1.8f,12.f);
        auto seat=anchor.measure(c,avatar,15.3f,9.2f,angle);
        const auto ray=BoomRay::from(c,seat);
        require(ray.length>16.f && ray.matches(ray),"Invalid camera ray");
        const auto actual=XMVectorAdd(vec(c.position),world(c,vec(ray.eye.position)));
        const auto requested=XMVectorAdd(vec(ray.pivot),XMVectorScale(vec(ray.axis),BoomRay::start));
        same(actual,requested,"Camera test did not start near the avatar");
        const auto q=ray.eye.orientation;
        auto heading=XMVector3Rotate(XMVectorSet(0,0,-1,0),XMVectorSet(q[0],q[1],q[2],q[3]));
        same(world(c,heading),vec(ray.axis),"Line test changed with capture pitch or azimuth");
        const auto facing=vec(seat.forward);
        require(ray.shorten(c,8,seat),"Contact rejected");
        same(vec(seat.forward),facing,"Camera collision changed heading");
        same(vec(seat.pos),XMVectorAdd(vec(ray.pivot),XMVectorScale(vec(ray.axis),8)),"Shortened path");
        Eye left,right;
        left.position[0]=-.032f;right.position[0]=.032f;
        require(seat.apply(c,left) && seat.apply(c,right),"Collision failed eye transform");
        auto centre=XMVectorScale(XMVectorAdd(vec(left.position),vec(right.position)),.5f);
        same(XMVectorAdd(vec(c.position),world(c,centre)),vec(seat.pos),"Stale contact transform");
        require(std::abs(XMVectorGetX(XMVector3Length(XMVectorSubtract(vec(right.position),vec(left.position))))-.064f)<1e-5f,
                "Contact altered IPD");
    }
    BoomLimit limit;
    limit.measured(8,500);
    require(limit.distance(16,500)==8,"No contact");
    limit.measured(40,620);
    require(limit.distance(16,620)==8,"Single miss released obstruction");
    limit.measured(40,879);
    require(limit.distance(16,879)==8,"Did not retain the wall during a turn");
    limit.measured(40,900);
    require(limit.distance(16,900)>8 && limit.distance(16,900)<8.06f,"Instant camera rebound");
    limit.measured(5,916);
    require(limit.distance(16,916)==5 && limit.distance(3,916)==3,"Contact missed or extended zoom");
    BoomField field;
    const auto c=camera(avatar,0,0,12);
    const auto ray=BoomRay::from(c,anchor.measure(c,avatar,15,1.65f,0));
    const auto turned=BoomRay::from(c,anchor.measure(c,avatar,15,1.65f,.28f));
    constexpr auto stride=BoomRay::side+1;
    std::array<float,stride*BoomRay::side> depth{};
    const auto submit=[&](){return field.read(ray,depth.data(),stride*sizeof(float),1000);};
    constexpr auto middle=BoomRay::side/2;
    depth[middle*stride+middle]=.08f;
    require(submit() && field.distance(ray,1010)==40.f,"One ray blocked the seat");
    for(float& v:depth) v=.01f;
    require(submit() && std::abs(field.distance(ray,1010)-9.1f)<1e-4f,"Wrong reversed-Z distance");
    const float seated=field.distance(ray,1010);
    require(field.turnArc(ray,seated,1010)>.148f,"A straight wall disabled a tangent turn");
    require(field.turnArc(ray,seated,1166)==0 && field.turnArc(ray,seated,950)==0,
            "Old contact data reopened the turn window");
    auto shifted=ray;
    shifted.pivot[0]+=.9f;
    require(field.turnArc(shifted,seated,1010)==0,"A cut or large step reused turn clearance");
    const auto close=.08f/(seated-BoomRay::start);
    for(int side:{-1,1}) {
        const auto adjacent=middle*stride+middle+5*side;
        depth[adjacent]=close;
        require(submit(),"Side point field");
        const float arc=field.turnArc(ray,seated,1010);
        require(arc>.015f && arc<.055f,"Side obstruction failed to bound the complete turn");
        depth[adjacent]=.01f;
    }
    depth[middle*stride+middle]=close;
    require(submit() && !field.turnArc(ray,seated,1010),"An obstacle inside the seating volume allowed a turn");
    require(field.distance(ray,1350)==0 && field.distance(ray,950)==0,"Stale wall");
    depth.fill(0);
    for(unsigned y=middle-3;y<=middle+3;++y)
        for(unsigned x=middle-14;x<middle-9;++x) depth[y*stride+x]=.01f;
    require(submit() && field.distance(ray,1010)==40.f,"Unrelated side wall blocked camera");
    require(field.distance(turned,1010)>9 && field.distance(turned,1010)<10,"Turn outran the sampled wall");
    depth[33]=std::numeric_limits<float>::quiet_NaN();
    require(!submit() && field.distance(ray,1010)==0,"Invalid depth treated as obstruction");
}
void steadyWall() {
    WalkAvatar avatar{{29,5,6},true};
    WalkAnchor anchor;
    auto ray=[&](float yaw,float back,float heading=0.f) {
        const auto c=camera(avatar,.6f*std::sin(yaw),yaw,12);
        return BoomRay::from(c,anchor.measure(c,avatar,back,4.8f,heading));
    };
    BoomLimit plain,stable;
    BoomContact contact;
    float first=0,excursion=0,filtered=0;
    float hit=0;
    uint64_t sample=0;
    // A new depth result every eight stereo pairs. A single depth field
    // cannot confirm its own outlier. A head turn loses the wall entirely
    // for over a second and reveals it again at a different level of detail.
    for(int i=0;i<480;++i) {
        uint64_t now=1000+10*i;
        const auto probe=ray(.022f*i,5.f);
        if(i%8==0) {
            sample=now;
            hit=i==40?2.5f:i>=80&&i<240?40.f:4.f+.04f*std::sin(float(i));
        }
        plain.measured(hit,now);
        stable.measured(contact.observe(probe,hit,sample,now),now);
        const float old=plain.distance(probe.length,now);
        const float smooth=stable.distance(probe.length,now);
        if(i==30) first=smooth;
        if(i>30) {
            excursion=std::max(excursion,std::abs(old-first));
            filtered=std::max(filtered,std::abs(smooth-first));
        }
    }
    require(first>=3.95f && first<=4.05f && excursion>1.f && filtered<.001f,
            "Static wall followed a changing game camera");
    const auto fixed=ray(0,5);
    require(contact.observe(fixed,2.5f,5800,5800)>3.9f &&
            contact.observe(fixed,2.5f,5800,5840)>3.9f &&
            contact.observe(fixed,2.55f,5880,5880)<2.6f,
            "Closer contact ignored or confirmed with a repeated depth field");
    require(contact.observe(ray(1,5,.25f),2.1f,5890,5890)==2.1f,
            "Real mouse turn retained a stale contact");
    require(contact.observe(ray(1,8,.25f),40,5900,5900)==40,
            "Changing zoom retained an unrelated wall");
    for(int i=0;i<80;++i) {
        avatar.position[0]+=.005f;
        const uint64_t now=5910+10*i;
        require(contact.observe(ray(1,8,.25f),2.f,now,now)==2.f,"Slow walking ignored a real obstruction");
    }
    require(contact.observe(fixed,40,1,1)==40,"Clock reset inherited an old contact");
    contact={};
    require(contact.observe(fixed,0,0,1000)==0 && contact.observe(fixed,4.f,1000,1204)==4.f,
            "First asynchronous result missed the wall at slow startup");
    require(contact.observe(fixed,4.f,1000,1234)==0 && contact.observe(fixed,40,1204,1290)==40,
            "Slow startup contact persisted without a second depth field");
    require(contact.observe(fixed,3.f,1290,1340)==0 && contact.observe(fixed,3.f,1340,1410)==3.f &&
            contact.observe(fixed,0,0,1650)==3.f && contact.observe(fixed,40,2550,2670)==40,
            "Short loss of depth and a real scene gap were treated alike");
    // Actual sequence of the Gendarran transient. Three probes saturated
    // at the near stop. The camera used to snap forward almost ten metres
    // and remain there for all subsequent clear probes.
    contact={};
    BoomLimit seat;
    const auto open=ray(0,13);
    uint64_t probe=3000;
    const auto feed=[&](float d) {
        probe+=78;
        for(unsigned i=0;i<6;++i) {
            const auto at=probe+10+i*12;
            seat.measured(contact.observe(open,d,probe,at),at);
            if(seat.distance(open.length,at)<open.length) return false;
        }
        return true;
    };
    for(int i=0;i<18;++i) require(feed(40),"Clear path shortened");
    for(float d:{1.8f,1.8f,1.8f,40.f,40.f,40.f,2.385f,2.879f,3.185f,40.f,40.f})
        require(feed(d),"Moving obstruction latched the resting camera");
    for(int i=0;i<5;++i) require(feed(3.25f),"Late wall accepted before qualification");
    require(!feed(3.25f),"A persistent late wall was ignored");
    require(contact.observe(ray(0,13,.3f),2.f,probe+90,probe+90)==2.f,"Moving turn needs instant clearance");
    std::printf("Stationary wall restraint | peak %.3f -> %.3f m in 480 simulated pairs.\n",excursion,filtered);
}

void wheelSeat() {
    WalkAvatar a{{29,5,6},true};
    WalkAnchor anchor;
    SeatFit fit;
    WheelZoom zoom;
    uint64_t now=5000;
    auto frame=[&](float reach,bool event=false,float pitch=0.f,float yaw=0.f,int dt=33) {
        const auto c=camera(a,pitch,yaw,reach);
        now+=dt;
        const auto orbit=OrbitSample::read(c.position,c.front,a.position);
        zoom.observe(orbit,now,event?now-5:0);
        auto eye=anchor.measure(c,a,15.3f,9.2f,0);
        require(fit.apply(c,eye,zoom.target()),"Wheel camera lost");
        return eye;
    };
    const auto radius=[](const auto& eye){return std::hypot(eye.pos[0]-eye.avatar[0],eye.pos[2]-eye.avatar[2]);};
    const auto start=frame(12);
    for(int i=0;i<400;++i) {
        a.position[0]+=.03f;
        const float yaw=.05f*i,pitch=1.44f*std::sin(.24f*i);
        const auto obs=frame(12,i%5==1,pitch,yaw);
        require(obs.valid && std::abs(zoom.target().reach-12)<.0001f &&
                std::abs(radius(obs)-radius(start))<.0001f,"Head turning looked like a wheel zoom");
        auto c=camera(a,pitch,yaw,12);
        c.position[0]+=.5f*std::cos(yaw);c.position[2]-=.5f*std::sin(yaw);
        auto offset=OrbitSample::read(c.position,c.front,a.position);
        require(offset.valid && std::abs(offset.reach-12.f)<.0001f && std::abs(offset.side-.5f)<.0001f,
                "Shoulder offset changed reach");
    }
    zoom.pause(now);
    for(float d:{10.f,4.f,1.f,7.f,12.f}) frame(d);
    require(std::abs(zoom.target().reach-12)<.0001f,"Camera collision without a wheel event moved the seat");
    frame(12,true);frame(4);frame(12);
    require(std::abs(zoom.target().reach-12)<.0001f,"One bad camera packet changed the zoom");
    frame(12,false,0,0,280);
    for(int trip=0;trip<100;++trip) {
        float last=radius(start);
        for(int i=0;i<=20;++i) {
            const auto seat=frame(12-.3f*i,i%4==0,.9f*std::cos(float(i)),.27f*i);
            require(seat.valid && radius(seat)<=last+.0001f,"Zoom reversed during a head turn");
            last=radius(seat);
        }
        const auto nearer=frame(6);
        require(radius(nearer)<radius(start) && std::abs(zoom.target().reach-6)<.001f,
                "A genuine wheel movement was lost");
        frame(6,false,0,0,210);
        frame(6,true);frame(8);frame(10);
        const auto returned=frame(12);
        frame(12,false,0,0,180);
        require(std::abs(radius(returned)-radius(start))<.0001f,"Round trip zoom drift");
    }
    frame(12,true);frame(20);
    const auto farthest=frame(24);
    require(farthest.valid && radius(farthest)>radius(start),"No wheel headroom");
    frame(24,true);frame(.1f);
    const auto close=frame(.1f);
    require(close.valid && std::abs(radius(close)-.85f)<.001f,"First person swallowed the seat");
    const auto held=zoom.target();
    zoom.pause(now);
    zoom.observe({10,1.9f,0,true},now+16,now-4);
    frame(13);frame(13);
    require(zoom.target().reach==held.reach,"A menu wheel packet survived a world gap");
    // Desktop is already back at its limit when the first scroll arrives
    // after Alt+Tab. Relative-to-previous-frame zoom used to stay stuck.
    zoom.pause(now);
    frame(12,true);frame(12);
    require(std::abs(radius(frame(12))-radius(start))<.0001f,"First genuine wheel after focus was lost");
    zoom.reset();
    frame(12);frame(12,true);
    frame(6,false,0,0,330);frame(6);
    require(std::abs(zoom.target().reach-12)<.001f,"Stale wheel survived loading");
    zoom.reset();
    const auto clipped=frame(.1f);
    frame(2,true);frame(4);frame(8);
    const auto recovered=frame(12);
    require(radius(clipped)<1 && std::abs(radius(recovered)-radius(start))<.0001f,
            "Short initial orbit permanently capped wheel range");
    zoom.pause(now);
    for(int i=0;i<12;++i) {
        const auto locked=frame(2.f,false,.6f,i*.34f);
        same(vec(locked.pos),vec(recovered.pos),"Focus or look changed the chosen zoom");
    }
    auto src=camera(a,0,0,10);
    same(vec(anchor.measure(src,a,8,5,0,2).pos),vec(src.position),"Wheel changed Orbit mode");
    ZoomSmoothing easing;
    double pairTime=double(now);
    auto previous=easing.pair({12,4,0,true},pairTime);
    const OrbitSample goal{6,2,.5f,true};
    for(int i=0;i<45;++i) {
        const auto v=easing.pair(goal,pairTime+=13);
        require(v.reach<=previous.reach && v.reach>=6 && previous.reach-v.reach<1.7f &&
                v.rise<=previous.rise && v.side>=previous.side && easing.pair(goal,pairTime).reach==v.reach,
                "Stereo pair smoothing overshot or changed between eyes");
        previous=v;
    }
    require(previous.reach==6 && !easing.pair({},pairTime).valid,"Leaving Fixed Mode retained the seat");
    std::puts("PASS: wheel, oblique turns, first scroll after Alt+Tab, clipped starts and 100 return trips.");
}


void viewFit() {
    // Real slider values from the report. Compare the two seats under a
    // perfect source aim so control lag cannot hide an origin error.
    WalkAvatar player{{22,3,-7},true};
    WalkAnchor anchor;
    unsigned samples{},outside{},after{};
    double beforeClose{},afterClose{},beforeCentre{},afterCentre{};
    for(float degrees:{54.f,70.f,78.f}) for(float arm:{5.f,9.f,14.f,18.f})
    for(float oldBack:{10.f,15.3f,16.f}) {
        SeatFit fit;
        WalkObserver initial{};
        for(int i=0;i<360;++i) {
            auto c=camera(player,1.44f*std::sin(.11f*i),i*.0174532925f,arm);
            c.fov=XMConvertToRadians(degrees);
            auto original=anchor.measure(c,player,oldBack,9.2f,0,0);
            auto view=original;
            fit.apply(c,view);
            require(view.valid && view.margin>=SeatFit::reserve-.001f,"guard allowed an exposed view origin");
            if(i) same(vec(initial.pos),vec(view.pos),"Turning the head moved the seat");
            else initial=view;
            const float v=std::tan(c.fov*.5f),h=c.aspect*v;
            for(float eyeOffset:{-.035f,.035f}) {
                auto observe=[&](const WalkObserver& obs) {
                    Eye eye;
                    const auto& shift=obs.local.translation;
                    eye.position[0]=shift[0]+eyeOffset;eye.position[1]=shift[1];eye.position[2]=-shift[2];
                    eye.left=-1.16f+eyeOffset;eye.right=1.16f+eyeOffset;eye.down=-1.1f;eye.up=1.1f;
                    return ConeOverlap::measure(eye,h,v);
                };
                auto a=observe(original),b=observe(view);
                require(a.central() && b.central() && b.centre>.999f,"central view missed with aligned head");
                ++samples;outside+=!original.margin;after+=!view.margin;
                beforeClose+=a.close;afterClose+=b.close;
                beforeCentre+=a.centre;afterCentre+=b.centre;
            }
        }
    }
    require(!after && outside>samples/2 && afterClose>beforeClose && afterCentre>beforeCentre,
            "seat did not improve projection support");
    std::printf("View fit %u eyes | exposed seats %u -> %u | 5m coverage %.3f -> %.3f | central 20m %.3f -> %.3f\n",
        samples,outside,after,beforeClose/samples,afterClose/samples,beforeCentre/samples,afterCentre/samples);
    SeatFit fit;
    auto sample=[&](float distance) {
        auto src=camera(player,0,0,distance);
        auto v=anchor.measure(src,player,15.3f,9.2f,0,0);
        fit.apply(src,v);
        return player.position[2]-v.pos[2];
    };
    const float a=sample(16),b=sample(8),c=sample(16);
    require(a==b && b==c && c==sample(0),"Native camera collision displaced the stable seat");
    fit.reset();
    require(sample(8)<a,"new world inherited a zoom limit");
    fit.reset();
    auto sweep=[&](float reach,float rise,float pitch,float yaw,bool scroll,float desk) {
        auto src=camera(player,pitch,yaw,reach);
        src.position[1]+=rise-1.9f;
        auto v=anchor.measure(src,player,15.3f,9.2f,desk);
        fit.apply(src,v,scroll?OrbitSample{reach,rise,0,true}:OrbitSample{});
        require(v.valid,"lost stereo seat");
        return v;
    };
    // The stairs changed the orbit's pivot as well as its radius. Keep
    // using that moving source to reconstruct a fixed world-space eye.
    auto first=sweep(15.24f,7.08f,.227f,0,true,0);
    auto back=[&](const WalkObserver& v) {
        return std::hypot(v.pos[0]-player.position[0],v.pos[2]-player.position[2]);
    };
    require(back(first)>8.35f && back(first)<8.55f &&
            first.pos[1]-player.position[1]>8.1f && first.margin>=SeatFit::reserve-.001f &&
            first.pos[1]-player.position[1]<1.251f*back(first),
            "High pivot hid the character at level head pitch");
    for(int i=0;i<420;++i) {
        float t=float(i)*.037f,desk=i<210 ? 0.f : .33f*std::sin(t);
        auto v=sweep(i%3?4.8f:15.24f,i%3?4.1f:7.08f,1.35f*std::sin(t),t,false,desk);
        require(std::abs(back(v)-back(first))<.0001f && std::abs(v.pos[1]-first.pos[1])<.0001f,
                "Pivoting at a step changed the seat radius or height");
        if(i<210) same(vec(first.pos),vec(v.pos),"Head yaw moved the VR origin");
        auto src=camera(player,1.35f*std::sin(t),t,i%3?4.8f:15.24f);
        src.position[1]+=(i%3?4.1f:7.08f)-1.9f;
        Eye e{};
        require(v.apply(src,e),"Pivoting lost the eye");
        same(XMVectorAdd(vec(src.position),world(src,vec(e.position))),vec(v.pos),
             "Stable seat reused a stale camera transform");
    }
    float distance=0;
    for(float z:{.1f,.4f,.6f,.8f,1.f,1.2f,1.5f,2.f}) {
        auto v=sweep(15.24f*z,7.08f,.31f,1.5f,true,0);
        require(back(v)>distance,"Wheel zoom no longer changes the fitted seat");
        distance=back(v);
    }
    same(vec(sweep(15.24f,7.08f,.3f,.8f,true,0).pos),vec(first.pos),"Zoom round trip drift");
    fit.reset();
    const float initial=back(sweep(0,1.65f,0,0,true,0));
    require(initial>=.84f && back(sweep(12,4,0,0,true,0))>initial,"Zoom stuck after short initial boom");
    std::puts("PASS: changing orbit radius and elevation, fixed seat, desk yaw, explicit zoom and world reset.");
}

void headsetFit() {
    const auto& lenses=vr::audit::frameLenses;
    const auto f=StereoFraming::from(std::atan(lenses[0].down),std::atan(lenses[0].up),
                                     std::atan(lenses[1].down),std::atan(lenses[1].up));
    const float rad=StereoFraming::rad;
    require(f.lowerSlope>1.57f && f.lowerSlope<1.59f &&
            std::abs((f.top-f.bottom)/rad-109.762f)<.01f,"incorrect Frame limits");
    require(StereoFraming::from(NAN,.6f,-.5f,.6f).lowerSlope==0 &&
            StereoFraming::from(-.6f,.6f,-.5f,0).lowerSlope==0,
            "invalid view calibrated the camera");
    WalkAvatar a{{-120.12f,226.13f,37.57f},true};
    WalkAnchor anchor;
    SeatFit fit;
    auto pose=[&](float reach,float pivot,float yaw,float pitch,bool scroll,StereoFraming optics) {
        auto c=camera(a,-pitch,-yaw,reach);
        c.position[1]+=pivot-1.9f;
        auto o=anchor.measure(c,a,15.3f,9.2f,0,0);
        require(o.valid,"invalid observer");
        fit.apply(c,o,scroll?OrbitSample{reach,pivot,0,true}:OrbitSample{},optics);
        return o;
    };
    auto orig=pose(14.85f,7.17f,0,-13*rad,true,f);
    const auto back=a.position[2]-orig.pos[2],height=orig.pos[1]-a.position[1];
    require(back>8.1f && back<8.4f && height<8.4f && height>8.f &&
            height<=back*f.lowerSlope+.001f,"feet cropped or calibrated seat misplaced");
    auto target=fit.aim(orig,70*rad);
    auto wide=StereoFraming::from(-1.05f,.86f,-1.046f,.865f,-1.04f,1.032f);
    const auto room=wide.aim(2.63f,-2.94f,70*rad,16.f/9.f,15.24f);
    const auto high=wide.aim(8.45f,1.27f,70*rad,16.f/9.f,15.24f);
    const float raised=.68f;
    for(float yaw : {-1.f,0.f,1.f}) {
        const auto advanced=high.cover(yaw,raised,.12f);
        const auto capture=raised+advanced.pitch;
        require(capture>18*rad && capture<25*rad && raised-capture<=20.01f*rad,
                "Upward head turn lost the river horizon or overhead target");
        for(float v : {raised,.80f,.90f,1.f,1.2f}) {
            const float now=v+high.offset(yaw,v).pitch;
            const float next=v+.001f+high.offset(yaw,v+.001f).pitch;
            require(now>=v-20.01f*rad && next>now && next-now<.0016f,
                    "Elevated capture reversed or pinned the pitch");
        }
    }
    const auto down=room.offset(2.4f,-20*rad);
    require(std::abs(down.pitch)<1e-5f && room.offset(0,0).pitch< -9.f*rad,
            "lost distant skyline or level calibration");
    // The desktop must continue to follow pitch, including when
    // recovering the horizon on a downhill view.
    for(int i=0;i<360;i+=5) {
        const float yaw=i*rad;
        float lastAim=-56.f*rad+room.offset(yaw,-56.f*rad).pitch;
        for(int deg=-55;deg<=45;++deg) {
            const float pitch=deg*rad;
            const float aimPitch=pitch+room.offset(yaw,pitch).pitch;
            require(aimPitch>=lastAim+.44f*rad && aimPitch<=lastAim+1.6f*rad,
                    "horizon adjustment pinned or reversed the vertical axis");
            if(deg<0) require(aimPitch<=pitch+.00001f && aimPitch>=pitch-10.001f*rad,
                             "downhill correction exceeded the field margin");
            lastAim=aimPitch;
        }
    }
    const auto wall=wide.aim(2.63f,-2.94f,70*rad,16.f/9.f,3.f);
    const auto broad=wide.aim(2.63f,-2.94f,70*rad,2.65f,15.24f);
    for(float dir:{1.f,-1.f}) {
        const float yaw=dir*1.72f,pitch=-.2f;
        const auto still=room.offset(yaw,pitch);
        StereoFraming::Sweep sweep;
        uint64_t t=20;
        sweep.update(room,0,pitch,0,t,1);
        for(float rate:{0.f,.10f,-.1f,NAN}) {
            auto v=sweep.update(room,dir*.0005f,pitch,rate,t+=15,1);
            require(sweep.advance==0.f && v.yaw==room.offset(dir*.0005f,pitch).yaw,
                    "head jitter engaged extra steering");
        }
        for(int k=1;k<=80;++k)
            sweep.update(room,yaw*float(k)/80,pitch,dir*1.1f,t+=16,1);
        auto moving=sweep.update(room,yaw,pitch,dir*1.1f,t+=16,1);
        require(moving.pitch==still.pitch && moving.yaw*dir>5*rad &&
                moving.yaw*dir<=8*rad,"lost leading visibility or changed pitch");
        for(int k=0;k<150;++k) {
            auto held=sweep.update(room,yaw,pitch,0,t+=16,1);
            require(held.yaw==moving.yaw && held.pitch==moving.pitch,
                    "stopping a turn pulled the game view back");
        }
        require(wall.cover(yaw,pitch,dir).yaw==still.yaw &&
                broad.cover(yaw,pitch,dir).yaw==still.yaw,"no room to turn the game lens");
        for(int k=1;k<=12;++k)
            sweep.update(room,yaw-dir*k*rad,pitch,-dir,t+=16,1);
        require(sweep.advance*dir<0,"old leading edge survived a reversal");
        require(sweep.update(room,yaw,pitch,dir,t+=16,2).yaw==still.yaw,
                "recenter inherited an old gaze direction");
        float x=yaw;
        for(int k=0;k<94;++k) {
            x=std::remainder(x+dir*rad,360.f*rad);
            sweep.update(room,x,pitch,dir,t+=16,2);
        }
        require(sweep.advance*dir>=7.99f*rad,"lost leading edge across signed wrap");
        sweep.update(room,x,pitch,0,t+=160,2);
        require(!sweep.advance,"stale pose retained leading edge");
    }
    for(int i=0;i<360;++i) {
        const float yaw=i*rad;
        for(float pitch:{-.75f,-.3f,0.f,.3f,.75f}) for(float dir:{1.f,-1.f}) {
            const auto base=room.offset(yaw,pitch);
            const auto led=room.cover(yaw,pitch,dir*8.f*rad);
            if(base.yaw==led.yaw) continue;
            require((led.yaw-base.yaw)*dir>=0.f && led.pitch==base.pitch &&
                    std::abs(led.yaw)<=8*rad,"new edge shifted in the wrong direction");
            // Independently project an eye corner from world coordinates
            // into the commanded desktop orbit, including the IPD margin.
            const float extent=dir>0?room.right:room.left;
            const float right=dir*(28.f*std::tan(extent)+.1f);
            const float x=right*std::cos(yaw)-28.f*std::sin(yaw)*std::cos(pitch);
            const float z=right*std::sin(yaw)+28.f*std::cos(yaw)*std::cos(pitch)-room.back;
            const float y=room.abovePivot+28.f*std::sin(pitch);
            const float aimYaw=yaw+led.yaw,aimPitch=pitch+led.pitch;
            const float side=std::cos(aimYaw)*x+std::sin(aimYaw)*z;
            const float depth=room.reach+std::cos(aimPitch)*(std::cos(aimYaw)*z-std::sin(aimYaw)*x)+std::sin(aimPitch)*y;
            require(dir*side<depth*std::tan(room.halfGame-1.49f*rad),
                    "advance lost the reserved trailing ray");
        }
    }
    require(target.offset(0,0).pitch<0.f && target.offset(1,0).yaw==0.f &&
            f.aim(back,1,115*rad).budget==0 && f.aim(back,1,44*rad).budget==0,
            "unnecessary or unsafe lens steering");
    float last=0;
    for(int i=0;i<720;++i) {
        const float yaw=(i-360)*rad,pitch=1.4f*std::sin(4*yaw);
        const auto v=pose(i%2?3.5f:14.85f,i%2?3.43f:7.17f,yaw,pitch,false,i%3?f:StereoFraming{});
        same(vec(orig.pos),vec(v.pos),"head turn, collision or stale lens changed a locked seat");
        const auto shift=fit.aim(v,70*rad).offset(yaw,pitch);
        const auto ref=target.offset(yaw,pitch);
        require(shift.yaw==ref.yaw && shift.pitch==ref.pitch &&
                std::abs(shift.yaw)<=4*rad && std::abs(shift.pitch)<=10*rad,
                "native orbit collision or turn changed the alignment guide");
    }
    for(int i=0;i<720;++i) {
        const float z=.2f+.002f*i;
        const auto zoomed=pose(14.85f*z,1.65f+5.52f*z,0,0,true,f);
        const float distance=a.position[2]-zoomed.pos[2];
        require(distance+.0002f>=last,"wheel zoom reversed the camera");
        last=distance;
    }
    for(float pivot:{1.9f,7.17f}) {
        float lastBack=0,lastHeight=0;
        for(int i=0;i<=1500;++i) {
            const float d=.01f*i;
            const auto seat=pose(d,1.65f+(pivot-1.65f)*d/14.85f,0,0,true,f);
            const float distance=a.position[2]-seat.pos[2],h=seat.pos[1]-a.position[1];
            require(distance+.0001f>=lastBack && h+.0001f>=lastHeight &&
                    (!i || (distance-lastBack<.012f && h-lastHeight<.012f)),
                    "Continuous scroll changed direction or hit a vertical step");
            lastBack=distance;
            lastHeight=h;
        }
    }
    same(vec(orig.pos),vec(pose(14.85f,7.17f,2,1,true,f).pos),"headset fitting drifted after wheel motion");
    fit.reset();
    require(fit.aim(orig,70*rad).budget==0.f,"another map inherited the lens correction");
    std::printf("Frame seat %.3f m back, %.3f m up. 720 pivots, no shift at fixed zoom.\n",back,height);
}

void deskSetback() {
    const auto& eye=vr::audit::frameLenses;
    const float rad=StereoFraming::rad;
    const auto optics=StereoFraming::from(std::atan(eye[0].down),std::atan(eye[0].up),
        std::atan(eye[1].down),std::atan(eye[1].up),std::atan(eye[0].left),std::atan(eye[1].right));
    auto narrow=optics;
    narrow.left=narrow.right=0;
    WalkAvatar a{{4,9,3},true};
    WalkAnchor anchor;
    auto sample=[&](const good_render::Camera& c,SeatFit& fit,OrbitSample z,StereoFraming f) {
        auto o=anchor.measure(c,a,15.3f,9.2f,0,0);
        require(o.valid && fit.apply(c,o,z,f),"Invalid horizontal framing");
        return o;
    };
    const auto metres=[&](const WalkObserver& o) {
        return std::hypot(a.position[2]-o.pos[2],a.position[0]-o.pos[0]);
    };
    // The former joint fit remains the height reference. Exercise the
    // approach to first person, compact windows and wide views.
    unsigned steps=0;
    for(float aspect:{.8f,1.f,4.f/3,16.f/9,21.f/9})for(float pivot:{1.65f,4.f,6.35f,9.f}) {
        float last=0;
        SeatFit oldFit,newFit;
        for(int i=1;i<=230;++i){
            const float reach=.1f*i;
            auto c=camera(a,0,0,reach);
            c.aspect=aspect;c.position[1]+=pivot-1.9f;
            const OrbitSample z{reach,pivot,0,true};
            const auto base=sample(c,oldFit,z,narrow);
            const auto seat=sample(c,newFit,z,optics);
            const float back=metres(seat),prior=metres(base);
            require(std::abs(seat.pos[1]-base.pos[1])<.00001f,"Pullback altered height");
            require(back>=prior-.0001f && back<=prior+1.1001f && back>=last-.0001f,
                    "Wheel reversed with horizontal pullback");
            if(prior<=2.5f || aspect<=1.f)require(std::abs(back-prior)<.0001f,"Changed tight framing");
            last=back;++steps;
        }
    }
    // Reconstruct a 16:9 zoom that yielded 7.802 m back and 7.826 m
    // above the feet. Sweep the entire orbit without moving the desk.
    constexpr OrbitSample z{14.189f,6.35f,0,true};
    SeatFit oldFit,newFit;
    unsigned views=0;
    float minimumSide=100,minimumVertical=100,peakNear=0;
    WalkObserver ref{};
    for(int yaw=-180;yaw<180;yaw+=2)for(int pitch=-88;pitch<=88;pitch+=2) {
        auto c=camera(a,-pitch*rad,-yaw*rad,z.reach);
        c.fov=70.015f*rad;c.position[1]+=z.rise-1.9f;
        const auto seat=sample(c,newFit,z,optics);
        if(!views) {
            ref=seat;
            const auto was=sample(c,oldFit,z,narrow);
            const float h=seat.pos[1]-a.position[1],back=metres(seat);
            require(std::abs(metres(was)-7.802f)<.002f && std::abs(h-7.826f)<.002f &&
                    back>8.55f && back<8.65f && std::atan2(h,back)<42.5f*rad,
                    "Long zoom did not clear the skill row");
            std::printf("Fixed seat %.3f -> %.3f back, %.3f high, feet %.2f -> %.2f deg down.\n",
                        metres(was),back,h,std::atan2(h,metres(was))/rad,std::atan2(h,back)/rad);
        }
        same(vec(ref.pos),vec(seat.pos),"Head rotation moved the desk");
        const float v=std::tan(.5f*c.fov),h=v*c.aspect;
        const auto& t=seat.local.translation;
        const float side=(t[2]*h-std::abs(t[0]))/std::hypot(1.f,h);
        const float vertical=((t[2]+2.f)*v-std::abs(t[1]))/std::hypot(1.f,v);
        minimumSide=std::min(minimumSide,side);
        minimumVertical=std::min(minimumVertical,vertical);
        peakNear=std::max(peakNear,std::abs(t[1])/v-t[2]);
        if(std::abs(pitch)<=18)require(seat.margin>=SeatFit::reserve-.001f,"Exposed near horizon");
        ++views;
    }
    require(minimumSide>=SeatFit::reserve && minimumVertical>=SeatFit::reserve,"Pullback lost clearance");
    std::printf("Fixed seat %u wheel samples, %u views, side %.3f m, vertical at 2 m %.3f m, "
                "worst near gap along capture axis %.3f m.\n",steps,views,minimumSide,minimumVertical,peakNear);
}

void nativeRange() {
    constexpr float rad=StereoFraming::rad;
    const auto& e=vr::audit::frameLenses;
    const auto headset=StereoFraming::from(std::atan(e[0].down),std::atan(e[0].up),
        std::atan(e[1].down),std::atan(e[1].up),std::atan(e[0].left),std::atan(e[1].right));
    WalkAvatar a{{18.7f,240.17f,177.82f},true};
    WalkAnchor anchor;
    SeatFit fit;
    const auto sample=[&](good_render::Camera c,OrbitSample zoom,bool match,double now=0) {
        auto eye=anchor.measure(c,a,2.8f,1.9f,0,0);
        require(eye.valid && fit.apply(c,eye,zoom,headset,match,now),"Wheel camera placement");
        return eye;
    };
    // The chosen reach comes from the same camera/feet pair. An asymmetric
    // display can have a small downward game pitch even at level gaze.
    for(float aspect:{1.f,16.f/9,21.f/9}) for(float shoulder:{-.34f,0.f,.25f}) {
        float last=0;
        for(unsigned i=1;i<=280;++i) {
            const float reach=.1f*i;
            const float rise=1.65f+.357f*reach;
            const float fov=70.015f*rad;
            const float pitch=headset.deskPitch(fov,aspect);
            auto c=camera(a,-pitch,0,reach);
            c.aspect=aspect;c.fov=fov;c.position[1]+=rise-1.9f;c.position[0]+=shoulder;
            auto z=OrbitSample::read(c.position,c.front,a.position);
            const auto view=sample(c,z,true);
            const float back=a.position[2]-view.pos[2];
            require(back+.0001f>=last && back>=.8499f,"Matched wheel reversed or lost the close-up guard");
            last=back;
            if(reach>5.f) {
                same(vec(view.pos),vec(c.position),"GW2 and VR zoom at neutral gaze disagree");
                require(std::abs(std::hypot(back,view.pos[1]-a.position[1]-z.rise)-reach)<.0001f,
                        "Horizontal or vertical orbit component lost");
            } else if(reach<=3.f)
                same(vec(view.pos),vec(sample(c,z,false).pos),"Matched zoom interfered with close-ups");
        }
    }
    const OrbitSample zoom{15.24f,7.084f,0,true};
    auto neutral=camera(a,3.189f*rad,0,zoom.reach);
    neutral.position[1]+=zoom.rise-1.9f;
    const auto shortSeat=sample(neutral,zoom,false),longSeat=sample(neutral,zoom,true);
    const float back=a.position[2]-longSeat.pos[2],height=longSeat.pos[1]-a.position[1];
    require(std::abs(back-15.216f)<.01f && std::abs(height-7.932f)<.06f,"Level gaze missed the recorded camera");
    float last=a.position[2]-shortSeat.pos[2];
    for(unsigned i=0;i<=40;++i) {
        const auto eye=sample(neutral,zoom,i>0,10.+10.*i);
        const float at=a.position[2]-eye.pos[2];
        require(at+.0001f>=last && at-last<.25f,"Range switch jumped or reversed");
        last=at;
    }
    require(std::abs(last-back)<.0001f,"Range switch stopped early");
    for(int yaw=-180;yaw<180;yaw+=3)for(int pitch=-85;pitch<=85;pitch+=5) {
        auto c=camera(a,pitch*rad,yaw*rad,(yaw&1)?3.f:zoom.reach);
        c.position[1]+=zoom.rise-1.9f;
        const auto eye=sample(c,zoom,true);
        same(vec(eye.pos),vec(longSeat.pos),"Looking around or passing a step changed full zoom");
    }
    std::printf("Full zoom %.3f m back, %.3f m above feet. Native %.3f m back, %.3f m up. Compact %.3f m back.\n",
                back,height,a.position[2]-neutral.position[2],neutral.position[1]-a.position[1],
                a.position[2]-shortSeat.pos[2]);
}
void cameraModes() {
    WalkAvatar a{{29,5,6},true};
    WalkAnchor steady,exact;
    for(float distance:{15.f,7.f,2.f,.25f}) {
        for(int i=0;i<36;++i) {
            auto c=camera(a,i?.55f*std::sin(i*.4f):0.f,i*.1745329f,distance);
            const auto shared=exact.measure(c,a,8,5,0,2);
            const auto level=steady.measure(c,a,8,5,0,1);
            require(shared.valid && level.valid,"Camera mode unavailable");
            same(vec(shared.pos),vec(c.position),"Exact origin mismatch");
            same(vec(shared.local.translation),XMVectorZero(),"Exact mode translated twice");
            same(vec(level.pos),XMVectorSet(29,6.9f,6-distance,0),"Head movement changed steady seat");
            Eye eye;eye.position[0]=.032f;eye.position[2]=-.13f;
            require(shared.apply(c,eye),"Exact pose failed");
            same(world(c,vec(eye.position)),XMVectorSet(.032f,0,.13f,0),"Exact mode dropped IPD or lean");
        }
    }
    auto c=camera(a,0,0,12);
    c.position[0]+=.6f;
    same(vec(steady.measure(c,a,8,5,0,1).pos),vec(c.position),"Shoulder offset lost");
    require(!steady.measure(c,a,8,5,0,3).valid,"Unknown policy accepted");
}
void footTimeline() {
    for(int hz:{30,60,120}) for(int stride:{1,2}) {
        if(hz==30 && stride==2) continue;
        CameraTrack poses;
        WalkFollow footsteps;
        WalkAnchor anchor;
        const auto path=[](double t)->WalkAvatar {
            return {{float(29.+3.*std::sin(.00165*t)),5,6},true};
        };
        int game=0;
        float old[2]{},v[2]{},peak[2]{},positionError[2]{};
        double energy[2]{};
        for(int eye=0;eye<960;++eye) {
            const auto ms=1000.+12.5*eye;
            while(1000.+1000.*game/hz<=ms) {
                const auto tick=1000.+1000.*game/hz;
                auto a=path(1000.+1000.*(game-game%stride)/hz);
                auto c=camera(a,0,float(.7*std::sin(.003*tick)),14);
                poses.record(7,tick,c.position,0,.4f,.3f,a.position,uint64_t(tick));
                a.position[0]=0; // never retain game-owned data
                ++game;
            }
            const auto tick=uint64_t(1000.+62.5*std::floor((ms-1050.)/62.5));
            const auto packet=path(double(tick));
            auto c=camera(packet,0,float(.7*std::sin(.003*tick)),14);
            const auto p=poses.at(7,ms);
            const auto seat=footsteps.sample(packet,tick,7,p);
            const auto shown=anchor.measure(c,seat,8,5,p.desk,0,p.position);
            require(p.hasFeet && shown.valid,"No fresh avatar in a moving world");
            const float u[]{packet.position[0],shown.pos[0]};
            for(int j=0;j<2;++j) {
                const float speed=80*(u[j]-old[j]);
                if(eye>20) {
                    peak[j]=std::max(peak[j],std::abs(speed));
                    positionError[j]=std::max(positionError[j],std::abs(u[j]-path(ms).position[0]));
                    energy[j]+=(speed-v[j])*(speed-v[j]);
                }
                v[j]=speed;old[j]=u[j];
            }
        }
        std::printf("Fixed walk %d Hz, stride %d, peak m/s %.3f -> %.3f, RMS speed change %.3f -> %.3f, max lag %.3f -> %.3f m\n",
            hz,stride,peak[0],peak[1],std::sqrt(energy[0]/939.),std::sqrt(energy[1]/939.),positionError[0],positionError[1]);
        require(peak[1]<5.1f && energy[1]<.01*energy[0] && positionError[1]<.19f,
                "Repeated source position or slow scenes made walking hitch");
    }
    CameraTrack t;
    WalkFollow active;
    WalkAvatar a{{29,5,6},true};
    auto c=camera(a,0,0,14);
    t.record(4,200,c.position,0,0,0,a.position,200);
    a.position[0]=29.2f;
    t.record(4,232,c.position,.07f,.2f,.3f,a.position,232);
    const auto before=t.at(4,245);
    a.position[0]=29.3f;
    t.record(4,245,c.position,.12f,.3f,.4f,a.position,245);
    const auto after=t.at(4,245);
    require(std::abs(before.desk-after.desk)<1e-5f && after.x==.3f && after.y==.4f,
            "Early camera update jumped in yaw or delayed the pointer");
    same(vec(before.feet),vec(after.feet),"Early walking update snapped to last packet");
    WalkAvatar scene{{29,5,6},true};
    const auto recent=active.sample(scene,190,4,t.at(4,266));
    require(recent.position[0]>29.1f,"Live observer stayed on the old mesh");
    same(vec(active.sample(scene,200,4,{}).position),vec(recent.position),"Missing packet rewound the observer");
    same(vec(active.sample(scene,200,5,{}).position),vec(scene.position),"Old position crossed generation");
    a.position[0]=40;
    t.record(4,260,c.position,0,0,0,a.position,260);
    same(vec(t.at(4,260).feet),vec(a.position),"Interpolated across a teleport");
    same(vec(active.sample(scene,244,4,t.at(4,261)).position),vec(scene.position),"Old world accepted a teleport");
    t.record(4,276,c.position,0,0,0,nullptr,276);
    require(!t.at(4,280).hasFeet,"Missing avatar reused");
    a.position[0]=INFINITY;
    t.record(4,292,c.position,0,0,0,a.position,292);
    require(!t.at(4,296).hasFeet && t.at(4,296).valid,"Invalid avatar contaminated camera");
}
// Delayed, quantized GW2 updates at different source and headset
// rates. Measure translation relative to the pivot, including the old
// exact-position control. Keep real vertical collision and shoulder shift.
// Measure the motion of a distant pivot independently of the headset
// pose. Every sample goes through the same feed as game camera steering.
void steadyOrbit() {
    constexpr float rad=XM_PI/180.f;
    auto delta=[](float a,float b){return std::remainder(a-b,XM_2PI);};
    const WalkAvatar feet{{29,5,6},true};
    WalkAnchor anchor;
    const auto source=camera(feet,0,0,12.f);
    const auto arm=OrbitSample::read(source.position,source.front,feet.position);
    const auto origin=anchor.measure(source,feet,2.8f,1.9f,0,2);
    require(origin.valid && arm.valid,"Missing orbit fixture");
    float worstRms=0,worstStep=0,worstFast=0,worstDrift=0;
    for(unsigned mode:{1u,3u,4u})for(int hz:{60,72,80,90,120,144}) {
        HeadSampleFeed feed;
        feed.enable(true);
        unsigned number=0;
        auto sample=[&](float yaw,float pitch,OrbitDamping::Source route,float roll=.31f){
            const auto when=int64_t(1000000000)+int64_t(number++)*1000000000/hz;
            XMFLOAT4 q;
            XMStoreFloat4(&q,XMQuaternionRotationRollPitchYaw(pitch,yaw,roll));
            const auto offset=feed.publish(feed.ticket(),uint64_t(when/1000000),0,q.x,q.y,q.z,q.w,when,route);
            const auto raw=feed.read(),m=feed.camera();
            require(raw.valid && m.valid && raw.sequence==m.sequence && m.epoch==raw.epoch &&
                    raw.stamp==m.stamp && raw.displayTimeNs==m.displayTimeNs &&
                    std::abs(delta(raw.yaw,yaw))<.000002f && std::abs(raw.pitch-pitch)<.000002f,
                    "A steering correction leaked into the headset pose or changed the sample clock");
            const auto rotation=XMQuaternionRotationRollPitchYaw(m.pitch,m.yaw,roll);
            XMFLOAT4 observed;std::memcpy(&observed,m.orientation,sizeof observed);
            require(std::abs(XMVectorGetX(XMVector4Dot(rotation,XMLoadFloat4(&observed))))>.999999f,
                    "Camera quaternion lost its roll");
            require(std::abs(delta(m.yaw,raw.yaw+offset.yaw))<.000002f &&
                    std::abs(m.pitch-raw.pitch-offset.pitch)<.000002f,"Camera and pivot diverged");
            return offset;
        };
        OrbitDamping::Source route{42,mode};
        Eye before[2];WalkObserver old=origin;
        double noise=0,quiet=0,motion=0,steady=0;
        float py=0,pp=0,fy=0,fp=0;
        for(int i=0;i<hz*3;++i){
            const float t=float(i)/hz;
            const float y=.42f+.070f*rad*std::sin(XM_2PI*9*t);
            const float p=-.13f+.050f*rad*std::sin(XM_2PI*12*t);
            const auto offset=sample(y,p,route);
            const auto m=feed.camera();
            if(i>=hz) {
                const auto sq=[](double u){return u*u;};
                noise+=sq(y-.42f)+sq(p+.13f);quiet+=sq(m.yaw-.42f)+sq(m.pitch+.13f);
                motion+=sq(y-py)+sq(p-pp);steady+=sq(m.yaw-fy)+sq(m.pitch-fp);
            }
            py=y;pp=p;fy=m.yaw;fp=m.pitch;
            // Canted physical eyes, with roll. Only their midpoint moves.
            Eye eyes[2],filtered[2];
            for(int k=0;k<2;++k) {
                const auto cant=XMQuaternionRotationRollPitchYaw(0,k?.075f:-.075f,0);
                for(bool smooth:{false,true}){
                    auto& eye=smooth?filtered[k]:eyes[k];
                    XMFLOAT4 r;
                    const auto q=XMQuaternionRotationRollPitchYaw(smooth?fp:p,smooth?fy:y,.31f);
                    XMStoreFloat4(&r,XMQuaternionMultiply(cant,q));
                    std::memcpy(eye.orientation,&r,sizeof r);
                    eye.position[0]=k?.032f:-.032f;
                }
            }
            auto direct=origin,target=origin;
            direct.orbitOffset=offset;
            require(direct.orbit(source,arm,eyes[0],eyes[1]) &&
                    target.orbit(source,arm,filtered[0],filtered[1]),"Orbit solve failed");
            same(vec(direct.pos),vec(target.pos),"Direct and steering pivot differ");
            if(i) {
                auto late=old;
                require(late.lateOrbit(source,arm,before,eyes,offset),"Late correction failed");
                same(vec(late.pos),vec(target.pos),"Orbit correction applied twice on refresh");
            }
            before[0]=eyes[0];before[1]=eyes[1];old=direct;
        }
        const auto rms=float(std::sqrt(quiet/noise)),step=float(std::sqrt(steady/motion));
        worstRms=std::max(worstRms,rms);worstStep=std::max(worstStep,step);
        require(rms<.30f && step<.30f,"Resting orbit still vibrates");
        // A long turn made only of tiny increments crosses the wrap at
        // the back. Test the complete delta, then an abrupt reversal.
        for(float sign:{1.f,-1.f}) {
            const float end=sign*(XM_PI+rad);
            double sum=0;
            sample(sign*(XM_PI-rad),.15f,route);
            float previous=feed.camera().yaw;
            for(int j=1;j<=5*hz;++j) {
                const float f=std::min(1.f,float(j)/(4*hz));
                sample(sign*(XM_PI-rad+2*rad*f),.15f+.6f*rad*f,route);
                auto m=feed.camera();
                const auto inc=delta(m.yaw,previous);
                require(std::abs(inc)<.01f && inc*sign>=-.000002f,"Wrapped camera reversed or jumped");
                sum+=inc;previous=m.yaw;
            }
            const float drift=std::abs(delta(previous,end))/rad;
            worstDrift=std::max(worstDrift,drift);
            require(drift<.0002f && std::abs(sum/rad-sign*2)<.0003 &&
                    std::abs(feed.camera().pitch-.15f-.6f*rad)<.000002f,"A slow turn lost angle");
        }
        for(float rate:{60.f,120.f,200.f}) {
            for(int i=0;i<hz;++i) {
                const float yaw=rate*rad*float(i<hz/2?i:hz-i)/hz;
                sample(yaw,0,route);
                worstFast=std::max(worstFast,std::abs(delta(feed.camera().yaw,yaw))/rad);
            }
        }
        require(worstFast<.045f,"Deliberate turn lag");
        sample(0,0,route);
        const auto bias=sample(.001f,0,route);
        require(bias.yaw<-.0004f,"Quiet correction missing");
        auto clear=[&](OrbitOffset b) {require(!b.yaw && !b.pitch,"Stale correction survived a discontinuity");};
        clear(sample(.0011f,0,{43,mode}));clear(sample(.0012f,0,{43,mode+1}));
        clear(sample(.0013f,0,{}));clear(sample(.0014f,0,route));
        number+=hz;
        clear(sample(.0015f,0,route));
        const auto ticket=feed.ticket();
        feed.invalidate();
        clear(feed.publish(ticket,2000,0,0,0,0,1,2000000000,route));
        require(!feed.camera().valid && !feed.read().valid,"Recenter accepted an old camera");
        clear(sample(.0016f,0,route));
        clear(sample(.0017f,1.5f,route));
    }
    std::printf("Orbit damping. 18 scenarios. Max retained RMS %.4f, angular step %.4f, max fast error %.6f deg, final drift %.6f deg.\n",
                worstRms,worstStep,worstFast,worstDrift);
}
void playerCamera() {
    const WalkAvatar avatar{{29.f,5.f,6.f},true};
    WalkAnchor anchor;
    const auto c=camera(avatar,0,0,12.f);
    const auto arm=OrbitSample::read(c.position,c.front,avatar.position);
    const auto base=anchor.measure(c,avatar,2.8f,1.9f,0,2);
    const auto eye=[](float yaw,float pitch,float roll,float x) {
        Eye e;XMFLOAT4 q;
        XMStoreFloat4(&q,XMQuaternionRotationRollPitchYaw(pitch,yaw,roll));
        std::memcpy(e.orientation,&q,sizeof q);
        e.position[0]=x;e.position[1]=.16f;e.position[2]=-.19f;
        return e;
    };
    require(base.valid && arm.valid,"Player seat fixture");
    const auto invalid=PlayerCamera{NAN,INFINITY,-INFINITY}.bounded();
    require(!invalid.lift && !invalid.degrees && invalid.percent==100,"Invalid preferences were used");
    // A virtual drag rotates the view, origins and ray as a unit. The
    // level version still has the identical camera gain and optical trim.
    for(const float deg:{-60.f,-22.f,0.f,8.f,55.f})
    for(const float gain:{25.f,100.f,200.f}) {
        const PlayerCamera tuning{0,0,gain,deg};
        const float expected=XMConvertToRadians(deg);
        HeadPoseSample h{};h.valid=true;h.epoch=h.stamp=1;
        auto tracking=tuning.look(h);
        auto steer=tuning.steering(tracking);
        require(tracking.valid && std::abs(tracking.pitch-expected)<.00001f &&
                std::abs(steer.pitch-expected)<.00001f,"Head gain changed a physical drag");
        Eye eyes[]{eye(0,0,0,-.032f),eye(0,0,0,.032f)};
        for(bool orbit:{false,true}) {
            auto seat=base;
            require(seat.adjust(c,tuning),"Mouse tilt rejected");
            same(vec(seat.pos),vec(base.pos),"Tilt moved the Fixed observer");
            if(orbit) {
                require(seat.orbit(c,arm,eyes[0],eyes[1]),"Pitch lost the Orbit boom");
                const float drop=std::min(arm.reach*std::sin(expected),arm.rise);
                require(std::abs(seat.pos[1]-avatar.position[1]-arm.rise+drop)<.0001f,
                        "Mouse pitch and camera boom disagree");
                auto late=base;
                require(late.adjust(c,tuning) && late.lateOrbit(c,arm,eyes,eyes),"Late pitch rejected");
                same(vec(late.pos),vec(seat.pos),"Late camera applied a second tilt");
            }
            const auto rig=PointerRig::locate(h,eyes[0],eyes[1],0,seat.pos,avatar.position,orbit,3,tuning);
            require(rig.time && std::abs(rig.deskPitch-expected)<.00001f &&
                    std::abs(rig.pitch-expected)<.00001f,"Drag missed the targeting ray");
            auto sum=XMVectorZero();
            for(auto e:eyes) {
                require(seat.apply(c,e),"Mouse elevation lost an eye");
                require(std::abs(e.orientation[0]-std::sin(expected*.5f))<.00001f,
                        "Mouse elevation was doubled or discarded");
                sum=XMVectorAdd(sum,XMVectorScale(world(c,vec(e.position)),.5f));
            }
            same(XMVectorAdd(vec(c.position),sum),vec(rig.origin),"Tilted hand moved away from the eyes");
        }
    }
    std::puts("Vertical drag. 30 Fixed and Orbit seats matched stereo, native aim, hand and head gain.");
    for(float sign:{-1.f,1.f}) {
        const PlayerCamera change{5*sign,30*sign,sign<0?25.f:200.f};
        auto seat=base;
        require(seat.adjust(c,change) && seat.adjust(c,change),"Camera placement failed");
        same(vec(seat.pos),XMVectorAdd(vec(base.pos),XMVectorSet(0,5*sign,0,0)),"Offset moved the camera horizontally or accumulated");
        const auto rotation=XMQuaternionRotationRollPitchYaw(sign*XM_PI/6.f,0,0);
        for(int step=-20;step<=20;++step) {
            float yaw=float(step)*XM_PI/20;
            const auto centre=eye(yaw,.23f,.08f,0);
            const Eye eyes[]{eye(yaw-.07f,.23f,.08f,-.032f),eye(yaw+.07f,.23f,.08f,.032f)};
            auto cameraPose=seat;
            require(cameraPose.orbit(c,arm,eyes[0],eyes[1]),"Offset orbit failed");
            auto delayed=seat;
            require(delayed.lateOrbit(c,arm,eyes,eyes),"Offset late orbit failed");
            same(vec(delayed.pos),vec(cameraPose.pos),"Late orbit drifted on the same pose");
            auto clean=base;
            require(clean.adjust(c,{0,0,change.percent}) && clean.orbit(c,arm,eyes[0],eyes[1]),"Zero-height orbit failed");
            same(vec(cameraPose.pos),XMVectorAdd(vec(clean.pos),XMVectorSet(0,change.lift,0,0)),"Orbit lost vertical position");
            HeadPoseSample h{};h.valid=true;h.epoch=h.stamp=1;h.yaw=yaw;h.pitch=.23f;
            std::copy_n(centre.orientation,4,h.orientation);
            const auto rig=PointerRig::locate(h,eyes[0],eyes[1],0,cameraPose.pos,avatar.position,true,3,change);
            require(rig.time,"Pointer rejected a tilted rig");
            auto facing=[](const float* q) {
                return XMVector3Rotate(XMVectorSet(0,0,-1,0),XMVectorSet(q[0],q[1],q[2],q[3]));
            };
            const auto rendered=XMVector3Rotate(facing(h.orientation),rotation);
            same(facing(rig.q),rendered,"Pointer missed camera tilt");
            const auto native=change.look(h);
            same(XMVectorSet(-std::sin(native.yaw)*std::cos(native.pitch),std::sin(native.pitch),
                            -std::cos(native.yaw)*std::cos(native.pitch),0),rendered,"Culling aim missed camera tilt");
            XMVECTOR centreWorld=XMVectorZero();
            for(const auto& e:eyes) {
                auto placed=e;
                require(cameraPose.apply(c,placed),"Tilted eye rejected");
                same(facing(placed.orientation),XMVector3Rotate(facing(e.orientation),rotation),"Tilt altered binocular tracking");
                centreWorld=XMVectorAdd(centreWorld,XMVectorScale(world(c,vec(placed.position)),.5f));
            }
            same(XMVectorAdd(vec(c.position),centreWorld),vec(rig.origin),"Tilted lean and pointer disagree");
        }
        auto rear=seat;
        for(float yaw:{-.0005f,.0005f,-XM_PI+.00001f,XM_PI-.00001f}) {
            const auto head=eye(yaw,0,0,0);
            auto test=seat;
            require(test.orbit(c,arm,head,head),"Gain lost the orbit near the rear");
            if(std::abs(yaw)<1)
                require(std::abs((test.pos[0]-avatar.position[0])/(arm.reach*yaw)-change.percent*.01f)<.002f,
                        "Orbit centre gain incorrect");
            else if(yaw<0)rear=test;
            else require(XMVectorGetX(XMVector3Length(XMVectorSubtract(vec(test.pos),vec(rear.pos))))<.002f,
                         "Orbit jumped behind player");
        }
        require(seat.adjust(c,{}),"Cannot return to neutral");
        same(vec(seat.pos),vec(base.pos),"Zero did not restore the original seat");
    }
}
void orbitLimits() {
    const WalkAvatar a{{29,5,6},true};
    const auto c=camera(a,.2f,-.45f,12.f);
    const auto arm=OrbitSample::read(c.position,c.front,a.position);
    WalkAnchor anchor;
    const auto native=anchor.measure(c,a,2.8f,1.9f,.1f,2);
    Eye e{};
    e.orientation[3]=1;
    auto invalid=native;
    auto shortArm=arm;
    shortArm.reach=0;
    require(!invalid.orbit(c,shortArm,e,e),"Invented an orbit for a first-person pose");
    Eye broken=e;
    broken.orientation[0]=std::numeric_limits<float>::quiet_NaN();
    require(!invalid.orbit(c,arm,e,broken),"Used a malformed second eye");
    same(vec(invalid.pos),vec(native.pos),"Failed orbit left a partial translation");

    // A steep nod crosses a pole where the horizontal direction flips.
    // The correction should have faded to zero before this can happen.
    for(float sign:{-1.f,1.f}) {
        auto previous=vec(native.pos);
        for(int i=0;i<=3000;++i) {
            XMFLOAT4 q;
            const auto pitch=sign*(75.f+.01f*i)*XM_PI/180;
            XMStoreFloat4(&q,XMQuaternionRotationRollPitchYaw(pitch,1.5f,0));
            std::memcpy(e.orientation,&q,sizeof q);
            auto pose=native;
            const bool corrected=pose.orbit(c,arm,e,e);
            if(i==0 || i==3000) require(corrected,"Steep but usable heading was dropped");
            if(i==1500) same(vec(pose.pos),vec(native.pos),"Moved the pivot at a pole");
            auto position=vec(pose.pos);
            if(i) require(XMVectorGetX(XMVector3Length(XMVectorSubtract(position,previous)))<.05f,
                          "Orbit jumped near vertical");
            previous=position;
        }
    }
}
// The tracker can be continuous while the same live picture rewinds.
// Model only the algebra of Session::present with an open arm, no physical
// head motion or contact and the same request on successive 80 Hz frames.
void retiredPicture() {
    constexpr float deg=.01745329252f;
    const WalkAvatar actor{{0,0,0},true};
    const OrbitSample arm{14,1.9f,0,true};
    Eye eyes[2]{};
    for(int i=0;i<2;++i) {
        eyes[i].position[0]=i?.032f:-.032f;
        eyes[i].orientation[3]=1;
    }
    enum class End { Release,World,Changed,Cut };
    unsigned rewinds=0;
    for(unsigned mode:{0u,2u})for(int sign:{-1,1})for(double gap:{64.99,65.01})
    for(auto reason:{End::Release,End::World,End::Changed,End::Cut}) {
        if(reason!=End::Release && gap<65)continue;
        CameraTrack track;
        float desk=0;
        const auto post=[&](double time,float angle,bool held,uint64_t world) {
            desk+=angle;
            const auto c=camera(actor,0,-desk,14);
            track.record(world,time,c.position,desk,.5f,.5f,actor.position,uint64_t(time),c.front,held);
        };
        post(1000,0,false,1);
        for(int i=1;i<=7;++i)post(1000+25*i,sign*18*.22f*deg,true,1);
        const auto source=camera(actor,0,-desk,14);
        const auto sample=track.at(1,1175);
        float drawn=sample.desk;
        WalkAnchor anchor;
        auto scene=anchor.measure(source,actor,14,1.9f,drawn,mode);
        SeatFit fit;
        require(scene.valid && (mode || fit.apply(source,scene,arm)) &&
                scene.pan(source,sample.turn.advance(32),drawn),"missing worker lead");
        PairTurn latch;
        struct Pose {float yaw,x,z;};
        const auto show=[&](const TrackedView& latest) {
            auto pose=scene;
            if(mode)require(pose.lateOrbit(source,arm,eyes,eyes),"missing orbit");
            const auto turn=latch.forDisplay(1,sample.turn,latest,true);
            float yaw=drawn;
            pose.presentPan(source,sample.turn,turn,yaw,mode?2.94f:1.44f);
            for(auto eye:eyes)require(pose.apply(source,eye),"invalid eye after retirement");
            latch.submitted(std::remainder(yaw-drawn,XM_2PI));
            return Pose{yaw,pose.pos[0],pose.pos[2]};
        };
        const auto prior=track.at(1,1227.52);
        const auto before=show(prior);
        const auto approved=latch;
        require(sign*(before.yaw-drawn)>3*deg,"missing prior visible correction");
        const uint64_t world=reason==End::World?2:1;
        const float delta=reason==End::Changed?.22f*deg:reason==End::Cut?.60f:0;
        post(1175+gap,sign*delta,false,world);
        const auto latest=track.at(world,1240.02);
        const auto next=show(latest);
        const float step=sign*(next.yaw-before.yaw)/deg;
        const float move=std::hypot(next.x-before.x,next.z-before.z);
        if(reason==End::Release) {
            // The estimate still moved forward. The previous correction
            // may hold. It may not rewind to the worker in a single frame.
            std::printf("retire mode %u sign %d gap %.2f drawn %.3f prior %.3f target %.3f shown %.3f step %.4f deg %.4f m\n",
                        mode,sign,gap,drawn/deg,before.yaw/deg,latest.desk/deg,next.yaw/deg,step,move);
            require(sign*(latest.desk-before.yaw)>0,"tracker snapped before presentation");
            rewinds+=step<-.05f;
            if(gap<=65)continue;
            require(!latest.turn.steering() && !sample.turn.meets(latest.turn) &&
                    latest.turn.advance(20)==0,"late release restored input authority");
            require(std::abs(step)<.001f && move<.0001f,"different target on the same picture");

            // Never borrow an unshown turn or accept a stale observation.
            const auto deny=[](PairTurn copy,double request,PanWindow picture,TrackedView view,bool active=true) {
                require(!copy.forDisplay(request,picture,view,active).valid,"retired correction escaped its picture");
            };
            auto hidden=approved;
            hidden.submitted(0);
            deny(hidden,1,sample.turn,latest);
            deny(approved,1,sample.turn,latest,false);
            deny(approved,2,sample.turn,latest);
            deny(approved,.5,sample.turn,latest);
            auto other=sample.turn;
            other.sample+=1;
            deny(approved,1,other,latest);
            auto stale=latest;
            stale.retiredDrag-=.01;
            deny(approved,1,sample.turn,stale);
            stale=latest;stale.turn.clock=prior.turn.sample;
            deny(approved,1,sample.turn,stale);
            deny(latch,1,sample.turn,latest); // duplicate eye deadline
            deny(latch,1,sample.turn,prior);  // late old packet
            deny(latch,1,sample.turn,track.at(1,1340.02)); // no live pose

            // The source frame can still be the same at the next eye
            // deadline. A smaller room allowance must win and stay spent.
            auto limited=latch;
            auto pose=scene;
            if(mode)require(pose.lateOrbit(source,arm,eyes,eyes),"missing limited orbit");
            auto turn=limited.forDisplay(1,sample.turn,track.at(1,1252.52),true);
            float tight=drawn;
            require(turn.valid && turn.desk==prior.desk && turn.turn.sample==prior.turn.sample &&
                    pose.presentPan(source,sample.turn,turn,tight,.10f) &&
                    std::abs(tight-drawn)<std::abs(before.yaw-drawn),"retirement bypassed room limit");
            limited.submitted(tight-drawn);
            const auto fixed=pose;
            pose=scene;
            if(mode)require(pose.lateOrbit(source,arm,eyes,eyes),"missing restored orbit");
            turn=limited.forDisplay(1,sample.turn,track.at(1,1265.02),true);
            float wide=drawn;
            require(pose.presentPan(source,sample.turn,turn,wide,1.44f) && std::abs(wide-tight)<1.e-6f &&
                    std::hypot(pose.pos[0]-fixed.pos[0],pose.pos[2]-fixed.pos[2])<.0001f,
                    "old correction grew after room returned");
            deny(limited,1,sample.turn,track.at(1,1277.52)); // no submission this time

            post(1266,0,false,1);
            const auto stillView=track.at(1,1277.52);
            require(std::abs(show(stillView).yaw-before.yaw)<1.e-6f,"still packet shook an old picture");
            const auto paused=track;
            post(1291,0,true,1);
            deny(latch,1,sample.turn,track.at(1,1292));
            track=paused;
            post(1291,sign*.22f*deg,false,1);
            deny(latch,1,sample.turn,track.at(1,1292));
        } else require(next.yaw==drawn,"accepted a new identity on the old picture");
    }
    require(!rewinds,"same picture lost its last approved turn at release");
}

// The native renderer draws on an irregular clock. Read the same mouse
// segment on each display refresh while the game advances independently.
void turnBetweenPairs() {
    constexpr float degree=XM_PI/180;
    const WalkAvatar a{{29,5,6},true};
    const auto source=camera(a,0,0,14.f);
    const int intervals[]{23,19,37,26,28,18,32,21,24,58,29,16};
    const int holds[]{2,3,2,2,3,2,1,3,2,2,3,3,2};
    for(float rate:{34.f,76.f,155.f}) for(float sign:{-1.f,1.f}) {
        struct Clock {CameraTrack path;double post=1000;int game{};} display,worker;
        WalkAnchor arm;
        WalkObserver drawn{};
        PanWindow window{};
        double tick=1050,ready=0;
        int scene=0;
        float yaw=0,now=0,left=0,late=0,heldYaw=0;
        double previousStep=0,lateStep=0;
        int stalls=0,held=0,samples=0;
        // Keep the expected delay causal. Prepare all pairs before their
        // first display and vary the amount of time for which they last.
        for(int i=0;i<630;++i,tick+=1000./90) {
            const auto until=[&](Clock& clock,double t) {
                auto& [timeline,post,game]=clock;
                while(post<=t) {
                    const auto t0=float(post-1450)*.001f;
                    const auto delta=.5f*rate*std::sin(2.f*t0);
                    const auto target=sign*degree*(155.f+.22f*std::round(delta/.22f));
                    timeline.record(1,post,source.position,std::remainder(target,XM_2PI),0,0,
                                    a.position,uint64_t(post),source.front,true);
                    post+=intervals[(game++)%std::size(intervals)];
                }
                return timeline.at(1,t);
            };
            if(tick>=ready) {
                // Reconstruct the information available to that worker.
                const auto t=tick-(22.+(scene%4)*2.);
                const auto before=until(worker,t);
                window=before.turn;
                yaw=before.desk;
                drawn=arm.measure(source,a,14,2,yaw);
                drawn.pan(source,window.advance(35),yaw);
                ready=tick+holds[(scene++)%std::size(holds)]*(1000./90)-.01;
                left=before.desk;
            }
            const auto fresh=until(display,tick);
            auto actual=drawn;
            float result=yaw;
            actual.presentPan(source,window,fresh,result,1.4f);
            if(i>100 && std::abs(std::remainder(fresh.desk-now,XM_2PI))>.001f) {
                const auto delta=std::remainder(fresh.desk-now,XM_2PI);
                const auto prior=std::remainder(left-heldYaw,XM_2PI);
                const auto corrected=std::remainder(result-late,XM_2PI);
                previousStep+=std::abs(prior-delta);
                lateStep+=std::abs(corrected-delta);
                held+=std::abs(prior)<.0003f;
                stalls+=std::abs(corrected)<.0003f;
                ++samples;
                require(std::hypot(actual.pos[0]-drawn.pos[0],actual.pos[2]-drawn.pos[2])<=1.0001f &&
                        std::abs(std::remainder(result-yaw,XM_2PI))<=4.001f*degree,
                        "Overspent the remaining pan range");
            }
            now=fresh.desk;late=result;heldYaw=left;
        }
        std::printf("Turn %+.0f deg/s, %d frames, held %d -> %d, step error %.3f -> %.3f degrees.\n",
                    sign*rate,samples,held,stalls,previousStep/samples/degree,lateStep/samples/degree);
        require(samples>300 && held>samples/3 && stalls<samples/12 && lateStep<previousStep*.8,
                "The display still waited on the worker during a drag");
    }
    // An old worker image must not hold through a fast turn and snap
    // when its successor lands. Test both directions, a long boom, a
    // small correction budget and loss of the reference clock.
    for(float radius:{3.f,14.f,16.f})for(float sign:{-1.f,1.f}) {
        WalkAnchor pivot;
        auto drawn=pivot.measure(source,a,radius,2,0);
        require(drawn.valid,"Test radius outside the supported camera range");
        const PanWindow pair{1200,1210,1209};
        TrackedView latest;
        latest.valid=true;latest.desk=sign*3.f*degree;
        latest.turn={1200,1270,1260};
        float yaw=0;
        auto moved=drawn;
        require(moved.presentPan(source,pair,latest,yaw,1.4f) && sign*yaw>0 &&
                (radius!=14.f || std::abs(yaw-latest.desk)<.05f*degree),"Dropped a fast turn between pairs");
        auto contact=pair;
        contact.turnArc=0;
        Eye seats[2]{};
        require(!contact.covers(seats),"Zero clearance accepted a turn");
        contact.turnArc=.025f;
        for(unsigned i=0;i<2;++i) {
            seats[i].position[1]=.33f;
            require(contact.covers(seats),"Ordinary room movement disabled a turn");
            seats[i].position[0]=.24f;
            require(!contact.covers(seats) && pair.covers(seats),"Large lean escaped wall protection or affected open space");
            seats[i].position[0]=std::numeric_limits<float>::quiet_NaN();
            require(!contact.covers(seats),"Invalid pose accepted a contact turn");
            seats[i]={};
        }
        contact.turnArc=0;
        auto placed=drawn;
        float guarded=0;
        require(!placed.presentPan(source,contact,latest,guarded,1.4f) && guarded==0,
                "Pan changed a blocked seat");
        contact.turnArc=.012f;
        require(placed.presentPan(source,contact,latest,guarded,1.4f) &&
                guarded*sign>0 && guarded*sign<=.012f,"Pan exceeded residual wall clearance");
        for(float room:{.15f,.45f,1.f,1.4f}) {
            latest.desk=sign*20*degree;
            yaw=0;moved=drawn;
            require(moved.presentPan(source,pair,latest,yaw,room) && sign*yaw>0 &&
                    std::abs(yaw)<=4.001f*degree && std::hypot(moved.pos[0]-drawn.pos[0],
                    moved.pos[2]-drawn.pos[2])<=std::min(room,1.f)+.0001f,"Pan crossed the head reserve");
        }
        latest.turn.sample=1300;
        yaw=0;
        require(!drawn.presentPan(source,pair,latest,yaw,1.4f) && yaw==0,"Pan used a stale image");
    }
    // A real missed tick took the same image from 76 to 87 and
    // 99 ms old. Keep its last valid heading across those refreshes.
    PairTurn latch;
    const PanWindow shown{100,3000,2998};
    TrackedView candidate;
    candidate.valid=true;
    candidate.desk=.04f;
    candidate.turn={100,3076,3075};
    require(latch.forDisplay(1,shown,candidate,true).desk==.04f,"Pair missed its initial turn");
    for(double time:{3087.,3099.}) {
        candidate.desk=.08f;candidate.turn.sample=time;
        auto keep=latch.forDisplay(1,shown,candidate,true);
        require(keep.valid && keep.desk==.04f && keep.turn.sample==3076,
                "Expired correction rewound the displayed turn");
    }
    // One live hitch finished two consecutive requests late. The second
    // was already 105 ms old on its very first presentation. It's still
    // entitled to the same actual sample taken 54 ms after that request.
    auto delayed=latch;
    candidate.turn.sample=3127;
    auto handoff=delayed.forDisplay(23,{100,3022,3021},candidate,true);
    require(handoff.valid && handoff.desk==.04f && handoff.turn.sample==3076,
            "Late native pair rewound a turn shared by both exposures");
    require(!delayed.forDisplay(45,{100,3077,3076},candidate,false).valid,
            "A hidden frame kept the last turn alive");
    auto older=latch;
    require(!older.forDisplay(.5,{100,3022,3021},candidate,true).valid,
            "Presentation clock rollback crossed requests");
    auto restarted=latch;
    candidate.turn.clock=201;
    require(!restarted.forDisplay(23,{201,3022,3021},candidate,true).valid,
            "Another camera received the previous requested turn");
    candidate.turn.clock=100;candidate.turn.sample=3099;
    // The same long exposure during a continuous drag. Only a new
    // game-side measurement may renew the window, never a repeated
    // headset refresh or a release. Stay inside the spatial limits.
    auto livePair=shown;
    livePair.dragging=true;
    auto live=candidate;
    live.turn={100,3122,3100};
    live.turn.age=22;
    live.turn.dragging=true;
    live.desk=3.47f*degree;
    PairTurn uninterrupted;
    auto renewed=uninterrupted.forDisplay(1,livePair,live,true);
    require(renewed.valid && renewed.desk==live.desk,
            "Camera held despite an ongoing measured turn");
    WalkAnchor hitch;
    auto scene=hitch.measure(source,a,14,2,0);
    float heading=0;
    require(scene.presentPan(source,livePair,renewed,heading,1.44f) &&
            heading>3.f*degree && heading<4.001f*degree,
            "Late angle was dropped or passed the spatial limit");
    auto old=live.turn;
    old.drag=2998;
    require(!livePair.meets(old),"A repeated input packet renewed a turn");
    auto released=live.turn;
    released.dragging=false;
    require(!livePair.meets(released),"A release renewed a turn");
    auto staleGame=live.turn;
    staleGame.sample=3150;staleGame.drag=3060;
    require(!livePair.meets(staleGame),"A stalled game renewed a turn");
    auto distant=live.turn;
    distant.sample=3161;distant.drag=3155;
    require(!livePair.meets(distant),"Renewal outlived two observation windows");
    require(!shown.meets(live.turn),"New drag renewed a picture with no active turn");
    require(livePair.meets({100,3055,3030}),
            "Release interrupted a normal short exposure");
    require(!latch.forDisplay(2,shown,candidate,true).valid,"Stale turn crossed to a new pair");
    candidate.turn.sample=3077;
    require(latch.forDisplay(2,shown,candidate,true).desk==.08f,"New pair was never admitted");
    candidate.turn={110,3087,3087};
    require(!latch.forDisplay(2,shown,candidate,true).valid,"Expired turn followed a cut");
    candidate.turn={100,3078,3078};
    require(latch.forDisplay(2,shown,candidate,true).valid &&
            !latch.forDisplay(2,shown,candidate,false).valid,"Held turn followed a mode change");
    candidate.turn.sample=3090;
    require(!latch.forDisplay(2,shown,candidate,true).valid,"Turn survived after a hidden frame");
    CameraTrack cuts;
    const auto record=[&](uint64_t gen,double time,float heading,bool pan) {
        cuts.record(gen,time,source.position,heading,0,0,a.position,uint64_t(time),source.front,pan);
        return cuts.at(gen,time);
    };
    const auto first=record(1,2000,.2f,true);
    const auto next=record(1,2025,.25f,true);
    const auto cut=record(1,2050,1.f,true);
    const auto zone=record(2,2070,1.f,true);
    const auto pause=record(2,2210,1.f,true);
    require(first.turn.meets(next.turn) && !next.turn.meets(first.turn) && !next.turn.meets(cut.turn) &&
            !cut.turn.meets(zone.turn) && !zone.turn.meets(pause.turn),"Mouse reference bridged an interruption");
    const auto calm=record(2,2230,1.f,false);
    const auto idle=record(2,2470,.99f,false);
    require(!calm.turn.meets(idle.turn) && idle.turn.advance(40)==0,"Mouse response without a drag");
}
// Cross the ordinary warp displacement limit after loss of the wider
// orbit permission. Both eyes have to pass on the first projection.
// There is no independent fallback for a single eye.
void orbitCliff() {
    const WalkAvatar avatar{{0,0,0},true};
    const auto source=camera(avatar,0,0,14);
    const auto distance=[](const float* a,const float* b) {
        return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
    };
    bool coherent=true;
    for(bool orbit:{false,true})for(float direction:{-1.f,1.f})
    for(float dz:{.02f,.30f})for(float angle:{6.f,6.0831f,6.2f}) {
        WalkAnchor anchor;
        const auto arm=orbit ? OrbitSample{14,1.9f,0,true} : OrbitSample{};
        auto pose=anchor.measure(source,avatar,14,1.9f,0,orbit?2:0);
        auto initial=pose;
        Eye drawn[2]{},fresh[2]{};
        const float yaw=XMConvertToRadians(direction*angle);
        for(unsigned i=0;i<2;++i) {
            const float x=i?.032f:-.032f;
            drawn[i].position[0]=x;
            fresh[i].position[0]=x*std::cos(yaw);
            fresh[i].position[2]=dz-x*std::sin(yaw);
            fresh[i].orientation[1]=std::sin(yaw*.5f);
            fresh[i].orientation[3]=std::cos(yaw*.5f);
        }
        if(orbit)require(initial.orbit(source,arm,drawn[0],drawn[1]),"initial orbit lost");
        const bool wide=pose.lateOrbit(source,arm,drawn,fresh);
        require(wide==(orbit && dz<.28f),"wrong orbit permission");
        bool primary[2]{};
        float shift[2]{};
        Eye used[2]{};
        for(unsigned i=0;i<2;++i) {
            auto before=drawn[i];
            used[i]=fresh[i];
            require(initial.apply(source,before) && pose.apply(source,used[i]),"invalid eye");
            shift[i]=distance(before.position,used[i].position);
            EyeWarp::Constants data{};
            primary[i]=EyeWarp::constants(used[i],512,512,before,{512,512},data,wide);
        }
        const float baseline=distance(used[0].position,used[1].position);
        std::printf("orbit=%d yaw=%+.4f lean=%.2f wide=%d d=%.6f/%.6f primary=%d/%d baseline=%.6fm\n",
                    int(orbit),direction*angle,dz,int(wide),shift[0],shift[1],
                    int(primary[0]),int(primary[1]),baseline);
        coherent&=primary[0] && primary[1] && std::abs(baseline-.064f)<.0001f;
    }
    require(coherent,"lost the common stereo origin at a translation guard");
}
void lateOrbitLimits() {
    orbitCliff();
    const WalkAvatar avatar{{29,5,6},true};
    const auto source=camera(avatar,.2f,-.45f,14.f);
    const OrbitSample arm{14.f,6.f,.3f,true};
    WalkAnchor anchor;
    const auto origin=anchor.measure(source,avatar,2.8f,1.9f,.1f,2);
    const auto distance=[](const float* a,const float* b) {
        return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
    };
    Eye drawn[2]{},fresh[2]{};
    for(float sign:{-1.f,1.f}) {
        for(unsigned j=0;j<2;++j) {
            drawn[j].orientation[3]=1;
            drawn[j].position[0]=(j?1.f:-1.f)*.03776f;
        }
        auto start=origin;
        require(start.orbit(source,arm,drawn[0],drawn[1]),"Missing starting pivot");
        auto last=start;
        for(int i=0;i<=420;++i) {
            const float yaw=XMConvertToRadians(sign*.05f*i);
            for(int j=0;j<2;++j) {
                fresh[j]=drawn[j];
                fresh[j].orientation[1]=std::sin(yaw*.5f);
                fresh[j].orientation[3]=std::cos(yaw*.5f);
            }
            auto exact=origin,bounded=origin;
            require(exact.orbit(source,arm,fresh[0],fresh[1]) && bounded.lateOrbit(source,arm,drawn,fresh),
                    "Legitimate orbit rejected");
            if(distance(start.pos,exact.pos)<=2.f)same(vec(exact.pos),vec(bounded.pos),"Reduced a normal pivot");
            require(distance(bounded.pos,start.pos)<2.701f && distance(bounded.pos,last.pos)<.0124f,
                    "Dropped the pivot at the translation limit");
            require(bounded.apply(source,fresh[0]) && bounded.apply(source,fresh[1]) &&
                    std::abs(distance(fresh[0].position,fresh[1].position)-.07552f)<1.e-5f,"Modified eye separation");
            last=bounded;
        }
        fresh[0]=drawn[0];fresh[1]=drawn[1];fresh[1].position[1]=.3f;
        auto moved=origin;
        require(!moved.lateOrbit(source,arm,drawn,fresh),"Accepted a room jump as a pivot");
    }
}
void orbitTiming() {
    const WalkAvatar a{{29,5,6},true};
    float worst=0,control=0,ipdError=0;
    int samples=0;
    for(int fps:{30,48,60,82}) for(int hz:{72,80,90}) for(float shoulder:{-.4f,0.f,.35f}) {
        CameraTrack t;
        WalkAnchor anchor;
        for(int tick=0,pair=0;pair<3*hz;++pair) {
            const double ms=pair*1000./hz;
            const auto deskAt=[](double ms) {return float(3.03+1.3*std::sin(.0021*ms));};
            const auto yawAt=[](double ms) {return float(.63*std::sin(.003*ms));};
            const auto game=[&](double now) {
                auto c=camera(a,.21f,-deskAt(now-75)-yawAt(now-75),15.24f);
                const auto right=XMVector3Cross(vec(c.up),vec(c.front));
                store(c.position,XMVectorAdd(vec(c.position),XMVectorScale(right,shoulder)));
                return c;
            };
            while(tick*1000./fps<=ms) {
                const double now=tick*1000./fps;
                auto c=game(now);
                const float heading=std::remainder(deskAt(now),XM_2PI);
                t.record(17,now,c.position,heading,-1,-1,a.position,tick+1,c.front);
                ++tick;
            }
            auto c=game(ms-85);
            const auto tracked=t.at(17,ms);
            require(tracked.valid && tracked.arm.valid,"Orbit sample failed");
            auto eye=anchor.measure(c,a,2.8f,1.9f,tracked.desk,2,tracked.position);
            const auto head=yawAt(ms);
            const float nod=-.16f+.12f*std::sin(float(ms*.005));
            auto ideal=camera(a,-nod,-tracked.desk-head,15.24f);
            const auto r=XMVector3Cross(vec(ideal.up),vec(ideal.front));
            auto target=XMVectorAdd(vec(ideal.position),XMVectorScale(r,shoulder));
            const auto distance=[](FXMVECTOR x,FXMVECTOR y){return XMVectorGetX(XMVector3Length(XMVectorSubtract(x,y)));};
            control=std::max(control,distance(vec(eye.pos),target));
            Eye left,right;
            auto pose=[&](Eye& e,float side) {
                XMFLOAT4 q;
                const auto headQ=XMQuaternionRotationRollPitchYaw(nod,head,.12f);
                XMStoreFloat4(&q,XMQuaternionMultiply(XMQuaternionRotationRollPitchYaw(0,side*.045f,0),headQ));
                std::memcpy(e.orientation,&q,sizeof q);
                store(e.position,XMVector3Rotate(XMVectorSet(side*.032f,0,0,0),headQ));
            };
            pose(left,-1);pose(right,1);
            WorldStereo wide(left,right,118);
            auto boosted=eye;
            require(boosted.orbit(c,tracked.arm,wide.eyes[0],wide.eyes[1]),"Stereo orbit lost under rapid movement");
            require(eye.orbit(c,tracked.arm,left,right),"Orbit lost under rapid movement");
            same(vec(boosted.pos),vec(eye.pos),"Extra stereo moved the boom");
            require(boosted.apply(c,wide.eyes[0]) && boosted.apply(c,wide.eyes[1]),"Stereo orbit placement failed");
            const auto lo=vec(wide.eyes[0].position),hi=vec(wide.eyes[1].position);
            require(std::abs(distance(lo,hi)-.07552f)<.00002f,"Stereo separation lost on orbit");
            const auto center=XMVectorScale(XMVectorAdd(lo,hi),.5f);
            same(XMVectorAdd(vec(c.position),world(c,center)),target,"Extra stereo displaced orbit");
            worst=std::max(worst,distance(vec(eye.pos),target));
            require(eye.apply(c,left) && eye.apply(c,right),"Late orbit transform failed");
            ipdError=std::max(ipdError,std::abs(distance(vec(left.position),vec(right.position))-.064f));
            const auto midpoint=XMVectorScale(XMVectorAdd(vec(left.position),vec(right.position)),.5f);
            same(XMVectorAdd(vec(c.position),world(c,midpoint)),target,"Asymmetric eye rotation displaced orbit");
            ++samples;
        }
    }
    require(control>2.f && worst<.0001f && ipdError<.00002f,"Pivot wandered while turning");
    std::printf("Orbit timing: %d stereo pairs. Largest position mismatch %.3f -> %.6f m. IPD error %.6f m.\n",
                samples,control,worst,ipdError);
}
// Keep the mouse interpolation independent of a long, quickly
// rotating native camera arm. A jump of the avatar still cuts the track.
void panContinuity() {
    constexpr float deg=XM_PI/180;
    const WalkAvatar a{{29,5,6},true};
    CameraTrack t;
    double ms=1000;
    float last=3.1f;
    for(int k=0;k<140;++k) {
        const float delta=(k<2 ? .01f : k%7==6 ? 0.f : (k/23)%2 ? -.061f : .051f);
        const auto c=camera(a,.17f,k*.53f,19);
        const float requested=std::remainder(last+delta,XM_2PI);
        const auto prior=t.at(8,ms);
        t.record(8,ms,c.position,requested,.25f,.45f,a.position,k+1,c.front);
        const auto begin=t.at(8,ms);
        require(begin.valid && begin.arm.valid && begin.hasFeet,"Lost the boom on a fast pan");
        if(prior.valid)
            require(std::abs(std::remainder(begin.desk-prior.desk,XM_2PI))<1.e-5f,
                    "A swinging native camera stepped the desk");
        float previous=begin.desk;
        float gap=std::remainder(requested-previous,XM_2PI);
        for(int j=1;j<=90;++j) {
            const auto sample=t.at(8,ms+j);
            const float step=std::remainder(sample.desk-previous,XM_2PI);
            const float left=std::remainder(requested-sample.desk,XM_2PI);
            require(sample.valid && std::abs(left)<std::abs(gap)+1.e-6f &&
                    gap*step>=-1.e-7f && left*gap>=-1.e-7f,
                    "Visual pan overshot, reversed or kept moving after a stop");
            previous=sample.desk;gap=left;
        }
        require(std::abs(gap)<.001f*deg,"Visual pan did not settle");
        last=requested;
        ms+=k%19==7?61:k%3==1?8:16;
    }
    WalkAvatar jump=a;
    jump.position[0]+=12;
    const auto next=camera(jump,.17f,.2f,19);
    t.record(8,ms,next.position,last+.1f,0,0,jump.position,200,next.front);
    const auto reentered=t.at(8,ms);
    same(vec(reentered.feet),vec(jump.position),"Interpolated across an avatar jump");
    require(std::abs(reentered.desk-last-.1f)<1.e-5f,"Teleport retained the previous pan");
}

void cameraTimeline() {
    CameraTrack t;
    WalkAvatar a{{29,5,6},true};
    WalkAnchor exact;
    const auto capture=camera(a,0,.05f,14);
    auto start=camera(a,0,-.08f,14),end=camera(a,0,.08f,14);
    t.record(21,100,start.position,3.12f,.3f,.25f);
    t.record(21,116,end.position,-3.12f,.43f,.15f);
    auto middle=t.at(21,124);
    require(middle.valid && std::abs(std::abs(middle.desk)-3.14159265f)<1.e-5f,
            "Interpolated yaw took the long way round");
    same(vec(middle.position),XMVectorLerp(vec(start.position),vec(end.position),.5f),"Position and yaw differ in time");
    require(middle.x==.43f && middle.y==.15f,"Camera smoothing changed an input pixel");
    require(!t.at(20,124).valid && !t.at(21,115).valid && !t.at(21,217).valid,"Invalid camera clock accepted");
    float last=0,peak=0;
    for(unsigned i=0;i<=16;++i) {
        auto pose=t.at(21,116+i);
        auto observer=exact.measure(capture,a,10,4,pose.desk,2,pose.position);
        require(observer.valid,"Interpolated observer lost");
        Eye eye;eye.position[0]=-.032f;
        require(observer.apply(capture,eye),"Late observer transform failed");
        const auto actual=XMVectorAdd(vec(capture.position),world(capture,vec(eye.position)));
        const auto expected=XMVectorAdd(vec(pose.position),XMVectorSet(-.032f*std::cos(pose.desk),0,-.032f*std::sin(pose.desk),0));
        same(actual,expected,"Late observer used the wrong basis");
        if(i) peak=std::max(peak,std::abs(observer.pos[0]-last));
        last=observer.pos[0];
        const auto fixed=exact.measure(capture,a,10,4,0,0,pose.position);
        same(vec(fixed.pos),XMVectorSet(29,9,-4,0),"Later game camera dragged the fixed seat");
    }
    require(peak<.15f,"Exact camera stepped with capture rate");
    t.record(21,132,capture.position,0,-1,-1);
    same(vec(t.at(21,132).position),vec(capture.position),"Rapid cut mixed two poses");
    t.record(21,220,end.position,0,-1,-1);
    same(vec(t.at(21,220).position),vec(end.position),"Stall mixed two poses");
    t.record(22,236,start.position,0,-1,-1);
    same(vec(t.at(22,236).position),vec(start.position),"Generation change retained an origin");
    const float otherMap[]{5000,2000,-3000};
    same(vec(exact.measure(capture,a,10,4,0,2,otherMap).pos),vec(capture.position),"Implausible origin");
    t.record(22,252,nullptr,0,-1,-1);
    require(!t.at(22,252).valid,"Old camera survived an opening map");
    std::puts("PASS: late observer with a wrapped pivot, 64 mm stereo, direct pointer, map and clock cuts.");
}
void sample() {
    struct Record {uint32_t version=2,tick=350;float avatar[3]={13,22,31};} record;
    good_render::Camera c{};
    good_render::Moment m{};
    m.camera=&c;
    require(!WalkAvatar::read(m).valid,"Null MumbleLink accepted");
    m.mumble_link=reinterpret_cast<const Mumble::Data*>(&record);
    const auto a=WalkAvatar::read(m);
    require(a.valid,"Good avatar rejected");
    same(vec(a.position),vec(record.avatar),"Incorrect Mumble offset");
    record.avatar[0]=50;
    require(!WalkAvatar::read(m).valid,"Unrelated camera accepted");
    record.avatar[0]=std::numeric_limits<float>::quiet_NaN();
    require(!WalkAvatar::read(m).valid,"Invalid position accepted");
    m.camera=nullptr;
    require(!WalkAvatar::read(m).valid,"Missing camera accepted");
}
void sweep() {
    WalkAvatar a{{102,-4,21},true};
    WalkAnchor anchor;
    const auto first=camera(a,0,0,15.f);
    const auto distant=WalkAnchor{}.measure(first,a,16,10);
    require(distant.valid && !WalkAnchor{}.measure(first,a,16.1f,10).valid &&
            !WalkAnchor{}.measure(first,a,16,10.1f).valid,"Extended boom limits");
    same(vec(distant.pos),XMVectorAdd(vec(a.position),XMVectorSet(0,10,-16,0)),"Extended camera misplaced");
    auto neutral=anchor.measure(first,a);
    require(neutral.valid && std::abs(neutral.advance-12.2f)<.0001f &&
            std::abs(neutral.margin-12.2f*std::sin(.5f*first.fov))<.0001f,"Cone margin");
    for(int i=0;i<360;++i) {
        a.position[2]+=.1f;
        a.position[1]+=.01f;
        const float yaw=XMConvertToRadians(float(i));
        const auto source=camera(a,.9f*std::sin(yaw),yaw,12.f+3.f*std::cos(yaw));
        const auto observer=anchor.measure(source,a);
        require(observer.valid,"Invalid walk observer");
        const auto origin=XMVectorAdd(vec(a.position),XMVectorSet(0,1.9f,-2.8f,0));
        same(vec(observer.pos),origin,"Source orbit affected observer");
        if(i==180) require(observer.margin>0,"Reversed view lost field margin");
        const auto q=XMQuaternionRotationRollPitchYaw(-.16f,-2*yaw,.1f);
        const auto look=XMVectorSet(0,0,-1,0);
        for(float side:{-.032f,.032f}) {
            Eye eye;
            const auto lean=XMVector3Rotate(XMVectorSet(side,.12f,-.25f,0),q);
            store(eye.position,lean);
            XMFLOAT4 quat;
            XMStoreFloat4(&quat,q);
            eye.orientation[0]=quat.x;eye.orientation[1]=quat.y;
            eye.orientation[2]=quat.z;eye.orientation[3]=quat.w;
            eye.left=-1.2f;eye.right=.8f;
            require(observer.apply(source,eye),"Transform failed");
            same(XMVectorAdd(vec(source.position),world(source,vec(eye.position))),
                 XMVectorAdd(origin,world(first,lean)),"Eye position drifted");
            const auto* out=eye.orientation;
            const auto ray=XMVector3Rotate(look,XMVectorSet(out[0],out[1],out[2],out[3]));
            same(world(source,ray),world(first,XMVector3Rotate(look,q)),"Head direction drifted");
            require(eye.left==-1.2f && eye.right==.8f,"Lens changed");
        }
    }
    anchor.reset();
    const auto reverse=camera(a,.4f,XM_PI,17.f);
    const auto back=anchor.measure(reverse,a,4,2.5f);
    same(vec(back.pos),XMVectorAdd(vec(a.position),XMVectorSet(0,2.5f,4,0)),"Recenter");
    require(!anchor.measure(first,{},4,2).valid && !anchor.measure(first,a,120,2).valid,
            "Invalid parameters accepted");
    Eye untouched;untouched.position[1]=1.f;
    require(!WalkObserver{}.apply(first,untouched) && untouched.position[1]==1.f,"Invalid observer affected eye");
}

void deskSweep() {
    WalkAnchor anchor;
    WalkAvatar avatar{{1.f,-1.f,3.f},true};
    constexpr float behind=3.1f,height=1.7f;
    const auto initial=camera(avatar,0,.6f,10.f);
    require(anchor.measure(initial,avatar).valid,"Desk initial lock failed");
    // Pass through the signed yaw boundary in both directions. The captured
    // camera can be pitched, behind on a turn, or aimed at a different angle.
    for(int direction:{-1,1}) for(int i=0;i<=360;++i) {
        avatar.position[0]+=.017f;
        avatar.position[2]+=.025f;
        const float turn=XMConvertToRadians(float(direction*i));
        const float yaw=std::remainder(turn,XM_2PI);
        const auto source=camera(avatar,.24f,-turn+.65f*std::sin(2*turn),14.f);
        const auto observer=anchor.measure(source,avatar,behind,height,yaw);
        require(observer.valid,"Desk observer lost in turn");
        const auto pivot=XMVectorAdd(vec(avatar.position),XMVectorSet(0,height,0,0));
        const auto heading=XMVectorSet(-std::sin(turn),0,std::cos(turn),0);
        const auto origin=XMVectorSubtract(pivot,XMVectorScale(heading,behind));
        same(vec(observer.pos),origin,"Desk observer did not orbit with character");
        same(vec(observer.forward),heading,"Desk heading changed with camera pitch or lag");
        for(float gaze:{-.72f,0.f,.72f}) {
            const auto q=XMQuaternionRotationRollPitchYaw(0,gaze,0);
            const float look=turn+gaze;
            const auto ray=XMVectorSet(-std::sin(look),0,std::cos(look),0);
            const auto right=XMVectorSet(std::cos(look),0,std::sin(look),0);
            for(float side:{-.032f,.032f}) {
                Eye eye;
                store(eye.position,XMVector3Rotate(XMVectorSet(side,0,0,0),q));
                for(UINT k=0;k<4;++k) eye.orientation[k]=XMVectorGetByIndex(q,k);
                require(observer.apply(source,eye),"Desk eye transform failed");
                const auto center=XMVectorAdd(vec(source.position),world(source,vec(eye.position)));
                same(center,XMVectorAdd(origin,XMVectorScale(right,side)),"Desk eye separation drifted");
                const auto* o=eye.orientation;
                const auto forward=XMVector3Rotate(XMVectorSet(0,0,-1,0),XMVectorSet(o[0],o[1],o[2],o[3]));
                same(world(source,forward),ray,"Head yaw did not add exactly once to desk heading");
            }
        }
    }
    const auto source=camera(avatar,.2f,.4f,9.f);
    const auto steered=anchor.measure(source,avatar,behind,height,1.3f);
    require(steered.valid && !anchor.measure(source,{},behind,height,-.6f).valid,
            "Desk lost-avatar handling failed");
    const auto held=anchor.measure(source,avatar,behind,height);
    require(held.valid,"Failed to retain a valid heading");
    same(vec(held.forward),vec(steered.forward),"Fallback adopted an invalid frame's heading");
    anchor.reset();
    const auto fresh=anchor.measure(source,avatar);
    require(fresh.valid,"Desk reset failed");
    same(vec(fresh.forward),vec(camera(avatar,0,.4f,9.f).front),"Reset did not clear the desk override");
}

void coneCases() {
    auto check=[](const Eye& eye,float h,float v,float d,float expected) {
        const float f=ConeOverlap::fraction(eye,h,v,d);
        require(f>=0 && f<=1 && std::abs(f-expected)<.00003f,"Incorrect analytical eye-plane overlap");
    };
    check(Eye{},1,1,5,1);
    check(Eye{},.5f,.75f,100,.375f);
    Eye corner;
    corner.position[0]=5;corner.position[1]=-5;
    check(corner,1,1,5,.25f);
    Eye rotated;
    auto rotate=[&](float pitch,float yaw,float roll) {
        const auto q=XMQuaternionRotationRollPitchYaw(pitch,yaw,roll);
        for(UINT k=0;k<4;++k) rotated.orientation[k]=XMVectorGetByIndex(q,k);
    };
    rotate(0,0,XM_PIDIV4);
    check(rotated,1,1,5,2*std::sqrt(2.f)-2); // Four corners of a rotated square.
    const auto level=ConeOverlap::measure(rotated,1,1);
    require(level.central() && level.angle<.001f && level.centre==1.f,"Roll looked like a gaze change");
    rotate(0,XM_PIDIV4,0);
    const auto edge=ConeOverlap::measure(rotated,1,1);
    const auto stereo=ConeOverlap::both(level,edge);
    require(stereo.central() && std::abs(stereo.angle-XM_PIDIV4)<.001f &&
        std::abs(stereo.centre-.5f)<.00003f,"Central overlap should halve at the side plane");
    Eye narrow;
    narrow.left=-.2f;
    require(!ConeOverlap::both(level,ConeOverlap::measure(narrow,1,1)).central(),"Missing central region fabricated");
    for(float sign:{-1.f,1.f}) {
        // Side gaze admits x in [.5,1], |y|<=x (or reflected/transposed).
        // Integrating the strip and dividing by the full area gives 3/16.
        rotate(0,sign*XM_PIDIV2,0);
        check(rotated,2,1,5,3.f/16);
        rotate(sign*XM_PIDIV2,0,0);
        check(rotated,1,2,100,3.f/16);
    }
    rotate(0,XM_PI,0);
    check(rotated,1,1,5,0);
    const WalkAvatar avatar{{10,1,7},true};
    const auto source=camera(avatar,0,.7f,15);
    const auto observer=WalkAnchor{}.measure(source,avatar);
    require(observer.apply(source,rotated),"Rear observer transform failed");
    // With 15 m zoom and a 2.8 m boom, the rear 5 m plane is still
    // 7.2 m ahead of the source. Half-height 3.6 m admits 72% of the eye.
    check(rotated,1,.5f,5,.72f);
    check(rotated,1,.5f,100,0);
    const auto rear=ConeOverlap::measure(rotated,1,.5f);
    require(rear.central() && rear.angle>3.14f && rear.centre==0.f,"Rear view falsely aligned");
    require(rear.valid() && std::abs(rear.close-.72f)<.00003f && rear.distant==0,
            "Close and distant samples used the wrong depths");
    const auto pair=ConeOverlap::both(rear,{.55f,.32f});
    require(pair.valid() && pair.close==.55f && pair.distant==0 && !ConeOverlap::both(rear,{}).valid(),
            "Stereo overlap did not use the weaker eye at each depth");

    const float nan=std::numeric_limits<float>::quiet_NaN();
    for(float bad:{0.f,-1.f,nan,std::numeric_limits<float>::infinity()}) {
        require(ConeOverlap::fraction(Eye{},bad,1,5)==-1 &&
                ConeOverlap::fraction(Eye{},1,bad,5)==-1 &&
                ConeOverlap::fraction(Eye{},1,1,bad)==-1,"Invalid cone or distance accepted");
    }
    auto invalid=[](Eye e) {
        require(ConeOverlap::fraction(e,1,1,5)==-1,"Invalid eye accepted by cone overlap");
    };
    Eye bad;
    bad.left=bad.right;invalid(bad);
    bad=Eye{};bad.down=bad.up+1;invalid(bad);
    bad=Eye{};bad.up=nan;invalid(bad);
    bad=Eye{};bad.position[2]=nan;invalid(bad);
    bad=Eye{};bad.orientation[0]=nan;invalid(bad);
    bad=Eye{};bad.orientation[3]=0;invalid(bad);
}

// Independent reference: sample the original eye in world space, before
// WalkObserver::apply. Pixels lie on a plane, not a sphere of constant range.
void coneOrbit() {
    constexpr float heading=.8f;
    const WalkAvatar avatar{{11.f,-4.f,2.f},true};
    WalkAnchor lock;
    const auto neutral=camera(avatar,0,heading,2.8f);
    require(lock.measure(neutral,avatar).valid,"Cone heading lock failed");
    const auto q=XMQuaternionRotationRollPitchYaw(.31f,-.55f,.47f);
    for(float yaw:{-.91f,.25f,1.63f}) {
        const auto source=camera(avatar,-.24f,heading+yaw,11.f);
        const auto observer=lock.measure(source,avatar);
        const auto up=vec(source.up),front=vec(source.front),right=XMVector3Cross(up,front);
        const float v=std::tan(.5f*source.fov),h=v*source.aspect;
        for(float side:{-.032f,.032f}) {
            Eye e;
            e.left=-1.25f+side;e.right=.82f+side;e.down=-.84f;e.up=1.07f;
            const auto p=XMVectorAdd(XMVectorSet(.18f,.04f,-.12f,0),XMVector3Rotate(XMVectorSet(side,0,0,0),q));
            store(e.position,p);
            for(UINT k=0;k<4;++k) e.orientation[k]=XMVectorGetByIndex(q,k);
            const auto offset=XMVectorSubtract(XMVectorAdd(vec(neutral.position),world(neutral,p)),vec(source.position));
            require(observer.apply(source,e),"Oblique observer transform failed");
            for(float depth:{5.f,100.f}) {
                constexpr int n=320;
                int inside=0;
                for(int j=0;j<n;++j) for(int i=0;i<n;++i) {
                    const float x=e.left+(e.right-e.left)*(float(i)+.5f)/n;
                    const float y=e.down+(e.up-e.down)*(float(j)+.5f)/n;
                    const auto ray=XMVector3Rotate(XMVectorSet(x*depth,y*depth,-depth,0),q);
                    const auto d=XMVectorAdd(offset,world(neutral,ray));
                    const float z=XMVectorGetX(XMVector3Dot(d,front));
                    inside+=std::abs(XMVectorGetX(XMVector3Dot(d,right)))<=h*z &&
                            std::abs(XMVectorGetX(XMVector3Dot(d,up)))<=v*z;
                }
                const float fraction=ConeOverlap::fraction(e,h,v,depth);
                require(fraction>=0 && fraction<=1 && std::abs(fraction-float(inside)/(n*n))<.004f,
                        "Asymmetric stereo overlap disagrees with world-space reference");
            }
        }
    }
}

// Project through the same signed-W transform used for both the primary and
// earlier source views. A held point may be behind the latest game camera.
XMVECTOR project(const good_render::Camera& c,const Eye& e,FXMVECTOR point,const CameraDelta* delta) {
    const auto up=vec(c.up),forward=vec(c.front),right=XMVector3Cross(up,forward);
    const auto d=XMVectorSubtract(point,vec(c.position));
    const auto clip=XMVectorSet(XMVectorGetX(XMVector3Dot(d,right)),
        XMVectorGetX(XMVector3Dot(d,up)),.08f,XMVectorGetX(XMVector3Dot(d,forward)));
    float m[16];
    require(eyeClipMatrix({{1,1},1,0,.08f},e,m,delta),"Bad history transform");
    const XMFLOAT4X4 rows(m);
    return XMVector4Transform(clip,XMLoadFloat4x4(&rows));
}

// A visible turn can reach the angular guard during one long exposure.
// Restrict any hold to the same reference, direction and submission.
void cumulativeTurn() {
    const WalkAvatar actor{{0,0,0},true};
    const auto source=camera(actor,0,0,14);
    for(float sign:{-1.f,1.f})for(float start:{0.f,2.7f}) {
        const float drawn=sign*start;
        WalkAnchor anchor;
        const auto seat=anchor.measure(source,actor,14,2,drawn);
        PanWindow picture{100,1000,995};
        picture.dragging=true;
        const auto target=[&](double time,double packet,float delta) {
            TrackedView t{};
            t.valid=true;
            t.desk=std::remainder(drawn+sign*delta,XM_2PI);
            t.turn={100,time,packet};t.turn.dragging=true;
            return t;
        };
        const auto display=[&](PairTurn& latch,const TrackedView& sample,double request=1,float room=1.44f) {
            auto placed=seat;
            auto yaw=drawn;
            const auto view=latch.forDisplay(request,picture,sample,true,drawn);
            placed.presentPan(source,picture,view,yaw,room);
            const auto turn=std::remainder(yaw-drawn,XM_2PI);
            latch.submitted(turn);
            return sign*turn;
        };
        PairTurn latch;
        const auto shown=display(latch,target(1087,1075,.5499f));
        require(shown>.065f && shown<.07f,"Missing initial turn near the guard");
        const auto pastLimit=target(1099,1098,.5501f);
        require(display(latch,pastLimit)==shown,"Angle snapped at the guard");
        auto probe=latch;
        const auto more=target(1111,1098,.61f);
        require(display(probe,more)==shown,"Same picture changed beyond the guard");
        probe=latch;
        require(display(probe,target(1111,1098,-.015f))<-.014f,"Skipped a genuine reversal");
        probe=latch;
        require(display(probe,target(1111,1098,-.61f))==0,"Opposite target retained the turn");
        probe=latch;
        require(display(probe,more,2)==0,"New pair inherited the old projection");
        probe=latch;probe.submitted(0);
        require(display(probe,more)==0,"Unsubmitted eyes held a turn");
        probe=latch;
        require(display(probe,target(1095,1094,.050f))==0,"Stale input changed a limited picture");
        probe=latch;
        require(display(probe,target(1170,1168,.7f))==shown,"Expired image rewound a turn");
        auto overdue=target(1182,1168,.7f);
        overdue.turn.dragging=false;
        require(display(probe,overdue)==0,"An over-age drag authorized its release");
        probe=latch;
        require(!probe.forDisplay(1,picture,more,false,drawn).valid && display(probe,more)==0,
                "Inactive seat held a turn");
        probe=latch;
        auto cut=more;cut.turn.clock=1100;
        require(display(probe,cut)==0,"New input clock held a turn");
        probe={};
        auto release=pastLimit;release.turn.dragging=false;
        require(display(probe,release)==0,"Release started a new hold");
        probe=latch;
        release=more;release.turn.dragging=false;
        require(display(probe,release)==shown,"Release moved a limited picture");
        release.turn.sample+=12;release.turn.drag-=1;
        require(display(probe,release)==0,"Wrong released drag held a turn");
        probe=latch;
        auto late=target(1168,0,0);
        late.turn.clock=1167;late.turn.dragging=false;late.retiredDrag=1098;
        require(display(probe,late)==shown,"Late release moved a limited picture");
        probe=latch;late.retiredDrag=1075;
        require(display(probe,late)==0,"Retired the earlier drag instead of the held packet");
        // Shrinking room or a new obstruction must win. Recovering
        // clearance cannot increase an already spent correction.
        probe=latch;
        const float narrow=display(probe,more,1,.10f);
        require(narrow>0 && narrow<shown && display(probe,target(1122,1119,.69f))==narrow,
                "Prior turn gained room as the head moved back");
        probe=latch;picture.turnArc=.01f;
        const float wall=display(probe,more);
        require(wall>0 && wall<.01f,"Prior turn exceeded wall clearance");
        picture.turnArc=0;
        require(display(probe,target(1122,1119,.69f))==0,"A blocked camera kept turning");
    }
}

// The previous submission and the first projection of a new worker pair
// are different decisions. Change the time the worker sampled the camera
// independently of the XR refresh which first gets the result. Use a real
// final placement for both eyes, including when the drag ended in between.
void successorPicture() {
    constexpr float degree=XM_PI/180;
    constexpr double start=1200;
    const WalkAvatar actor{{0,0,0},true};
    const OrbitSample arm{14,1.9f,0,true};
    const auto marker=XMVectorSet(0,2,14,0);
    Eye eyes[2]{};
    eyes[0].position[0]=-.032f;eyes[1].position[0]=.032f;
    struct Result {float yaw,desk,screen[2];};
    for(unsigned mode:{0u,2u})for(float rate:{0.f,34.f,100.f,200.f,400.f})for(bool release:{false,true}) {
        if(release && rate!=200)continue;
        float maxError=0,maxReverse=0,maxSlide=0,maxJump=0,maxRewind=0;
        unsigned samples=0,retired=0,crossings=0;
        for(float sign:{-1.f,1.f})for(double hz:{80.,90.}) {
            const double period=1000/hz,game=release?25.:1000./42;
            // Rebuild only up to the requested time. The worker never
            // gets to see a game post from a later display observation.
            const auto read=[&](double t) {
                CameraTrack track;
                for(int i=-7;i*game<=t && (!release || i<=0);++i) {
                    const float desk=sign*rate*degree*float(i*game*.001);
                    const auto c=camera(actor,0,-desk,14);
                    const double at=start+i*game;
                    track.record(1,at,c.position,desk,.5f,.5f,actor.position,uint64_t(at),c.front,i>-7);
                }
                if(release && t>=65.01) {
                    const auto c=camera(actor,0,0,14);
                    track.record(1,start+65.01,c.position,0,.5f,.5f,actor.position,1265,c.front,false);
                }
                return track.at(1,start+t);
            };
            const auto draw=[&](WorldPair& pair,double t) {
                const auto pose=read(t);
                auto& s=pair.seat;
                // Let the scene camera lag the latest tracked heading.
                const double frame=std::floor(t/game)-1;
                s.source=camera(actor,0,-sign*rate*degree*float((release?std::min(frame,0.):frame)*game*.001),14);
                s.turn=pose.turn;s.desk=pose.desk;
                pair.requestMs=start+t;
                WalkAnchor anchor;
                SeatFit fit;
                s.observer=anchor.measure(s.source,actor,2.8f,1.9f,s.desk,mode,pose.position);
                require(pose.valid && pose.hasFeet && s.observer.valid &&
                        (mode || fit.apply(s.source,s.observer,arm)),"Invalid successor seat");
                if(mode)s.orbit=arm;
                s.observer.pan(s.source,s.turn.advance(60),s.desk);
                auto placed=s.observer;
                if(mode)require(placed.orbit(s.source,arm,eyes[0],eyes[1]),"Missing worker orbit");
                for(int i=0;i<2;++i) {
                    s.placed[i]=pair.seats[i]=eyes[i];
                    require(placed.apply(s.source,s.placed[i]),"Missing worker eye");
                }
            };
            auto old=std::make_unique<WorldPair>();
            draw(*old,0);
            for(double source:{2*period,4*period,5*period,6*period}) {
                auto next=std::make_unique<WorldPair>();
                draw(*next,source);
                for(double first:{65.02,65.02+period,65.02+2*period,65.02+3*period,65.02+4*period}) {
                    if(rate<400 && first>65.02+3*period)continue;
                    if(first-source<20)continue;
                    PairTurn latch;
                    const auto show=[&](const WorldPair& pair,double t,bool fresh) {
                        const auto& s=pair.seat;
                        const auto latest=read(t);
                        if(fresh)latch.submitted(0);
                        const auto turn=latch.forDisplay(pair.requestMs,s.turn,latest,true,s.desk);
                        Result result{s.desk,latest.desk,{}};
                        Eye placed[2]{};
                        WalkObserver observer;
                        require(latest.valid && HeadView::place(pair,eyes,placed,observer,turn,&result.yaw)==bool(mode)
                                && observer.valid,"Successor lost paired placement");
                        const auto shift=std::remainder(result.yaw-s.desk,XM_2PI);
                        require(std::abs(shift)<=4.001f*degree,"Successor exceeded turn allowance");
                        if(fresh && s.turn.clock!=latest.turn.clock) {
                            require(!turn.valid && shift==0,"Retired turn transferred to a successor");
                            ++retired;
                        }
                        // Project the same static contact from a newer HUD
                        // camera through the world's actual final eye.
                        const auto hud=camera(actor,.08f,-latest.desk,14);
                        CameraDelta delta{};
                        require(relativeCamera(hud,s.source,delta),"No HUD camera delta");
                        const float y=std::tan(.5f*hud.fov),x=y*hud.aspect;
                        const auto d=XMVectorSubtract(marker,vec(hud.position));
                        const auto up=vec(hud.up),forward=vec(hud.front);
                        const auto contact=XMVectorSet(XMVectorGetX(XMVector3Dot(d,XMVector3Cross(up,forward)))/x,
                            XMVectorGetX(XMVector3Dot(d,up))/y,1,XMVectorGetX(XMVector3Dot(d,forward)));
                        for(int i=0;i<2;++i) {
                            const auto p=project(s.source,placed[i],marker,nullptr);
                            float matrix[16];
                            require(eyePointMatrix({{x,y},1,0,.08f},placed[i],matrix,&delta),"No HUD projection");
                            const XMFLOAT4X4 rows(matrix);
                            const auto q=XMVector4Transform(contact,XMLoadFloat4x4(&rows));
                            require(XMVectorGetW(p)>0 && XMVectorGetW(q)>0,"Marker behind successor");
                            const auto pixel=[](FXMVECTOR v){return 1518*XMVectorGetX(v)/XMVectorGetW(v);};
                            result.screen[i]=pixel(p);
                            const float dy=1518*(XMVectorGetY(p)/XMVectorGetW(p)-XMVectorGetY(q)/XMVectorGetW(q));
                            maxSlide=std::max(maxSlide,std::hypot(pixel(q)-pixel(p),dy));
                        }
                        latch.submitted(shift);
                        return result;
                    };
                    Result before{};
                    bool prior=false;
                    for(int i=4;i>0;--i)if(first-i*period>=20) {
                        const auto held=show(*old,first-i*period,false);
                        if(!release && prior && sign*(held.desk-before.desk)>0) {
                            if(std::abs(before.desk-old->seat.desk)<.55f &&
                               std::abs(held.desk-old->seat.desk)>=.55f)++crossings;
                            maxRewind=std::max(maxRewind,sign*(before.yaw-held.yaw)/degree);
                        }
                        before=held;
                        prior=true;
                    }
                    const auto after=show(*next,first,true);
                    const float step=sign*(after.yaw-before.yaw)/degree;
                    const float target=sign*(after.desk-before.desk)/degree;
                    maxReverse=std::max(maxReverse,-step);
                    maxError=std::max(maxError,std::abs(step-target));
                    for(int i=0;i<2;++i)maxJump=std::max(maxJump,std::abs(after.screen[i]-before.screen[i]));
                    ++samples;
                }
            }
        }
        std::printf("successor mode %u rate %.0f release %d samples %u cut %u max step error %.4f deg reverse %.4f deg marker %.3f px HUD residual %.5f px\n",
                    mode,rate,int(release),samples,retired,maxError,maxReverse,maxJump,maxSlide);
        require(samples>=30 && (!release || retired),"Missing successor handoff cases");
        require(maxSlide<.01f,"A held contact drifted relative to its fixed world point");
        if(!release)require(maxReverse<.001f && maxRewind<.001f,"Continuous drag moved backwards");
        if(rate<=34)require(maxError<.001f,"Small turn stepped at a pair change");
        if(rate==400) {
            std::printf("held mode %u crossings %u max rewind %.4f deg\n",mode,crossings,maxRewind);
            require(crossings,"Missing long-exposure pan boundary");
        }
    }
    cumulativeTurn();
}

void orbit() {
    WalkAnchor lock;
    constexpr float heading=1.17f;
    const WalkAvatar start{{3.f,10.f,-7.f},true};
    const auto initial=camera(start,.18f,heading,17.f);
    const auto side=camera(start,-.41f,heading+XM_PIDIV2,15.f);
    const auto neutral=camera(start,0,heading,0);
    require(lock.measure(initial,start).valid,"Failed to lock the initial azimuth");
    const WalkAvatar moved{{4.3f,10.7f,-5.f},true};
    const auto expected=XMVectorAdd(vec(moved.position),world(neutral,XMVectorSet(0,1.9f,2.8f,0)));
    const auto point=XMVectorAdd(expected,world(neutral,XMVectorSet(-2.5f,2.f,-9.f,0)));
    // Both eyes have head-relative IPD and a common room-scale lean. Vary
    // their orientation independently of the full game-camera orbit.
    for(int turn : {0,90,177,185,265,359}) {
        const auto yaw=XMConvertToRadians(float(turn));
        const auto current=camera(moved,.38f*std::cos(yaw),heading+yaw,17.f);
        const auto observer=lock.measure(current,moved);
        require(observer.valid,"Lost orbit anchor");
        same(vec(observer.pos),expected,"Game orbit moved the locked observer");
        same(vec(observer.forward),vec(neutral.front),"Game orbit changed world yaw");
        CameraDelta held{},cached{};
        require(relativeCamera(initial,current,held) && relativeCamera(side,current,cached),
                "Missing cached camera delta");
        if(turn==177) {
            require(ViewHistory::distance(held)>30 && !ViewHistory::step(held,1000,1200),
                    "Ordinary camera history accepted a jump");
            require(ViewHistory::step(held,1000,1200,start,moved) &&
                    ViewHistory::valid(held,1000,13000,start,moved),"Camera orbit expired a stationary view");
            auto jump=moved; jump.position[2]+=12;
            require(!ViewHistory::step(held,1000,1100,start,jump) &&
                    !ViewHistory::valid(held,1000,13001,start,moved) &&
                    !ViewHistory::valid(held,1000,1100,start,{}),"History crossed a jump or stale sample");
            jump.position[2]+=15;
            require(!ViewHistory::valid(held,1000,1100,start,jump),"Avatar travel exceeded 25 m");
        }
        const auto q=XMQuaternionRotationRollPitchYaw(-.17f,.24f+.38f*std::sin(yaw),.09f);
        XMVECTOR left=XMVectorZero();
        for(float ipd:{-.032f,.032f}) {
            Eye eye;
            eye.left=-1.02f+ipd;eye.right=.91f+ipd;eye.down=-.92f;eye.up=.89f;
            const auto offset=XMVectorAdd(XMVectorSet(.09f,.04f,-.18f,0),
                                           XMVector3Rotate(XMVectorSet(ipd,0,0,0),q));
            store(eye.position,offset);
            for(UINT k=0;k<4;++k) eye.orientation[k]=XMVectorGetByIndex(q,k);
            const auto expectedEye=XMVectorAdd(expected,world(neutral,offset));
            auto original=neutral;
            store(original.position,expected);
            const auto reference=project(original,eye,point,nullptr);
            require(observer.apply(current,eye),"Failed to align orbited eye");
            const auto actual=XMVectorAdd(vec(current.position),world(current,vec(eye.position)));
            same(actual,expectedEye,"Orbited eye centre moved");
            if(ipd<0) left=actual;
            else require(std::abs(XMVectorGetX(XMVector3Length(XMVectorSubtract(left,actual)))-.064f)<.00002f,
                         "Orbited stereo separation changed");
            for(const auto v:{project(initial,eye,point,&held),project(side,eye,point,&cached),
                              project(current,eye,point,nullptr)})
                require(XMVector4NearEqual(v,reference,XMVectorReplicate(.0001f)),
                        "Held side geometry drifted during a turn");
        }
    }
}
}
int main(int argc,char** argv) {
    try {
        if(argc==2 && std::strcmp(argv[1],"--successor")==0) {successorPicture();return 0;}
        boomAngles();steadyWall();wheelSeat();viewFit();headsetFit();deskSetback();nativeRange();cameraModes();steadyOrbit();playerCamera();orbitLimits();lateOrbitLimits();turnBetweenPairs();retiredPicture();successorPicture();orbitTiming();panContinuity();cameraTimeline();footTimeline();sample();sweep();deskSweep();orbit();coneCases();coneOrbit();
    }
    catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
    std::puts("WalkAnchor passed 360 headings, paired orbit projections, camera cone overlap and avatar travel bounds");
}
