// Test-only. All events stay in the sentinel Rig. No file or device operations.
namespace replay {
namespace corner {
enum Gesture { Bare, LeftTap, RightTap, Steer };
enum Path { Straight, Corner, Reverse, Stop };
void longitudinal(int direction) {
    auto one=[](bool& down,unsigned vk,bool next) {
        if(down==next)return;
        down=next;
        const UINT kind=down?WM_KEYDOWN:WM_KEYUP;
        const auto result=event(kind,vk);
        check(result.message==kind && result.wParam==vk,"longitudinal movement intercepted");
    };
    one(g.w,'W',direction>0);
    one(g.s,'S',direction<0);
}
good_render::Camera camera(const Rig& r) {
    good_render::Camera c{};
    c.fov=70*rad;c.aspect=16.f/9;
    const float x=-std::sin(r.source*rad),z=std::cos(r.source*rad);
    const float s=std::sin(r.pitch*rad),k=std::cos(r.pitch*rad);
    c.front[0]=x*k;c.front[1]=s;c.front[2]=z*k;
    c.up[0]=-x*s;c.up[1]=k;c.up[2]=-z*s;
    c.position[0]=r.x-14*x*k;c.position[1]=1.9f-14*s;c.position[2]=r.z-14*z*k;
    return c;
}
// Change only the translating pivot. Headset pose, desk yaw, scene basis
// and eye separation are identical in the parked and following observers.
float probe(const good_render::Camera& c,const vr::WalkAvatar& scene,vr::CameraTrack& track,
            unsigned origin,bool look,float& pixels) {
    using namespace DirectX;
    vr::WalkFollow follow;
    vr::SeatPose pose;
    const auto a=track.at(1,1800),b=track.at(1,1812.5);
    const auto from=follow.sample(scene,1720,1,a),to=follow.sample(scene,1720,1,b);
    pose.sample(true,1,origin,1800,b);
    check(a.hasFeet && b.hasFeet && pose.arm.valid && std::isfinite(pose.desk),"lost late seat");
    const float dx=to.position[0]-from.position[0],dz=to.position[2]-from.position[2];
    const float metres=std::hypot(dx,dz);
    const auto head=look?gaze(812.5f):still(812.5f);
    const auto q=XMQuaternionRotationRollPitchYaw(head[1]*rad,head[0]*rad,0);
    const auto draw=[&](vr::WalkAvatar at) {
        vr::WalkAnchor anchor;
        auto view=anchor.measure(c,at,2.8f,1.9f,pose.desk,origin,pose.position);
        std::array<vr::Eye,2> eyes{};
        for(int i=0;i<2;++i) {
            XMFLOAT4 h;XMStoreFloat4(&h,q);
            std::memcpy(eyes[i].orientation,&h,sizeof h);
            XMFLOAT3 p;XMStoreFloat3(&p,XMVector3Rotate(XMVectorSet(i?.032f:-.032f,0,0,0),q));
            std::memcpy(eyes[i].position,&p,sizeof p);
        }
        vr::SeatFit fit;
        check(origin ? view.orbit(c,pose.arm,eyes[0],eyes[1]) :
                       fit.apply(c,view,{14,1.9f,0,true}),"camera placement failed");
        for(auto& eye:eyes)check(view.apply(c,eye),"unplaced eye");
        return eyes;
    };
    const auto parked=draw(from),live=draw(to);
    const auto vec=[](const float* p){return XMVectorSet(p[0],p[1],p[2],0);};
    const auto f=vec(c.front),up=vec(c.up),right=XMVector3Cross(up,f);
    const auto dot=[](FXMVECTOR x,FXMVECTOR y){return XMVectorGetX(XMVector3Dot(x,y));};
    const auto walk=XMVectorSet(dx,0,dz,0);
    const auto root=XMVectorSet(dot(walk,right),dot(walk,up),-dot(walk,f),0);
    for(int i=0;i<2;++i) {
        const auto eye=XMVectorSubtract(vec(live[i].position),vec(parked[i].position));
        // A perfectly carried root should stay fixed relative to both eyes.
        check(XMVectorGetX(XMVector3Length(XMVectorSubtract(eye,root)))<.0001f,"pivot and root split");
        const auto* o=live[i].orientation;
        const auto local=XMVector3Rotate(eye,XMQuaternionConjugate(XMVectorSet(o[0],o[1],o[2],o[3])));
        // A static marker at (0,0,-10) in each parked eye, on a reference
        // 2048-square, tangent +/-1. Only the translation contribution.
        pixels=std::max(pixels,1024*std::hypot(XMVectorGetX(local),XMVectorGetY(local))/(10+XMVectorGetZ(local)));
    }
    return 80*metres;
}
void trial(Gesture action,int sign,bool look,Path change,int interval,bool early) {
    Rig r({"corner",50,80,0,1,.5f,120,.2394f,48,40});
    g.quantized=true;
    ax::clearField();ax::actions.gameplay=true;
    const auto taps=ax::grip.taps.load(),skills=ax::actions.starts.load();
    const auto pose=look?gaze:still;
    const int first=-sign,last=change==Stop?0:change==Straight?first:sign;
    const int endForward=change==Stop?0:change==Reverse?-sign:sign;
    const auto input=[&](int when,int side) {
        r.interval=when-r.previousTime;
        const bool drag=action==Steer && when>=500 && when<=800;
        const bool tap=(action==RightTap || action==LeftTap) && when>=720 && when<800;
        const int stroke=drag && when>=600 ? (when<760?-7:7) : 0;
        r.step(pose,drag || tap,stroke,side,0,action==LeftTap);
    };
    for(int t=20;t<=600;t+=20)input(t,t==600?first:0);
    longitudinal(sign);
    vr::CameraTrack track;
    good_render::Camera source{};
    vr::WalkAvatar scene{};
    const auto record=[&](int time) {
        const auto c=camera(r);
        const float feet[]{r.x,0,r.z};
        if(early && time==600)track.record(1,1596,c.position,r.desk.yaw,.5f,.5f,feet,1596,c.front);
        if(early && time>600)check(track.earlyStep(1,996+time,c.position,feet),"early step rejected");
        track.record(1,1000+time,c.position,r.desk.yaw,.5f,.5f,feet,1000+time,c.front,r.control.mousePan());
        if(time==720) {source=c;scene={{r.x,0,r.z},true};}
    };
    record(600);
    // The same five 40 ms physics samples. Number four arrives 0 or
    // 24 ms late. All key changes pass the real in-memory dispatch path.
    for(int t:{640,680,720,720+interval,800}) {
        const int lateral=int(g.d)-int(g.a),forward=int(g.w)-int(g.s);
        check(lateral==(t<800?first:last) && forward==(t<800?sign:endForward),"wrong diagonal");
        const float h=r.body*rad,m=.28f/std::sqrt(2.f);
        g.walkX+=m*(lateral*std::cos(h)-forward*std::sin(h));
        g.walkZ+=m*(lateral*std::sin(h)+forward*std::cos(h));
        input(t,t<=720?first:last);
        if(t==720+interval && endForward!=sign) {longitudinal(0);longitudinal(endForward);}
        record(t);
    }
    float px0=0,px2=0;
    const float fixed=probe(source,scene,track,0,look,px0);
    const float orbit=probe(source,scene,track,2,look,px2);
    const auto end=track.at(1,1900);
    expect(end.hasFeet && std::hypot(end.feet[0]-r.x,end.feet[2]-r.z)<.0001f,"did not settle at the confirmed endpoint");
    longitudinal(0);input(840,0);input(880,0);
    std::printf("corner gesture=%d forward=%d look=%d change=%d dt=%d/%d early=%d "
                "Fixed %.3fm/s %.2fpx Orbit %.3fm/s %.2fpx turns=%d taps=%u\n",
                int(action),sign,int(look),int(change),interval,80-interval,int(early),
                fixed,px0,orbit,px2,g.downs,ax::grip.taps.load()-taps);
    expect(ax::actions.starts==skills && !g.w && !g.s && !g.a && !g.d,"movement became a skill");
    expect((g.downs!=0)==(action==Steer),"unexpected body command or no drag");
    expect(ax::grip.taps==taps+unsigned(action==RightTap) && g.rightDown==g.rightUp &&
           g.rightUp==unsigned(action==RightTap),"right tap ownership changed");
    expect(g.physicalLeft==unsigned(action==LeftTap) && !g.left,"ordinary left tap changed");
    expect(std::abs(fixed-orbit)<.0001f && (fixed>0 || change==Stop) && fixed<16,"consecutive pair seat speed exceeded reversal guard");
    r.finish();ax::actions.gameplay=false;ax::clearField();
}
// Straddle the old cosine branch with two positions less than 0.1 mm
// apart and send both through the same camera and headset path.
void boundary(bool early) {
    vr::CameraTrack paths[2];
    Rig r({"boundary"});
    r.x=.84f;
    const auto c=camera(r);
    vr::WalkAvatar scene{{.84f,0,0},true};
    for(int j=0;j<2;++j) {
        auto& path=paths[j];
        const auto send=[&](int t,float x,float z) {
            r.x=x;r.z=z;
            const auto native=camera(r);
            const float p[]{x,0,z};
            if(early && t>600)check(path.earlyStep(1,996+t,native.position,p),"boundary early");
            path.record(1,1000+t,native.position,r.desk.yaw,.5f,.5f,p,1000+t,native.front,true);
        };
        if(early)send(596,0,0);
        for(int i=0;i<4;++i)send(600+40*i,.28f*i,0);
        send(784,1.12f,0);
        const float cosine=j?.4001f:.3999f;
        send(800,(4+cosine)*.28f,.28f*std::sqrt(1-cosine*cosine));
    }
    const auto a=paths[0].at(1,1812.5),b=paths[1].at(1,1812.5);
    const auto distance=std::hypot(a.feet[0]-b.feet[0],a.feet[2]-b.feet[2]);
    for(unsigned origin:{0u,2u}) {
        float left=0,right=0;
        const float v0=probe(c,scene,paths[0],origin,true,left);
        const float v1=probe(c,scene,paths[1],origin,true,right);
        std::printf("boundary early=%d mode=%u feet=%.6fm speed=%.3f/%.3f marker=%.3f/%.3fpx\n",
                    int(early),origin,distance,v0,v1,left,right);
        expect(distance<.001f && std::abs(left-right)<.2f,"angular threshold split the same walk");
    }
    r.finish();
}
void run() {
    boundary(false);boundary(true);
    for(Gesture gesture:{Bare,LeftTap,RightTap,Steer})for(int sign:{-1,1})
        for(bool look:{false,true})for(bool early:{false,true}) {
            trial(gesture,sign,look,Corner,40,early);
            for(Path change:{Straight,Corner,Reverse,Stop})trial(gesture,sign,look,change,64,early);
        }
}
} // namespace corner
} // namespace replay
