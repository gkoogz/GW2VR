// Analytic ground under a rendered desk ray. Build a depth patch from
// the native camera, deliver it one update late, and intersect the picked
// native pixel with the ground independently. No game data or GPU required.
static void checkGround() {
    using namespace vr;
    constexpr int width=2560,height=1440;
    constexpr float farPlane=500;
    const Lens lens{1.12f,.63f};
    const auto layout=HudPlacement::fit(16.f/9,100,51.5f,40);
    const float feet[3]{},seat[]{0,8.348f,-9.538f};
    auto camera=PointerView::direction(0,-.42f).head;
    camera.position[1]=7.08f;camera.position[2]=-13.49f;
    auto view=PointerView::direction(0,0);
    view.bounds={1.15f,1.15f,1.15f,1.15f};
    view.ui={layout,{}};view.epoch=1;view.recentered=true;
    auto hits=[](float,float y,float z,float,float dy,float dz,float slope,float& t) {
        const float dot=dy-slope*dz;
        if(!(dot<-.001f))return false;
        t=(slope*z-y)/dot;
        return t>.1f;
    };
    const auto at=[&](float,float v,float slope) {
        const float y=(1-2*v)*lens.tanY;
        const float dy=camera.front[1]+y*camera.up[1],dz=camera.front[2]+y*camera.up[2];
        float t=0;
        if(!hits(0,camera.position[1],camera.position[2],0,dy,dz,slope,t))return farPlane;
        return std::min(t,farPlane);
    };
    struct Score {
        int count{},large{},bad{}; double sum{},peak{};
        void add(double error) {
            ++count;sum+=error;peak=std::max(peak,error);large+=error>.25;bad+=error>1;
        }
        void report(const char* name)const {
            std::printf("Ground %s, %d samples, mean %.4f m, peak %.4f m, >25cm %d, >1m %d.\n",
                name,count,sum/count,peak,large,bad);
        }
    } settled,moving,late;
    std::vector<float> data(PointerRect::maxSide*PointerRect::maxSide);
    for(float slope:{-.08f,0.f,.12f}) {
        for(int scene=0;scene<4;++scene) {
            PointerAim solver;
            PointerSample previous{};
            PointerPatch crop{};
            for(int frame=1;frame<=138;++frame) {
                const float phase=frame*.092f+scene*1.57f;
                const float u=(std::floor(width*(.5f+.127f*std::sin(phase)))+.5f)/width;
                const float v=(std::floor(height*(.667f+.083f*std::cos(phase)))+.5f)/height;
                const float inv=previous.serial?crop.read(previous.u,previous.v):-1;
                solver.update(5000+22*frame,camera,lens,feet,u,v,inv,true,&previous,seat,frame,&crop,&view);
                const auto map=solver.mapping();
                const auto contact=map.projection.contact(u,v);
                REQUIRE(contact.z>0);
                const auto measure=[&](float a,float b,Score& stats) {
                    const auto ray=layout.point(a,b);
                    float depth=0;
                    REQUIRE(hits(0,seat[1],seat[2],ray.x,ray.y,ray.z,slope,depth));
                    const float wantedX=ray.x*depth,wantedZ=seat[2]+ray.z*depth;
                    const auto pixel=map.pixel(int(a*width),int(b*height),width,height);
                    const float px=(pixel.x+.5f)/width,py=(pixel.y+.5f)/height;
                    const float axial=at(px,py,slope);
                    const float actualX=axial*(2*px-1)*lens.tanX;
                    const float actualZ=camera.position[2]+axial*(camera.front[2]+(1-2*py)*lens.tanY*camera.up[2]);
                    stats.add(std::hypot(actualX-wantedX,actualZ-wantedZ));
                };
                if(frame>18) {
                    measure(u,v,moving);
                    measure(u,v+24.f/height,late);
                }
                previous=PointerSample::capture(camera,lens,feet,u,v,contact.x,contact.y,frame,seat);
                const auto box=previous.area(width,height);
                crop={box,data.data(),box.cols,farPlane};
                for(int k=0;k<box.rows;++k) {
                    const auto z=at(.5f,(box.top+k+.5f)/height,slope)/farPlane;
                    std::fill_n(data.data()+k*box.cols,box.cols,z);
                }
                if(frame==138) {
                    for(int j=1;j<=15;++j) {
                        previous.serial=frame+j-1;
                        solver.update(5000+22*(frame+j),camera,lens,feet,u,v,crop.read(previous.u,previous.v),
                                      true,&previous,seat,frame+j,&crop,&view);
                    }
                    const auto target=solver.mapping().projection.contact(u,v);
                    settled.add(std::abs(at(target.x,target.y,slope)-target.z));
                }
            }
        }
    }
    settled.report("settled depth");
    moving.report("sweep");
    late.report("24 px before key");
    REQUIRE(settled.count==12 && moving.count==1440 && late.count==1440);
    REQUIRE(settled.peak<.05 && moving.peak<.08 && late.peak<.08 && late.sum/late.count<.02);
    // A flat patch can guide the next count. A ledge, sky boundary or
    // range inconsistent with the displayed tip cannot extend that plane.
    CameraDelta identity{};
    for(int k:{0,4,8})identity.rotation[k]=1;
    const PointerPatch small{{1280,720,602,322,77,77},data.data(),77,farPlane};
    std::fill_n(data.data(),77*77,.04f);
    const PointerContact point{.5f,.5f,20};
    REQUIRE(PointerSurface::fit(small,lens,lens,identity,point));
    REQUIRE(!PointerSurface::fit(small,lens,lens,identity,{.5f,.5f,21}));
    for(int k=0;k<77;++k)std::fill_n(data.data()+77*k+53,24,.021f);
    REQUIRE(!PointerSurface::fit(small,lens,lens,identity,point));
    std::fill_n(data.data(),77*77,1.f);
    REQUIRE(!PointerSurface::fit(small,lens,lens,identity,point));
}
