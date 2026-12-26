// Optional rig study. No game input. Reuse one stationary sight take's
// camera, stereo transforms, scene rhythm and primary KiB. The opaque
// geometry is generated so every missing or extra pixel can be counted.
// Never interpret these numbers as the game's missing area or frame time.
struct TourPose {
    uint64_t time{},scene{};
    good_render::Camera camera{};
    WalkAvatar avatar{};
    Eye eyes[2]{};
    unsigned charge{};
};

std::vector<TourPose> readTour(std::istream& stream) {
    std::vector<TourPose> rows;
    std::array<double,104> m{};
    double previous=-1;
    while(stream >> std::ws && stream.peek()!=EOF) {
        for(double& x:m) expect(bool(stream>>x) && std::isfinite(x) && std::abs(x)<1.e13,"invalid sight entry");
        expect(m[103]==3 && m[5]==1 && m[1]>previous && m[1]>=0 && m[2]>=1 &&
               m[52]>256 && m[52]<=512*1024 && rows.size()<2400,"need a 512 MiB format 3 sight recording");
        previous=m[1];
        expect(rows.empty() || m[2]>=double(rows.back().scene),"scene restart");
        if(!rows.empty() && m[2]==double(rows.back().scene)) continue;
        auto& p=rows.emplace_back();
        p.time=uint64_t(m[1]+.5);
        p.scene=uint64_t(m[2]);
        p.charge=unsigned(m[52])*1024;
        auto& c=p.camera;
        c.fov=float(m[43]);c.aspect=float(m[44]);
        expect(c.fov>0 && c.fov<3 && c.aspect>0 && c.aspect<6,"invalid game lens");
        for(int i=0;i<3;++i) {
            c.position[i]=float(m[34+i]);
            c.front[i]=float(m[37+i]);
            c.up[i]=float(m[40+i]);
            p.avatar.position[i]=float(m[45+i]);
            expect(std::abs(p.avatar.position[i]-rows.front().avatar.position[i])<.02f,"expected stationary turn");
        }
        p.avatar.valid=true;
        CameraDelta identity{};
        expect(relativeCamera(c,c,identity),"invalid camera");
        for(int e=0;e<2;++e) {
            auto& eye=p.eyes[e];
            const auto* q=&m[12+11*e];
            float len=0;
            for(int k=0;k<4;++k) {
                eye.orientation[k]=float(q[k]);
                len+=eye.orientation[k]*eye.orientation[k];
            }
            for(int k=0;k<3;++k) eye.position[k]=float(q[4+k]);
            eye.left=float(q[7]);eye.right=float(q[8]);eye.down=float(q[9]);eye.up=float(q[10]);
            expect(std::abs(len-1)<.001f && eye.left<0 && eye.right>0 && eye.down<0 && eye.up>0 &&
                   eye.left>-8 && eye.right<8 && eye.down>-8 && eye.up<8,"invalid eye pose");
        }
    }
    expect(rows.size()>=5,"insufficient fresh scenes");
    return rows;
}

// A wall of vertical panels around the avatar. Transform static world
// corners into game camera space. The reference always has all panels.
// The test scene gets only the panels inside the source camera's horizontal
// aperture. Deliberately avoid any per-map data, actor history or effects.
struct TourRoom {
    static constexpr unsigned panels=72;
    std::vector<Snapshot> draws;
    SurfaceMesh whole,front;
    TourRoom(Device& device,const Scene& assets,const TourPose& p) {
        const auto& c=p.camera;
        float right[3];
        for(int i=0;i<3;++i) right[i]=c.up[(i+1)%3]*c.front[(i+2)%3]-c.up[(i+2)%3]*c.front[(i+1)%3];
        const float horizontal=c.aspect*std::tan(.5f*c.fov);
        std::array<float,panels*12> verts{};
        const auto clip=assets.mesh.parts[0].source;
        for(unsigned i=0;i<panels;++i) {
            bool in=false;
            for(unsigned j=0;j<4;++j) {
                const float angle=float((i+j/2)%panels)*6.28318530718f/panels;
                const float delta[]{p.avatar.position[0]+42.f*std::sin(angle)-c.position[0],
                                    p.avatar.position[1]+(j%2?21.f:-14.f)-c.position[1],
                                    p.avatar.position[2]+42.f*std::cos(angle)-c.position[2]};
                auto dot=[&](const float* axis){return delta[0]*axis[0]+delta[1]*axis[1]+delta[2]*axis[2];};
                auto* xyz=&verts[i*12+j*3];
                xyz[0]=dot(right);xyz[1]=dot(c.up);xyz[2]=dot(c.front);
                if(xyz[2]>0 && std::abs(xyz[0])<=horizontal*xyz[2]) in=true;
            }
            whole.parts.push_back({i,clip});
            if(in) front.parts.push_back({i,clip});
        }
        expect(!front.parts.empty() && front.parts.size()<panels,"unusable source aperture");
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=sizeof(verts);b.BindFlags=D3D11_BIND_VERTEX_BUFFER;b.Usage=D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA input{verts.data(),0,0};
        ComPtr<ID3D11Buffer> page;
        check(device.dev->CreateBuffer(&b,&input,&page),"tour vertex page");
        for(unsigned i=0;i<panels;++i) {
            auto& d=draws.emplace_back(assets.draws[i%3]);
            auto& range=d.meshRange=std::make_shared<MeshRange>();
            range->offset=d.vbOffset=i*12*sizeof(float);
            range->bytes=d.vbBytes=12*sizeof(float);
            // Only accounting sees the recorded charge. Every vertex
            // read lies inside the small real D3D11 allocation above.
            // No sharing between cameras. Charge the entire former front.
            range->pageBytes=p.charge;
            range->vertex=page;
            range->ready=true;
            d.reuseMesh=true;d.vb.clear();
        }
    }
};

