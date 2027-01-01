#include "CameraAim.h"
#include "MotionPose.h"
#include "PointerAim.h"
#include "ReferenceAim.h"
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
constexpr double rad=3.14159265358979323846/180;
void require(bool pass,const char* what) {if(!pass)throw std::runtime_error(what);}
void cameraTrajectory() {
    using namespace vr::audit::motion;
    require(!cameraTest && pose(8).yaw==0,"ordinary trial unchanged");
    cameraTest=true;
    const auto lean=pose(5.);
    require(std::abs(lean.roll/rad-9)<.001 && lean.x==.18f && lean.y==.08f && lean.z==.06f,
            "independent translation and roll");
    require(std::abs(pose(8).yaw/rad-30)<.001 && std::abs(pose(11).yaw/rad-75)<.001 &&
            std::abs(pose(15).yaw/rad-120)<.001,"head turn stops");
    require(std::abs(pose(21).pitch/rad-24)<.001 && std::abs(pose(25).yaw/rad+46)<.001 &&
            std::abs(pose(25).pitch/rad+13)<.001,"tilt and reverse turn");
    require(predict(6.49,.050).yaw==0 && predict(7.,.02).yaw>pose(7.).yaw,
            "no prediction from future stops");
    for(int rate:{80,90}) {
        auto before=pose(0);
        for(int i=1;i<=int(rate*duration);++i) {
            const auto after=pose(double(i)/rate);
            const auto travel=std::hypot(after.yaw-before.yaw,after.pitch-before.pitch);
            require(after.valid && rate*travel/rad<73.,"continuous head path");
            before=after;
        }
        require(before.yaw==0 && before.pitch==0 && before.roll==0 && before.x==0 &&
                before.y==0 && before.z==0,"neutral finish");
    }
    cameraTest=false;
    require(pose(8.).yaw==0,"next trial restored");
}
void pointerField() {
    using vr::PointerField;
    for(int w:{320,1280,2560,3840}) for(int k=-50;k<=50;++k) {
        float bias=k*.01f;
        int previous=-1;
        for(int p=0;p<w;++p) {
            int mapped=PointerField::pixel(p,w,bias);
            require(mapped>=previous && mapped>=0 && mapped<w,"Field folded");
            require((p!=0 && p!=w-1) || p==mapped,"Unreachable edge");
            require(mapped-previous<=3,"Pointing gap");
            float x=(p+.5f)/w;
            float target=PointerField::apply(x,bias);
            float inverse=PointerField::shift(x,target,PointerField::maxShift);
            require(std::abs(PointerField::apply(x,inverse)-target)<.000002f,"Field inverse");
            previous=mapped;
        }
    }
    vr::ReferenceAim control;
    // Caledon Forest. A small inward adjustment under the character
    // selector left a coefficient of -0.5 at 1417. The next physical
    // sample was at 873, which used to give the game a hover at 153.
    const PointerField corner{.021299f,-.5f,2342.5f/2560,1417.5f/1440};
    const auto moved=corner.at(923.5f/2560,873.5f/1440);
    require(PointerField::pixel(873,1440,moved.y)==836,"Retained a saturated edge correction");
    for(int width:{320,1440,2560,3840}) for(float from:{.001f,.015f,.25f,.5f,.985f,.999f})
        for(float bias:{-.50f,-.10f,-.015f,.015f,.10f,.50f}) {
            const PointerField src{bias,0,from,0};
            const float cap=std::abs(PointerField::apply(from,bias)-from);
            int last=-1;
            for(int i=0;i<width;i++) {
                const float u=(i+.5f)/width;
                const auto f=src.at(u,.5f);
                const int to=PointerField::pixel(i,width,f.x);
                require(std::abs(to-i)<=std::ceil(cap*width),"Expanded latent bias on motion");
                require(to>=last && to-last<=3,"Transferred field folded or skipped");
                require(f.at(u,.5f).x==f.x,"Unmoved pointer adjusted again");
                last=to;
            }
        }
    const auto reach=PointerField::shift(.705f,.917f,PointerField::maxShift);
    require(std::abs(PointerField::apply(.705f,reach)-.917f)<.00001f,"Premature right taper");
    float worst=0,uncorrected=0;
    // The camera moves on a 15 m arm while the avatar walks. A stable
    // point on the ground is seen from a changing source position.
    for(float distance:{9.f,15.f,30.f,90.f,50000.f}) {
        control.reset();
        float invDepth=0;
        for(int i=0;i<720;++i) {
            float a=.177f*std::sin(.033f*i),b=.105f*std::sin(.061f*i);
            float s=std::sin(a),c=std::cos(a),sb=std::sin(b),cb=std::cos(b);
            float walk[3]={i*.048f,1.8f,i*.035f};
            good_render::Camera cam{};
            cam.front[0]=-s*cb;cam.front[1]=sb;cam.front[2]=c*cb;
            cam.up[0]=s*sb;cam.up[1]=cb;cam.up[2]=-c*sb;
            for(int j=0;j<3;++j) cam.position[j]=walk[j]-15*cam.front[j];
            const float tz=distance-15,tx=.134f*distance,ty=-.074f*distance;
            float depth=15+tx*cam.front[0]+ty*sb+tz*cam.front[2];
            float screenX=.5f+(tx*c+tz*s)/depth/2;
            float screenY=.5f-(tx*cam.up[0]+ty*cb+tz*cam.up[2])/depth/1.125f;
            const float x=.567f,y=.5f+.074f/1.125f;
            auto f=control.update(1+11*i,cam,{1.f,.5625f},walk,x,y,invDepth,true);
            invDepth=distance<10000?1/depth:0;
            worst=std::max(worst,std::hypot((PointerField::apply(x,f.x)-screenX)*2560,
                                            (PointerField::apply(y,f.y)-screenY)*1440));
            uncorrected=std::max(uncorrected,std::hypot((x-screenX)*2560,(y-screenY)*1440));
            if(i==719) {
                auto restart=control.update(11000,cam,{1.f,.5625f},walk,x,y,invDepth,true);
                require(!restart.x && !restart.y,"Stale pointer bias");
            }
        }
    }
    std::printf("3600 moving picks, max aim error %.3f vs %.2f desktop px before rounding.\n",worst,uncorrected);
    require(worst<.35f && uncorrected>200,"Pointer followed a head turn");
    // Orbit the camera through 360 degrees while the click ray is
    // temporarily occluded. Inject skipped ticks and several depth jumps.
    for(float u:{.125f,.5f,.85f}) {
        control.reset();
        float walk[3]{};
        for(int i=0;i<=720;i++) {
            if(i==3 || i==332 || (i>=502 && i<506))continue;
            float a=float(2*3.141592653589793*i/720);
            good_render::Camera cam{};
            cam.front[0]=-std::sin(a);cam.front[2]=std::cos(a);cam.up[1]=1;
            cam.position[0]=-15*cam.front[0];cam.position[2]=-15*cam.front[2];
            auto field=control.update(2+i*15,cam,{1,.5625f},walk,u,.45f,
                i<10?1.f/45:float((i%71)*.018f),true);
            if(i==360) require(std::abs(field.x)<.001f,"Held a target behind the real camera");
            if(i==720) require(std::abs(field.x)<.00001f && std::abs(field.y)<.00001f,"360 return drift");
        }
    }
    // A grassy near-field point can give the wrong depth at startup.
    // Once quiet we should use the ground under the current ray.
    control.reset();
    float walk[3]{};
    auto orbit=[&](int i,float angle,float z) {
        good_render::Camera cam{};
        cam.front[0]=-std::sin(angle);cam.front[2]=std::cos(angle);cam.up[1]=1;
        cam.position[0]=-15*cam.front[0];cam.position[2]=-15*cam.front[2];
        return control.update(1+i*16,cam,{1,.5625f},walk,.5f,.5f,1.f/z,true);
    };
    for(int i=0;i<30;i++) {
        auto f=orbit(i,0,i<3?5.f:30.f);
        require(!f.x && !f.y,"Reacquisition moved the pointer");
    }
    auto f=orbit(37,.145f,30);
    require(std::abs(f.x-.5f*std::tan(.145f/2))<.00001f,"Carried stale parallax after a feed gap");
    auto held=orbit(53,.145f,30);
    require(std::abs(held.x-f.x)<.000001f,"250 ms recording stall reset a stationary ray");
    for(int i=38;i<=56;i++) orbit(i+16,.145f+(i-37)*.105f,30);
    for(int i=57;i<108;i++) orbit(i+16,.145f+19*.105f,2);
    for(int i=108;i<127;i++) orbit(i+16,.145f+(126-i)*.105f,2);
    f=orbit(143,0,2);
    require(std::abs(f.x)<.00001f && std::abs(f.y)<.00001f,"Long occlusion displaced the stationary tip");
    std::puts("PASS: 3 full rotations with camera handoffs, changing occlusion and stationary mouse.");
}
void stationaryContact() {
    vr::ReferenceAim control;
    constexpr int w=2560,h=1440;
    constexpr int px=1152,py=838;
    constexpr float u=(px+.5f)/w,v=(py+.5f)/h;
    float player[3]{};
    const vr::Lens lens{1,.5625f};
    good_render::Camera base{};
    base.front[2]=base.up[1]=1;
    base.position[2]=-15;
    vr::PointerSample read;
    control.update(1,base,lens,player,u,v,-1,true,&read);
    read=vr::PointerSample::capture(base,lens,player,u,v,u,v);
    float worst=0;
    // A stationary camera orbit with repeated obstructions, sky and
    // long rests. Even the first result is several source frames late.
    for(int i=1;i<=620;++i) {
        const float a=i<=2?.009f*i:(i%200>100?0:.317f*std::sin(.063f*i));
        const float s=std::sin(a),c=std::cos(a);
        auto cam=base;
        cam.front[0]=-s;cam.front[2]=c;
        cam.position[0]=15*s;cam.position[2]=-15*c;
        float d=i<=3?35.f:i%29<8?6.f:i%29<12?0.f:36.f;
        auto field=control.update(1+i*16,cam,lens,player,u,v,i<=2?-1:d>0?1.f/d:0,
                                  i%200<150,&read);
        if(i<=2) continue;
        int x=vr::PointerField::pixel(px,w,field.x),y=vr::PointerField::pixel(py,h,field.y);
        const auto mark=control.contact();
        float z=mark.at(x,y,w,h);
        require(z>0 && !mark.at(x+1,y,w,h),"Pinned another game's pixel");
        const float dx=(2*mark.x-1)*z,dy=(1-2*mark.y)*z*lens.tanY;
        worst=std::max(worst,std::hypot((dx*c-(z-15)*s)-(2*u-1)*35,
                                        dy-(1-2*v)*lens.tanY*35,(dx*s+(z-15)*c)-20));
        read=vr::PointerSample::capture(cam,lens,player,u,v,(x+.5f)/w,(y+.5f)/h);
    }
    require(worst<.0001f,"Occlusion moved a stationary contact");
    control.update(10000,base,lens,player,u+.002f,v,1.f/36,true,&read);
    require(!control.contact().z,"Mouse move kept old tip");
    control.update(10016,base,lens,player,u+.002f,v,1.f/36,true,&read);
    require(!control.contact().z,"Delayed read attached to different mouse");
    control.reset();
    read=vr::PointerSample::capture(base,lens,player,u,v,u,v);
    control.update(1,base,lens,player,u,v,-1,true,&read);
    control.update(17,base,lens,player,u,v,0,true,&read);
    require(control.contact().at(px,py,w,h)<0,"Sky cannot be pinned");
    control.update(33,base,lens,player,u,v,-1,true,&read);
    require(control.contact().z<0,"Late depth query discarded a fresh stationary point");
    control.update(162,base,lens,player,u,v,-1,true,&read);
    require(!control.contact().z,"Stale depth stayed attached");
    std::printf("Stationary ray with occluders, max world error before rounding %.4f mm.\n",worst*1000);
}
void deskMotion() {
    // A player walking through a 30 degree head sweep, changing aim
    // while depth samples arrive one to three source frames late.
    constexpr int w=2560,h=1440;
    constexpr vr::Lens lens{1.22f,.68625f};
    constexpr int startX=1320,startY=691;
    constexpr float startU=(startX+.5f)/w,startV=(startY+.5f)/h;
    const float arm[]={1,3,-8};
    float worst=0;
    int count=0;
    for(int lag:{1,2,3}) {
        vr::ReferenceAim aim;
        vr::PointerSample readings[4]{};
        float expectedX=((2*startU-1)*lens.tanX*33-1)/26;
        float expectedY=((1-2*startV)*lens.tanY*33-3)/26;
        for(int i=0;i<900;++i) {
            const float turn=i<9 ? 0 : .26f*std::sin(i*.054f);
            const float s=std::sin(turn),c=std::cos(turn);
            const float avatar[]={i*.057f,.4f,i*.03f};
            good_render::Camera camera{};
            camera.front[0]=-s;camera.front[2]=c;camera.up[1]=1;
            for(int j=0;j<3;++j) camera.position[j]=avatar[j]-15*camera.front[j];
            const int dx=i<10?0:int(47*std::sin(.023f*i));
            const int dy=i<10?0:int(29*std::sin(.062f*i));
            const float u=(startX+dx+.5f)/w,v=(startY+dy+.5f)/h;
            const int from=i-lag;
            const float inv=from<0?-1:from<12?1.f/33:
                            (from%21<7 ? 1.f/19:from%21<12 ? 0:1.f/81);
            auto f=aim.update(1+i*16,camera,lens,avatar,u,v,inv,true,
                              &readings[(from+4)%4],arm);
            const int x=vr::PointerField::pixel(startX+dx,w,f.x);
            const int y=vr::PointerField::pixel(startY+dy,h,f.y);
            readings[i%4]=vr::PointerSample::capture(camera,lens,avatar,u,v,(x+.5f)/w,(y+.5f)/h);
            if(from<0) continue;
            const auto p=aim.contact();
            const float z=p.at(x,y,w,h);
            require(z!=0 && !p.at(x+1,y,w,h),"Desk tip left the pick pixel");
            const float a=(2*p.x-1)*lens.tanX,b=(1-2*p.y)*lens.tanY,iz=z>0?1/z:0;
            const float qx=(15*s-arm[0])*iz+c*a-s;
            const float qy=b-arm[1]*iz;
            const float qz=(-15*c-arm[2])*iz+s*a+c;
            require(qz>0,"Desk cursor behind player");
            const float mx=expectedX+2*(u-startU)*lens.tanX;
            const float my=expectedY-2*(v-startV)*lens.tanY;
            worst=std::max(worst,std::hypot(qx/qz-mx,qy/qz-my));
            ++count;
        }
    }
    std::printf("%d moving desk picks under occlusion, peak slope error %.7g.\n",count,worst);
    require(worst<.00004f,"Depth or headset steered the moving pointer");

    vr::ReferenceAim aim;
    vr::PointerSample prev{};
    float avatar[]{0,0,0};
    good_render::Camera cam{};
    cam.front[2]=1;cam.up[1]=1;cam.position[2]=-15;
    auto advance=[&](int tick,float u,const float* seat) {
        auto f=aim.update(tick,cam,lens,avatar,u,startV,tick<=1?-1.f:1.f/45,true,&prev,seat);
        float mapped=vr::PointerField::apply(u,f.x);
        prev=vr::PointerSample::capture(cam,lens,avatar,u,startV,mapped,
                                       vr::PointerField::apply(startV,f.y));
        return aim.contact().z;
    };
    advance(1,startU,arm);
    require(advance(17,startU,arm)>0,"No measured desk pick");
    require(advance(33,startU+.001f,arm)>0,"Dropped small physical motion");
    require(!advance(49,startU+.0015f,nullptr),"Kept desk after camera change");
    require(advance(65,startU+.0015f,arm)>0,"No desk reacquisition");
    avatar[0]+=10;cam.position[0]+=10;
    require(!advance(81,startU+.002f,arm),"Held moving cursor through teleport");
    require(advance(97,startU+.002f,arm)>0,"Lost input after teleport");
    require(!advance(113,.90f,arm),"Warp kept old aim");
    require(advance(129,.90f,arm)>0,"No aim after warp");
    require(!advance(427,.898f,arm),"Stale motion steered aim");
    require(advance(443,.898f,arm)>0,"No recovery after stale motion");
    const auto before=aim.contact();
    aim.hidden(600);
    aim.hidden(684);
    require(advance(700,.897f,arm)>0 && std::abs(aim.contact().x-before.x)<.004f,
            "Short stationary click broke the desk anchor");
    aim.hidden(1300);
    require(!advance(1316,.896f,arm),"Long absence preserved a stale cursor");
}
void clickDuringTurn() {
    // Compare the same desk ray with and without a physical camera
    // capture. Raw packets, a held click and XR frames are independent.
    constexpr vr::Lens lens{1,.5625f};
    constexpr float u=.46f,v=.5f;
    const float feet[]{0,0,0},arm[]{0,0,-8};
    for(int sign:{-1,1}) for(int count:{4,6,9}) for(int px:{-2,0,2})
        for(float depth:{0.f,1.f/54.f}) {
            vr::ReferenceAim free,pressed;
            auto cam=vr::PointerView::direction(0,0).head;
            cam.position[2]=-15;
            const auto read=vr::PointerSample::capture(cam,lens,feet,u,v,u,v,1,arm);
            for(auto aim:{&free,&pressed}) {
                aim->update(1,cam,lens,feet,u,v,-1,true,nullptr,arm,1);
                aim->update(17,cam,lens,feet,u,v,depth,true,&read,arm,2);
                require(aim->contact().z!=0,"No initial contact for click");
            }
            for(int frame=1;frame<=count;++frame) {
                const auto now=17+frame*16;
                cam=vr::PointerView::direction(float(sign*frame*3*rad),0).head;
                for(int j=0;j<3;j++) cam.position[j]=-15*cam.front[j];
                const float mouse=u+(frame==count ? px/2560.f:0.f);
                free.update(now,cam,lens,feet,mouse,v,-1,true,nullptr,arm,frame+2);
                if(frame!=count) pressed.hidden(now);
                else pressed.update(now,cam,lens,feet,mouse,v,-1,true,nullptr,arm,frame+2);
            }
            const auto expected=free.contact(),actual=pressed.contact();
            require(actual.z!=0 && std::abs(expected.x-actual.x)<.00002f &&
                    std::abs(expected.y-actual.y)<.00002f && std::abs(expected.z-actual.z)<.002f,
                    "Click during head rotation fell behind the uninterrupted ray");
        }
}
void hiddenCameraChain() {
    constexpr vr::Lens lens{1,.5625f};
    const float feet[]{0,0,0},arm[]{0,0,-8};
    const auto viewAt=[&](float angle) {
        auto view=vr::PointerView::direction(angle*float(rad),0);
        for(int k=0;k<3;++k) view.head.position[k]=-15*view.head.front[k];
        return view;
    };
    const auto base=viewAt(0);
    const auto pin=[&](float u,float v) {
        vr::ReferenceAim aim;
        const auto read=vr::PointerSample::capture(base.head,lens,feet,u,v,u,v,1,arm);
        aim.update(1,base.head,lens,feet,u,v,-1,true,nullptr,arm,1);
        aim.update(17,base.head,lens,feet,u,v,0,true,&read,arm,2);
        require(aim.contact().z<0,"Missing initial desk ray");
        return aim;
    };
    unsigned runs=0;
    for(int sign:{-1,1}) for(int frames:{9,12,17}) for(int dx:{-2,0,2})
        for(float u:{.1f,.46f,.9f}) for(float v:{.1f,.5f,.9f}) {
            auto free=pin(u,v),pressed=free,missing=free;
            auto read=vr::PointerSample::capture(base.head,lens,feet,u,v,u,v,2,arm);
            for(int k=1;k<=frames;++k) {
                const auto now=17+24*k;
                const auto pose=viewAt(float(sign*4*k));
                const auto x=k==frames ? u+float(dx)/2560.f : u;
                const auto f=free.update(now,pose.head,lens,feet,x,v,0,true,&read,arm,k+2,nullptr,&pose);
                read=vr::PointerSample::capture(pose.head,lens,feet,x,v,
                    vr::PointerField::apply(x,f.x),vr::PointerField::apply(v,f.y),k+2,arm);
                if(k<frames) {
                    pressed.hidden(now,pose.head,lens,feet,arm,&pose);
                    missing.hidden(now);
                    require(!pressed.contact().z,"A hidden update published a contact");
                } else {
                    for(auto* a:{&pressed,&missing})
                        a->update(now,pose.head,lens,feet,x,v,-1,true,nullptr,arm,3,nullptr,&pose);
                }
            }
            const auto shown=free.contact(),back=pressed.contact();
            const bool match=shown.z!=0 && back.z!=0 && std::abs(shown.x-back.x)<.00002f &&
                             std::abs(shown.y-back.y)<.00002f && std::abs(shown.z-back.z)<.002f;
            if(!match) std::printf("Turn %d frames %d step %d, at %.2f %.2f, reference %.6f %.6f %.4f, resumed %.6f %.6f %.4f\n",
                sign,frames,dx,u,v,shown.x,shown.y,shown.z,back.x,back.y,back.z);
            require(match,"A continuous camera turn lost its pointer");
            require(!missing.contact().z,"An unobserved camera cut kept a stale ray");
            ++runs;
        }
    // A genuine cut during a hold must not be hidden by matching end
    // poses. A long chain of valid samples cannot extend the pick either.
    for(int why=0;why<5;++why) {
        auto aim=pin(.5f,.5f);
        const float teleported[]{4,0,0},otherArm[]{0,0,-7};
        const int frames=why==4 ? 33:8;
        for(int i=1;i<frames;++i) {
            const bool change=i==3;
            const auto camera=change && why==0 ? viewAt(65) : base;
            aim.hidden(17+16*i,camera.head,change && why==1 ? vr::Lens{1.1f,.6f}:lens,
                       change && why==2 ? teleported:feet,change && why==3 ? otherArm:arm,&camera);
        }
        aim.update(17+16*frames,base.head,lens,feet,.5f,.5f,-1,true,nullptr,arm,3);
        require(!aim.contact().z,"Hidden samples renewed an expired or interrupted pick");
    }
    std::printf("%u desk rays through 36 to 68 degree turns and five invalidations.\n",runs);
}
void movingStart() {
    constexpr vr::Lens lens{1.f,.5625f};
    const float feet[]{100,100,100},arm[]{1,3,-8};
    good_render::Camera base{};
    base.front[2]=1;base.up[1]=1;
    for(int i=0;i<3;++i) base.position[i]=feet[i]-15*base.front[i];
    // Start immediately in motion. The last camera, arm and raw coordinate
    // must all travel with the read, including when ticks are identical.
    auto start=[&](int reject) {
        constexpr int w=2560,h=1440;
        constexpr float u=1200.5f/w,v=756.5f/h;
        float mouse=reject==7 ? .1f:u+.0125f;
        const float vertical=v-.009f;
        vr::ReferenceAim aim;
        aim.update(100,base,lens,feet,u,v,-1,true,nullptr,arm,10);
        const auto read=vr::PointerSample::capture(base,lens,feet,u,v,u,v,reject==1 ? 9:10,
                                                    reject==2 ? nullptr:arm);
        auto cam=base;
        const float s=std::sin(.035f),c=std::cos(.035f);
        cam.front[0]=-s;cam.front[2]=c;
        float here[]{feet[0]+(reject==3 ? 5.f:.07f),feet[1],feet[2]};
        float nowArm[]{arm[0]+(reject==4 ? .5f:0),arm[1],arm[2]};
        for(int i=0;i<3;++i) cam.position[i]=here[i]-15*cam.front[i];
        const auto field=aim.update(reject==5 ? 192:100,cam,lens,here,mouse,vertical,
                                    reject==6 ? .2f:1.f/33,reject!=8,&read,nowArm,11);
        const auto mark=aim.contact();
        if(reject) {
            require(mark.z==0,"Attached an incompatible moving probe");
            return;
        }
        const float ax=((2*u-1)*33-1)/26+2*(mouse-u);
        const float ay=((1-2*v)*lens.tanY*33-3)/26+2*(v-vertical)*lens.tanY;
        const float x=ax*26+1,y=(ay*26+3)/lens.tanY,z=18;
        const float depth=15-s*x+c*z;
        const float tx=.5f+.5f*(x*c+s*z)/depth,ty=.5f-.5f*y/depth;
        require(mark.z>0 && std::abs(mark.z-depth)<.0002f &&
                std::abs(mark.x-tx)<.00001f && std::abs(mark.y-ty)<.00001f &&
                std::abs(vr::PointerField::apply(mouse,field.x)-tx)<.00001f &&
                std::abs(vr::PointerField::apply(vertical,field.y)-ty)<.00001f,
                "Lost physical delta on the first moving desk sample");
    };
    for(int i=0;i<=8;++i) start(i);
    for(bool moving:{false,true}) {
        vr::ReferenceAim aim;
        vr::PointerSample last;
        for(int i=0;i<8;++i) {
            const float u=.5f+(moving ? i*.004f:0),v=.6f;
            const auto field=aim.update(200+11*i,base,lens,feet,u,v,i ? .2f : -1,true,
                                        i ? &last:nullptr,arm,20+i);
            const auto mark=aim.contact();
            if(i<2) require(mark.z==0,"Pinned a single surface behind the observer");
            else require(mark.z<0 && std::abs(mark.x-u)<.00001f && std::abs(mark.y-v)<.00001f,
                         "Repeated behind-seat depth lost or mirrored the direction");
            last=vr::PointerSample::capture(base,lens,feet,u,v,vr::PointerField::apply(u,field.x),
                                             vr::PointerField::apply(v,field.y),20+i,arm);
        }
    }
}

