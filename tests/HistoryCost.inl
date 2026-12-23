// Optional controlled A/B timing. All timing fences belong to this
// executable. The headset path never waits for a box or a timestamp.
struct Timing {
    Device& gpu;
    ComPtr<ID3D11Query> complete,interval,stamp[2];
    Clock::time_point start,submitted;
    double cpu{},elapsed{},ms{};
    explicit Timing(Device& g,bool hardware):gpu(g) {
        D3D11_QUERY_DESC d{D3D11_QUERY_EVENT};
        expect(SUCCEEDED(gpu.d->CreateQuery(&d,&complete)),"Completion query");
        if(!hardware) return;
        d.Query=D3D11_QUERY_TIMESTAMP_DISJOINT;
        expect(SUCCEEDED(gpu.d->CreateQuery(&d,&interval)),"Timing interval");
        d.Query=D3D11_QUERY_TIMESTAMP;
        for(auto& s:stamp) expect(SUCCEEDED(gpu.d->CreateQuery(&d,&s)),"Timestamp");
    }
    void begin() {
        start=Clock::now();
        if(interval) {
            gpu.c->Begin(interval.Get());
            gpu.c->End(stamp[0].Get());
        }
    }
    void end() {
        submitted=Clock::now();
        auto* c=gpu.c.Get();
        if(interval) {
            c->End(stamp[1].Get());
            c->End(interval.Get());
        }
        c->End(complete.Get());
        c->Flush();
        const auto limit=start+std::chrono::seconds(10);
        for(;;) {
            auto hr=c->GetData(complete.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if(hr==S_OK) break;
            expect(hr==S_FALSE && Clock::now()<limit,"Timing timeout");
            SwitchToThread();
        }
        auto stop=Clock::now();
        cpu=std::chrono::duration<double,std::milli>(submitted-start).count();
        elapsed=std::chrono::duration<double,std::milli>(stop-start).count();
        ms=-1;
        if(!interval) return;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d{};
        UINT64 a{},b{};
        if(c->GetData(interval.Get(),&d,sizeof(d),0)==S_OK && !d.Disjoint && d.Frequency &&
           c->GetData(stamp[0].Get(),&a,sizeof(a),0)==S_OK &&
           c->GetData(stamp[1].Get(),&b,sizeof(b),0)==S_OK && b>a)
            ms=1000.*double(b-a)/double(d.Frequency);
    }
};
good_render::Camera direction(float angle) {
    const float a=angle*pi/180.f;
    good_render::Camera c{};
    c.front[0]=std::sin(a);c.front[2]=std::cos(a);c.up[1]=1;
    c.aspect=clip.lens.tanX/clip.lens.tanY;c.fov=2*std::atan(clip.lens.tanY);
    return c;
}
struct Setup {
    const char* name;
    unsigned n,tiles;
    float heading;
    bool wall{},flipped{};
};
constexpr Setup scenes[]{
    {"side",96,16,83},
    {"far",96,16,163},
    {"visible",96,16,0},
    {"blocked",96,16,0,true},
    {"reverse",96,16,0,false,true},
    {"small",200,4,110},
    {"heavy",80,32,108},
    {"narrow",26,11,88},
    {"mixed",71,20,73},
    {"front",71,20,0},
    {"bulk",105,39,99},
    {"dense",64,60,0},
    {"leaves",80,32,62},
    {"spin",80,32,0},
    {"spinPatch",80,32,0},
    {"spinTurn",80,32,30},
    {"spinSide",80,32,65},
    {"spinOff",80,32,98},
    {"grouped",80,32,0},
    {"behind",71,20,158}
};
void load(Device& gpu,const Fixture& f,NativeStereo& scene,Setup set) {
    std::vector<Snapshot> batch;
    for(unsigned j=0;j<set.n;++j) {
        float z=10+float(j%12),x=((j*47)%100)*.019f-.94f,y=((j*59)%100)*.011f-.55f;
        auto draw=f.panel({x*z,y*z,z},.57f,.51f,j%2?red:green,set.tiles);
        draw.cull=D3D11_CULL_BACK;
        draw.frontCCW=set.flipped;
        if(!std::strcmp(set.name,"leaves")) draw.cull=D3D11_CULL_NONE;
        if(!std::strncmp(set.name,"spin",4)) draw.frontCCW=(j&1)!=0;
        if(!std::strcmp(set.name,"spinPatch")) draw.frontCCW=j==1;
        const bool grouped=!std::strcmp(set.name,"grouped");
        if(grouped || set.n==71 || set.n==26 || set.n==105 || set.n==64)
            for(size_t offset=0;offset<draw.indices.size();offset+=3) {
                const unsigned id=unsigned(offset/3);
                if(grouped ? id%256>=128 : (id*3719u)%17<8)
                    std::swap(draw.indices[offset],draw.indices[offset+1]);
            }
        batch.push_back(std::move(draw));
    }
    NativeStereo previous;
    init(gpu,previous,batch);
    auto wall=f.panel({0,0,3},set.wall?6.f:.38f,set.wall?6.f:.53f,blue,1);
    init(gpu,scene,{wall});
    // The small move makes a retained packet visible without a turn.
    auto old=direction(set.heading);
    old.position[2]=1.5f;
    expect(scene.rollAngles(previous,old,1000,direction(0),1100) && scene.rollingDraws()==batch.size(),
           "Need full retained workload");
    Eye camera;
    camera.left=-clip.lens.tanX;camera.right=clip.lens.tanX;
    camera.down=-clip.lens.tanY;camera.up=clip.lens.tanY;
    scene.drawReference(gpu.c.Get(),gpu.target.Get(),gpu.w,gpu.h,camera,nullptr);
    scene.keepPrimaryDepth(clip.lens);
}
void cost(bool hardware,unsigned limit,const char* only) {
    Device gpu(hardware,hardware?1821:268,hardware?1821:240);
    Fixture f;
    Timing timer(gpu,hardware);
    std::puts("name,iteration,variant,draws,measured,skipped,indices,saved,cpu,elapsed,gpu");
    bool matched=false;
    for(const auto& setup:scenes) {
        if(only && std::strcmp(only,setup.name)) continue;
        matched=true;
        NativeStereo path[2];
        for(auto& p:path) load(gpu,f,p,setup);
        path[0].ordinaryReplay=true;
        for(unsigned iteration=0;iteration<limit;++iteration) {
            for(unsigned turn=0;turn<2;++turn) {
                const auto mode=turn^(iteration&1);
                auto& p=path[mode];
                const float yaw=11.f*std::sin(iteration*.42f);
                auto l=view(yaw,0),r=view(yaw,1);
                if(hardware) Sleep(125);
                p.beginPair(1120+iteration*14);
                timer.begin();
                if(mode) p.measureHistory(gpu.c.Get());
                gpu.render(p,l);
                auto a=p.submission();
                gpu.render(p,r);
                timer.end();
                const auto& b=p.submission();
                std::printf("%s,%u,%u,%u,%u,%u,%llu,%llu,%.5f,%.5f,%.5f\n",
                    setup.name,iteration,mode,a.historyCandidates+b.historyCandidates,
                    a.historyMeasured+b.historyMeasured,a.outside+b.outside,
                    a.historyIndices+b.historyIndices,a.outsideIndices+b.outsideIndices,
                    timer.cpu,timer.elapsed,timer.ms);
            }
        }
        std::fflush(stdout);
        for(auto side:{0u,1u}) for(float yaw:{-8.f,2.f,93.f,175.f}) {
            if(hardware) Sleep(150);
            auto e=view(yaw,side);
            auto control=gpu.image(path[0],e);
            expect(control==gpu.image(path[1],e),"Cost comparison image changed");
        }
    }
    expect(matched,"Unknown scenario");
}

// Compare the actual color and reverse depth after both opaque and late draws.
// The short version covers both eyes and both constant-buffer layouts in CI.
void passCost(bool hardware,bool quick=false) {
    Device gpu(hardware,hardware?1821:268,hardware?1821:240);
    Fixture f;
    Timing timer(gpu,hardware);
    if(!quick) std::puts("name,iteration,variant,draws,bindings,textures,uploads,cpu,elapsed,gpu");
    for(unsigned pattern=0;pattern<4;++pattern) {
        const unsigned items=quick?83:pattern==3?1200:760;
        NativeStereo scene;
        std::vector<Snapshot> batch;
        for(unsigned j=0;j<items;++j) {
            const bool late=pattern==0 ? j+48>=items : pattern==1 ? (j%5==0) :
                            pattern==2 ? j%29==1 : j%2!=0;
            float x=(-.95f+(j%35)*.05f)*10,y=(-.6f+(j/35)*.035f)*10;
            auto draw=f.panel({x,y,late?9.f:10.f},.16f,.12f,late?green:blue,1);
            if(late) draw.overlay=OverlayBlend::Alpha;
            if(j%7==2) {
                draw.material=std::make_shared<Material>(*draw.material);
                auto& image=draw.material->textures[0];
                image=std::make_shared<TransientImage>(*image);
                image->pixels[1]=10;
                image->pixels[2]=20;
            }
            batch.push_back(std::move(draw));
        }
        init(gpu,scene,batch,!quick || pattern%2==1);
        auto eye=view(-2,0);
        auto draw=[&] {
            gpu.render(scene,eye);
            scene.draw(gpu.c.Get(),gpu.target.Get(),gpu.w,gpu.h,eye,false,true,false,false,nullptr,true);
        };
        Picture reference;
        const unsigned iterations=quick?2:hardware?32:16;
        for(unsigned n=0;n<iterations;++n) {
            if(quick) eye=view(-2,n&1);
            for(unsigned turn=0;turn<2;++turn) {
                unsigned mode=(turn+n)&1;
                scene.ordinaryReplay=!mode;
                if(hardware) Sleep(110);
                timer.begin();
                draw();
                timer.end();
                const auto& a=scene.submission();
                expect(a.draws==batch.size(),"Missing primary or overlay draw");
                if(mode && pattern==3) {
                    expect(a.bindingCalls<items*6 && a.transformUploads==2,"Full rebind across pass gaps");
                }
                if(quick || n==0 || n==4 || n+1==iterations) {
                    auto out=gpu.readPicture(scene);
                    expect(out.includes(blue) && out.includes(green),"Missing primary or overlay pixels");
                    if(!turn) reference=std::move(out);
                    else expect(out==reference,"Changed pass color or depth");
                }
                if(quick) continue;
                std::printf("%u,%u,%u,%u,%u,%u,%u,%.5f,%.5f,%.5f\n",
                        pattern,n,mode,a.draws,a.bindingCalls,a.textureSlots,a.transformUploads,
                        timer.cpu,timer.elapsed,timer.ms);
            }
        }
    }
}