int historyTour(Device& device,const char* path) {
    std::ifstream file(path);
    expect(file.good(),"open sight file");
    const auto poses=readTour(file);
    struct Lane {
        std::unique_ptr<NativeStereo> current=std::make_unique<NativeStereo>();
        std::unique_ptr<NativeStereo> prior=std::make_unique<NativeStereo>();
        uint64_t missing[2]{},painted[2]{},wrong[2]{},all[2]{},slots{},memory{},extra{};
        unsigned peak{};
    };
    constexpr unsigned limit[]{0,512,768,1024};
    std::array<Lane,4> trials;
    Scene assets;
    Target target(device,160);
    auto* ctx=device.ctx.Get();
    const TourPose* prev=nullptr;
    for(const auto& p:poses) {
        const TourRoom room(device,assets,p);
        std::array<std::vector<UINT>,2> expected;
        for(int l=0;l<4;++l) {
            auto& run=trials[l];
            auto& s=*run.current;
            s.init(device.dev.Get(),room.draws,l?room.front:room.whole);
            expect(s.primaryBytes()>=p.charge && s.primaryBytes()<p.charge+(1u<<20),"charge did not follow sight");
            if(prev && l) {
                const Eye &a=p.eyes[0], &b=p.eyes[1];
                const auto optics=StereoFraming::from(std::atan(a.down),std::atan(a.up),std::atan(b.down),std::atan(b.up),
                                                       std::atan(a.left),std::atan(b.right));
                s.rollAngles(*run.prior,prev->camera,prev->time,p.camera,p.time,prev->avatar,p.avatar,optics,false,limit[l]);
                auto h=s.historyAccounting();
                run.memory+=h.memory;run.extra+=h.extended;run.slots+=h.slots;
                run.peak=std::max(h.peak,run.peak);
                expect(!s.rollingBytes() || NativeStereo::fitsRolling(s.primaryBytes(),s.rollingBytes(),limit[l]),
                       "history above chosen limit");
            }
            s.beginPair(p.time);
            for(int e=0;e<2;++e) {
                s.draw(ctx,target.view.Get(),target.extent,target.extent,p.eyes[e],false,true,false,true);
                auto col=target.read(target.output.Get(),DXGI_FORMAT_R8G8B8A8_UNORM);
                if(!l) {expected[e]=std::move(col);continue;}
                for(size_t j=0;j<col.size();++j) {
                    const auto a=expected[e][j],b=col[j];
                    auto wall=[](UINT value){return value==colors[0] || value==colors[1] || value==colors[2];};
                    run.all[e]+=wall(a);
                    run.missing[e]+=wall(a) && !wall(b);
                    run.painted[e]+=!wall(a) && wall(b);
                    run.wrong[e]+=wall(a) && wall(b) && a!=b;
                }
            }
            run.prior.swap(run.current);
        }
        prev=&p;
    }
    std::printf("Generated wall, %zu observed scene changes, full primary charges. Rates are %% of the reference wall.\n",poses.size()-1);
    for(int l=1;l<4;++l) {
        auto& r=trials[l];
        std::printf("%u MiB: peak %u, extended %llu, slot skips %llu, memory skips %llu.",limit[l],r.peak,
                    r.extra,r.slots,r.memory);
        for(int e=0;e<2;++e) {
            expect(r.all[e]>poses.size()*1000,"no reference wall");
            const double factor=100./double(r.all[e]);
            std::printf(" %c missing %.3f extra %.4f wrong %.4f.",e?'R':'L',r.missing[e]*factor,r.painted[e]*factor,r.wrong[e]*factor);
        }
        std::puts("");
    }
    return 0;
}