void depthPatch() {
    using vr::PointerRect;
    for(int width:{1,7,320,1919,2560,4096}) for(int height:{1,9,720,1200}) {
        for(int x:{0,width/2,width-1}) for(int y:{0,height/2,height-1}) for(bool desk:{true,false}) {
            auto b=PointerRect::around(width,height,x,y,desk);
            require(b.cols<=PointerRect::side && b.rows<=PointerRect::side &&
                    b.left>=0 && b.left<=x && b.left+b.cols>x && b.left+b.cols<=width &&
                    b.top>=0 && b.top<=y && b.top+b.rows>y && b.top+b.rows<=height &&
                    (desk || (b.rows==1 && b.cols==1)),"Unsafe cursor depth box");
        }
    }
    const auto b=PointerRect::around(1000,800,550,400,true);
    constexpr int pitch=64;
    float data[pitch*51]{};
    std::fill_n(data,pitch*51,.2f);
    vr::PointerPatch p{b,data,pitch,100};
    const int i=(400-b.top)*pitch+550-b.left;
    require(p.read(.4f,.5f)<0 && p.read(.55f,.5f)==.05f,"Patch bounds or pitch");
    data[i]=std::numeric_limits<float>::quiet_NaN();
    require(p.read(.55f,.5f)<0,"Bad depth in patch");
    data[i]=1;
    require(!p.read(.55f,.5f),"No far-plane read");
    data[i]=.2f;
    vr::CameraDelta d{};
    d.rotation[0]=d.rotation[4]=d.rotation[8]=1;
    const auto solve=[&]{return p.resolve(d,{1,.8f},0,0,.04f,.03f);};
    require(solve()==.03f,"Invented parallax without a baseline");
    d.translation[0]=2;d.translation[2]=.5f;
    require(std::abs(solve()-1.f/19.5f)<.0008f,"Patch did not find the surface");
    d.translation[0]=-2;
    require(solve()==.03f,"Matched a surface outside the patch");
    d.translation[0]=0;d.translation[1]=-1.6f;
    auto vertical=PointerRect::around(1000,800,500,440,true);
    p.box=vertical;
    require(std::abs(solve()-1.f/19.5f)<.0008f,"Vertical epipolar line");
    d.rotation[8]=-1;
    require(solve()==.03f,"Sampled behind the camera");

    // At 2160p the ground extension leaves 544 rows below the centre.
    // A 20 m wall projects 270 rows down, just beyond the original crop.
    good_render::Camera camera{};
    camera.front[2]=camera.up[1]=1;
    const float feet[3]{},arm[]{0,-3,0};
    const vr::Lens lens{1,.6f};
    const auto ray=vr::PointerSample::capture(camera,lens,feet,.5f,.5f,.5f,.5f,1,arm);
    const auto tall=ray.area(3840,2160);
    require(tall.top+tall.rows-1080>PointerRect::maxSide+1 &&
            tall.rows<=PointerRect::maxRows,"Expected a tall ground crop");
    std::vector<float> wall(size_t(tall.cols)*tall.rows,.2f);
    const vr::PointerPatch ground{tall,wall.data(),tall.cols,100};
    d.rotation[8]=1;
    d.translation[1]=-3;d.translation[2]=0;
    require(std::abs(ground.resolve(d,lens,0,0,.04f,.03f)-.05f)<.00001f,
            "A valid vertical search used the horizontal readback limit");
    // The extra rows do not allow a wider search.
    std::vector<float> wideWall(640*17,.2f);
    const vr::PointerPatch wide{{3840,2160,1920,1072,640,17},wideWall.data(),640,100};
    d.translation[0]=3;d.translation[1]=0;
    require(wide.resolve(d,lens,0,0,.04f,.03f)==.03f,"Accepted an oversized horizontal search");
}
void delayedStart() {
    constexpr vr::Lens lens{1.24f,.7f};
    const float arm[]{0,3,-10},feet[]{0,0,0};
    good_render::Camera c{};
    c.front[2]=1;c.up[1]=1;c.position[2]=-14;
    const float u=.4f,v=.6f;
    for(unsigned lag=1;lag<=7;++lag) for(unsigned test=0;test<4;++test) {
        vr::ReferenceAim aim;
        const auto read=vr::PointerSample::capture(c,lens,feet,u,v,u,v,21,arm);
        for(unsigned i=0;i<lag;++i) {
            const auto x=test==1 && !i ? u+.01f:u+i*.004f;
            aim.update(1+i*10,c,lens,feet,x,v,-1,true,nullptr,arm,21+i);
        }
        const auto x=u+lag*.004f;
        aim.update(test==2?96:1+lag*10,c,lens,feet,x,v,1.f/24,test!=3,&read,arm,21+lag);
        const auto mark=aim.contact();
        if(test) require(!mark.z,"Delayed read from a different or expired gesture");
        else require(std::abs(mark.z-24)<.0001f && std::abs(mark.x-(u+(x-u)*20/24))<.00001f,
                     "Skipped or delayed the hand while waiting on depth");
    }
}
void edgeTracking() {
    // A fixed desk with the game camera sweeping over the player's
    // shoulder, into the ground and back. At the edge the game depth
    // alternates from a nearby surface to a distant wall and sky.
    constexpr vr::Lens lens{1.24517f,.700408f};
    constexpr int width=2560,height=1440;
    float feet[3]{},arm[]{0,8.36f,-8.45f};
    float peak=0;
    unsigned tracked=0;
    for(int startX:{755,1280,1805}) for(int startY:{424,741,1059}) for(int move:{0,1}) {
        vr::ReferenceAim aim;
        vr::PointerSample read{};
        float lastX=0,lastY=0;
        for(unsigned i=0;i<1250;i++) {
            const float t=.01f*i;
            const float turn=1.02f*std::sin(1.12f*t);
            const float pitch=.445f-.68f*std::cos(1.68f*t);
            const float range=std::clamp(11.f-16.f*pitch,3.1f,15.24f);
            const float c=std::cos(turn),s=std::sin(turn),cp=std::cos(pitch),sp=std::sin(pitch);
            good_render::Camera cam{};
            cam.front[0]=-s*cp;cam.front[1]=sp;cam.front[2]=c*cp;
            cam.up[0]=s*sp;cam.up[1]=cp;cam.up[2]=-c*sp;
            for(int k=0;k<3;k++) cam.position[k]=(k==1?2.f:0.f)-range*cam.front[k];
            const int x=startX+move*int(94*std::sin(2.2f*t));
            const int y=startY+move*int(16*std::sin(3.f*t));
            const float u=(x+.5f)/width,v=(y+.5f)/height;
            const float inverse=i<10 ? 1.f/25 : (i/17)%3==0 ? 0.f : (i/17)%3==1 ? 1.f/3.1f:1.f/73;
            const auto f=aim.update(i*10+1,cam,lens,feet,u,v,i?inverse:-1,true,&read,arm,i+1);
            const int px=vr::PointerField::pixel(x,width,f.x),py=vr::PointerField::pixel(y,height,f.y);
            read=vr::PointerSample::capture(cam,lens,feet,u,v,(px+.5f)/width,(py+.5f)/height,i+1,arm);
            if(i) {
                const auto m=aim.contact();
                require(m.at(px,py,width,height)!=0,"Dropped desk cursor at a clamped edge");
                if(i>1) peak=std::max({peak,std::abs(m.x-lastX),std::abs(m.y-lastY)});
                lastX=m.x;lastY=m.y;++tracked;
            }
        }
    }
    std::printf("Desk sweep: %u contacts, largest normalized step %.5f.\n",tracked,peak);
    require(peak<.08f,"Saturated pointer crossed the rectangle");
}
void visorEdge() {
    // A continuous sweep through the back of the desk and home again.
    // Use opposite turns for the HMD and GW2 to catch a swapped basis.
    vr::Lens lens{1.24f,.70f};
    float previous[2]{};
    for(int n=0;n<=1440;++n) {
        const float yaw=n*.00436332313f;
        const float pitch=.6f*std::sin(yaw);
        const auto view=vr::PointerView::direction(yaw,pitch);
        auto camera=vr::PointerView::direction(-yaw,-pitch*.7f).head;
        vr::CameraDelta base,local;
        require(vr::relativeCamera(vr::PointerView::direction(0,0).head,camera,base) &&
                vr::relativeCamera(camera,view.head,local),"Cursor fixture basis");
        float held[]{base.rotation[6],base.rotation[7],base.rotation[8]};
        float inverse=.03f;
        const bool guided=vr::referenceGuide(view,camera,held,inverse,lens,.5f,.5f);
        auto component=[&](int i) {
            return held[0]*local.rotation[i]+held[1]*local.rotation[i+3]+held[2]*local.rotation[i+6];
        };
        const float z=component(2),x=component(0)/z,y=component(1)/z;
        require(z>.15f && std::hypot(x,y)<1.051f,"Lost the pointer beyond the visor");
        if(n<90 || n>1350)
            require(!guided && held[0]==base.rotation[6] && inverse==.03f,"Normal head motion pulled on the cursor");
        if(n) require(std::hypot(x-previous[0],y-previous[1])<.03f,"Edge guide flipped during a turn");
        previous[0]=x;previous[1]=y;
    }
}
void cursorBounds() {
    using View=vr::PointerView;
    struct Fov {float left,right,up,down;};
    const Fov l{-1.04f,.87f,.861f,-1.05f},r{-.88f,1.03f,.866f,-1.045f};
    const auto limits=View::Bounds::common(l,r);
    require(!View::Bounds::common(l,Fov{}).left && limits.left>1.1f && limits.left<1.2f &&
            limits.right<limits.left && limits.down>1.5f && limits.up<1.15f,"Incorrect binocular field");
    auto view=View::direction(0,0);
    view.bounds=limits;
    const auto game=view.head;
    const vr::Lens lens{1.245f,.70f};
    float d=.01f;
    float lower[]{.78f,-1.10f,1};
    require(!vr::referenceGuide(view,game,lower,d,lens,.75f,.84f) && d==.01f,
            "Visible desk pointer pulled into a circular guide");
    float upper[]{.78f,1.34f,1};
    require(vr::referenceGuide(view,game,upper,d,lens,.75f,.12f) && upper[1]<limits.up*upper[2],
            "Upper edge escaped the shared image");
    const float roll[]{0,0,.70710678f,.70710678f};
    view.orient(0,roll,limits);
    float right[]{1.35f,0,1};
    require(!vr::referenceGuide(view,game,right,d,lens,.75f,.5f),"Head roll ignored the lower eye field");
}
// Measure a registered contact independently, in the observer's axes.
// The contact may move on the desktop when its depth changes. Its
// direction on the desk must not depend on which object was hit first.
void absoluteDesk() {
    using namespace vr;
    constexpr int w=2561,h=1441;
    constexpr Lens lens{1.245f,.7f};
    constexpr PointerFrustum optics{1.145f,1.111f,1.05f,1.6f};
    const float feet[3]{},arm[]{0,8,-8};
    const float identity[]{0,0,0,1};
    auto head=PointerView::direction(0,-.17f);
    const float q[]{std::sin(-.085f),0,0,std::cos(-.085f)};
    head.orient(0,q,optics);
    const auto source=PointerView::direction(0,-.25f).head;
    auto camera=source;
    camera.position[1]=4;camera.position[2]=-14;
    CameraDelta toDesk{};
    auto seat=PointerView::direction(0,0).head;
    std::copy_n(arm,3,seat.position);
    require(relativeCamera(camera,seat,toDesk),"Bad desk fixture");
    const auto angle=[&](PointerContact tip,int axis) {
        const float dx=(2*tip.x-1)*lens.tanX,dy=(1-2*tip.y)*lens.tanY;
        const auto at=[&](int i) {
            const auto* r=toDesk.rotation;
            return dx*r[i]+dy*r[i+3]+r[i+6]+(tip.z>0 ? toDesk.translation[i]/tip.z:0);
        };
        return std::atan2(at(axis),at(2));
    };
    for(int row=0;row<7;++row) for(int col=0;col<7;++col) {
        PointerAim aim;
        PointerSample sample;
        for(unsigned i=1;i<=48;++i) {
            const int x=i<20?col*(w-1)/6:w/2,y=i<20?row*(h-1)/6:h/2;
            const float u=(x+.5f)/w,v=(y+.5f)/h;
            const auto before=aim.mapping().pixel(x,y,w,h);
            const float z=i<21 ? (col%3==0 ? .03f:col%3==1 ? .06f:0.f) : i<32 ? .05f:0.f;
            aim.update(20*i,camera,lens,feet,u,v,z,true,&sample,arm,i,nullptr,&head);
            const auto map=aim.mapping();
            const auto [px,py]=map.pixel(x,y,w,h);
            const auto mark=aim.contact();
            require(map.projection && mark.at(px,py,w,h)!=0,"Calibrated pick and hover diverged");
            require(px>=0 && py>=0 && px<w && py<h,"Projected pick escaped the game window");
            if(i==20 && (row!=3 || col!=3))
                require(before.x==px && before.y==py,"Move plus press used a different ray between frames");
            if(i>=20) {
                require(std::abs(angle(mark,0))<1.e-5f,"Centre yaw inherited the first pick");
                require(std::abs(angle(mark,1)-(-.78539816f+std::atan(.8f*lens.tanY)))<1.e-5f,
                        "Depth or gesture changed the vertical centre");
            }
            sample=PointerSample::capture(camera,lens,feet,u,v,(px+.5f)/w,(py+.5f)/h,i,arm);
        }
        ++head.epoch;
        aim.update(980,camera,lens,feet,.5f,.5f,0,true,&sample,arm,49,nullptr,&head);
        aim.update(1000,camera,lens,feet,.5f,.5f,0,true,&sample,arm,50,nullptr,&head);
        require(aim.mapping().projection.inverseMetres==.05f,"Pre-recenter depth entered the new gesture");
        aim.hidden(1010,camera,lens,feet,arm,&head);
        require(!aim.contact().z && aim.canFollow(1010),"Held desk exposed a click or forgot its arm");
        require(!aim.canFollow(1600),"A hidden desk renewed its own lifetime");
    }
    // A gentle turn across the antipode must not swap the two edges.
    for(bool orbit:{false,true}) for(float u:{.002f,.5f,.998f}) {
        PointerAim aim;
        float last[2]{};
        for(int i=0;i<=1440;++i) {
            const float yaw=i*.25f*float(rad);
            auto look=PointerView::direction(yaw,0);
            look.orient(0,identity,optics);look.orbit=orbit;
            auto src=look.head;
            // Coincident origin isolates the angular boundary rule.
            std::copy_n(arm,3,src.position);
            aim.update(i*8+1,src,lens,feet,u,.5f,-1,true,nullptr,arm,i+1,nullptr,&look);
            const auto tip=aim.contact();
            const float x=(2*tip.x-1)*lens.tanX,y=(1-2*tip.y)*lens.tanY;
            require(tip.z && x>=-optics.left-.001f && x<=optics.right+.001f,"Full turn lost the pick");
            if(i) require(std::hypot(x-last[0],y-last[1])<.035f,"Absolute ray flipped through the visor");
            last[0]=x;last[1]=y;
        }
    }
}
// With one registration per ray, a turn could move the RIGHT of the
// mouse field around behind its own centre. Test the actual axes in
// the visor, independent of clipping by a narrower game camera.
void handOrder() {
    using namespace vr;
    constexpr PointerFrustum bounds{1.16f,1.13f,1.11f,1.63f};
    constexpr Lens lens{1.245f,.70f};
    const float arm[]{0,8,-8};
    unsigned steps=0;
    for(bool orbit:{false,true}) for(float pitch:{-.6f,0.f,.6f}) for(int deg=-180;deg<=180;deg+=2) {
        const float yaw=deg*float(rad);
        const float u=std::sin(.5f*yaw),v=std::cos(.5f*yaw);
        const float a=std::sin(.5f*pitch),b=std::cos(.5f*pitch);
        const float q[]{a*v,b*u,-a*u,b*v};
        auto head=PointerView::direction(yaw,pitch);
        head.orient(0,q,bounds);head.orbit=orbit;
        auto camera=head.head;
        std::copy_n(arm,3,camera.position);
        DeskPointer p;
        require(p.place(head,camera,lens,arm,false),"Missing order-test camera");
        float lastY[33]{};
        for(int j=0;j<=32;++j) {
            float lastX=0;
            for(int i=0;i<=32;++i) {
                const auto r=p.map.direction((i+.5f)/33,(j+.5f)/33);
                const float x=r.v[0]/r.v[2],y=r.v[1]/r.v[2];
                require(r.v[2]>0 && x>=-bounds.left && x<=bounds.right &&
                        y>=-bounds.down && y<=bounds.up,"A ray escaped the shared eye bounds");
                if(i) require(x>lastX,"Rightward mouse travel reversed during a turn");
                if(j) require(y<lastY[i],"Downward mouse travel reversed during a turn");
                steps+=unsigned(i>0)+unsigned(j>0);
                lastX=x;lastY[i]=y;
            }
        }
    }
    std::printf("Ordered %u horizontal and vertical mouse steps across both camera modes.\n",steps);
}
// A character enters the ray against a far wall. From the desktop it
// appears 128 pixels to one side of the old pick. Both positions
// project onto the same cursor in VR. The wall remains fully visible
// at its old coordinate, so searching only around that coordinate can
// stay locked to the wrong object indefinitely.
void movingTarget() {
    using namespace vr;
    constexpr int w=2560,h=1440;
    const float feet[]{0,0,0},arm[]{0,0,-10};
    constexpr Lens lens{1,.6f};
    for(bool orbit:{false,true}) for(float side:{-1.f,1.f}) {
        auto view=PointerView::direction(0,0);
        view.bounds={1.1f,1.1f,.95f,.95f};view.recentered=true;
        view.epoch=7;view.orbit=orbit;
        auto c=view.head;
        c.position[0]=-2*side;c.position[2]=-10;
        PointerAim aim;
        PointerSample sample;
        std::vector<float> pixels;
        PointerPatch patch{};
        float inverse=-1,previous=.05f;
        for(unsigned step=1;step<=38;++step) {
            const bool visible=step>=7 && step<=26;
            aim.update(1000+step*16,c,lens,feet,.5f,.5f,inverse,true,&sample,arm,step,&patch,&view);
            auto mark=aim.contact();
            require(mark.z>0 && std::abs(mark.y-.5f)<1.e-5f,"Lost the moving target ray");
            const float world=(mark.x-.5f)*2*mark.z+c.position[0];
            require(std::abs(world)<.0001f,"A foreground transition moved the tip sideways");
            const float range=aim.mapping().projection.inverseMetres;
            require(std::abs(range-previous)<.0241f,"Abrupt depth change between eyes");
            previous=range;
            if(step>=11 && step<=26)
                require(std::abs(mark.z-10)<.02f,"The pointer stayed on the wall behind the target");
            if(step>=31 || step<=6)
                require(std::abs(mark.z-20)<.02f,"An expired foreground object still owned the cursor");
            sample=PointerSample::capture(c,lens,feet,.5f,.5f,mark.x,mark.y,step,arm);
            const auto box=sample.area(w,h);
            require(box.cols<=PointerRect::maxSide && box.rows<=PointerRect::maxRows &&
                    box.cols>PointerRect::side,"The readback missed the horizontal baseline");
            pixels.assign(size_t(box.rows)*box.cols,.20f);
            const int centre=int((.5f+side*.1f)*w)+int(step)*2-33;
            if(visible || step==34) // Include a single-frame foreground flash.
                for(int y=0;y<box.rows;++y) for(int x=0;x<box.cols;++x)
                    if(std::abs(x+box.left-centre)<42) pixels[y*box.cols+x]=.10f;
            patch={box,pixels.data(),box.cols,100};
            inverse=patch.read(mark.x,mark.y);
            require(inverse>0,"Target sample fell outside the GPU crop");
        }
    }
    std::puts("PASS: moving foreground and far wall in both directions and camera modes.");
}
void run() {
    movingTarget();
    handOrder();
    absoluteDesk();
    cursorBounds();
    visorEdge();
    delayedStart();
    edgeTracking();
    movingStart();
    clickDuringTurn();
    hiddenCameraChain();
    depthPatch();
    deskMotion();
    stationaryContact();
    pointerField();
    vr::CameraAim controller;
    auto sample=[&](double t,double yaw,double pitch=0.,double observed=0.,double age=.11,bool tracked=true) {
        const double c=std::cos(yaw*rad/2),s=std::sin(yaw*rad/2);
        const double cp=std::cos(pitch*rad/2),sp=std::sin(pitch*rad/2);
        const float q[]={float(c*sp),float(s*cp),float(-s*sp),float(c*cp)};
        return controller.target(q,t,observed*rad,0.,age,tracked);
    };
    auto a=sample(0,179,-9,-179);
    require(a.valid && std::abs(a.yawError/rad+2)<.001 && std::abs(a.pitch/rad+9)<.001,"wrap and pitch");
    sample(.01,180,-9);
    a=sample(.02,-179,-9);
    require(std::abs(a.yaw/rad+171)<.001,"capped lead across wrap");
    a=sample(.03,180,-9);
    require(std::abs(std::abs(a.yaw/rad)-180)<.001,"no lead on reversal");
    require(!sample(.04,10,90).valid && !sample(.05,0,0,0,.5).valid,"vertical and stale");
    require(!sample(.06,0,0,0,.1,false).valid,"invalid tracking");
    require(!sample(.07,std::numeric_limits<double>::quiet_NaN()).valid,"non-finite quaternion");
    a=sample(.08,53,10,53);
    require(a.valid && std::abs(a.yawError)<.00001,"no double rotation after reacquisition");
    controller.reset();
    for(int sign:{-1,1}) {
        controller.reset();
        for(int i=0;i<=297;++i) {
            const double t=i/90.,angle=sign*360*t/3.3;
            a=sample(t,angle,-9,angle);
            require(a.valid && std::abs(a.yawError/rad-(i<2?0:sign*360*.08/3.3))<.001,"full sweep");
        }
    }
    a=sample(4,0);
    require(a.valid && std::abs(a.yaw)<1e-5,"discard velocity after pause");
}
}
int main() {
    try {cameraTrajectory();run();}
    catch(const std::exception& ex) {std::fprintf(stderr,"%s\n",ex.what());return 1;}
    std::puts("Source-view aim math only. No game input issued.");
}
