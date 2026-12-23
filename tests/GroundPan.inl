// Compare an independent intersection of the desk ray with the point hit
// by the integer game pixel. Keep a one-frame delay for the measured
// surface while the camera swings around a moving character.
static void checkPan() {
    using namespace vr;
    constexpr int width=2560,height=1440;
    constexpr float farZ=500.f,rad=.01745329252f;
    const Lens lens{1.12f,.63f};
    const auto panel=HudPlacement::fit(16.f/9,100,51.5f,40);
    struct Score {
        int count{},miss{},reset{};
        float worst{};
        double sum{};
        void add(float err,bool cut) {
            ++count;sum+=err;worst=std::max(worst,err);miss+=err>.25f;reset+=cut;
        }
        void show(const char* name)const {
            std::printf("Ground %s. Samples %d, mean %.4f m, peak %.4f m, over 25 cm %d, default range %d.\n",
                        name,count,sum/count,worst,miss,reset);
        }
    } slow,fast,orbit;
    std::vector<float> data(PointerRect::maxSide*PointerRect::maxSide);
    for(int mode=0;mode!=3;++mode)for(int trial=0;trial!=6;++trial) {
        auto& score=mode==0?slow:mode==1?fast:orbit;
        const float degrees=mode==0?1.f:(trial%3+1)*1.5f+1;
        const float slope=trial<3?0.f:.06f;
        PointerAim aim;
        PointerSample previous{};
        PointerPatch crop{};
        const float u=(float(1120+160*(trial%3))+.5f)/width;
        const float v=(float(944+59*(trial%3))+.5f)/height;
        const auto raw=panel.point(u,v);
        for(int step=0;step!=192;++step) {
            const int travel=std::max(0,step-12);
            const int az=travel<=90 ? travel:180-travel;
            const float t=step*.095f;
            const float yaw=std::remainder((172+degrees*az)*rad,6.283185307f);
            const float head=.18f*std::sin(t),source=yaw+head-.11f*std::cos(t*.6f);
            const float cs=std::cos(source),ss=std::sin(source);
            const float c=std::cos(yaw),s=std::sin(yaw);
            const float feet[]{2.f*std::sin(.43f*t),slope*std::cos(t),std::cos(t)};
            const float arm[]{9.548f*s,8.356f,-9.548f*c};
            auto view=PointerView::direction(yaw+head,.06f*std::cos(t));
            view.bounds={1.15f,1.15f,1.15f,1.15f};
            view.ui={panel,{}};view.epoch=1;view.recentered=true;view.deskYaw=yaw;
            view.orbit=mode==2;
            auto camera=PointerView::direction(source,-.42f+.04f*std::sin(t)).head;
            camera.position[0]=feet[0]+13.49f*ss;
            camera.position[1]=feet[1]+7.08f;
            camera.position[2]=feet[2]-13.49f*cs;
            const float aligned[]{13.49f*ss,7.08f,-13.49f*cs};
            const auto seat=view.orbit?aligned:arm;
            const auto f=camera.front,up=camera.up,p=camera.position;
            const auto ground=[&](float ax,float ay) {
                const float dz=f[2]+ax*ss+ay*up[2],dy=f[1]+ay*up[1];
                return (p[1]-slope*p[2])/std::max(.001f,slope*dz-dy);
            };
            const float inv=previous.serial?crop.read(previous.u,previous.v):-1.f;
            aim.update(5000+22*step,camera,lens,feet,u,v,inv,true,&previous,seat,step+1,&crop,&view);
            const auto map=aim.mapping();
            const auto contact=aim.contact();
            REQUIRE(contact.z>0);
            if(step>=12) {
                const auto pixel=map.pixel(int(u*width),int(v*height),width,height);
                const float ax=(2*(pixel.x+.5f)/width-1)*lens.tanX;
                const float ay=(1-2*(pixel.y+.5f)/height)*lens.tanY;
                const float axial=ground(ax,ay);
                const float x=p[0]+axial*(f[0]+ax*cs+ay*up[0]);
                const float z=p[2]+axial*(f[2]+ax*ss+ay*up[2]);
                const float dx=c*raw.x-s*raw.z,dz=s*raw.x+c*raw.z;
                const float range=(seat[1]-slope*seat[2])/(slope*dz-raw.y);
                const float wantedX=feet[0]+seat[0]+dx*range,wantedZ=feet[2]+seat[2]+dz*range;
                score.add(std::hypot(x-wantedX,z-wantedZ),map.projection.inverseMetres==.05f);
            }
            if(!view.orbit && step==191) {
                // A genuine change in boom length, lateral offset,
                // height or tracking space must still restart range.
                for(int cut=0;cut!=5;++cut) {
                    auto changed=aim;
                    auto eye=view;
                    float moved[]{arm[0],arm[1],arm[2]};
                    if(cut==0){moved[0]-=s;moved[2]+=c;}
                    if(cut==1){moved[0]+=.6f*c;moved[2]+=.6f*s;}
                    if(cut==2)moved[1]-=.6f;
                    if(cut==3)++eye.epoch;
                    if(cut==4)eye.deskYaw+=1.f;
                    changed.update(5000+22*(step+1),camera,lens,feet,u,v,-1,true,
                                   nullptr,moved,step+2,nullptr,&eye);
                    REQUIRE(changed.mapping().projection.inverseMetres==.05f);
                }
            }
            previous=PointerSample::capture(camera,lens,feet,u,v,contact.x,contact.y,step+1,seat);
            const auto box=previous.area(width,height);
            crop={box,data.data(),box.cols,farZ};
            for(int j=0;j<box.rows;++j) {
                const float ay=(1-2*(box.top+j+.5f)/height)*lens.tanY;
                for(int i=0;i<box.cols;++i) {
                    const float ax=(2*(box.left+i+.5f)/width-1)*lens.tanX;
                    data[j*box.cols+i]=std::min(1.f,ground(ax,ay)/farZ);
                }
            }
        }
    }
    slow.show("slow pan");fast.show("fast pan");orbit.show("orbit");
    for(const auto& group:{slow,fast,orbit}) {
        REQUIRE(group.count==1080 && !group.miss && !group.reset);
        REQUIRE(group.worst<.06f && group.sum/group.count<.02);
    }
}
