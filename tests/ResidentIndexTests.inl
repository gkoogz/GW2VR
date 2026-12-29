// Synthetic private D3D geometry. The first snapshot carries the original
// index bytes and a completed transfer ticket. Later snapshots borrow the
// published range in exactly the representation used by GeometryPages.
struct ResidentFixture {
    Scene seed;
    std::shared_ptr<StreamTicket> ticket=std::make_shared<StreamTicket>();
    ComPtr<ID3D11Buffer> page;
    void publish(Snapshot& s) const {
        s.borrowed.reset();
        s.streamedVB=ticket;
        s.reuseMesh=false;
        s.meshRange=std::make_shared<MeshRange>();
        s.meshRange->publish(s,page.Get(),ticket);
        expect(s.meshRange->ready.load(),"failed to publish verified test topology");
    }
    static void borrow(Snapshot& s) {
        s.borrowed=s.meshRange->topology;
        s.streamedVB.reset();
        s.reuseMesh=true;
        s.indices.clear();
    }
    explicit ResidentFixture(Device& eye,unsigned count=3) {
        if(count==3) {
            seed.draws[1].indices={0,1,2};
            seed.draws[2].indices={2,1,3};
        } else {
            const auto originals=seed.draws;
            seed.draws.clear();
            seed.mesh.parts.clear();
            for(unsigned i=0;i<count;++i) {
                auto& s=seed.draws.emplace_back(originals[i%3]);
                const auto vertices=s.vb;
                // Many distinct, valid topologies with identical bounds.
                uint32_t bits=i+1;
                for(unsigned j=1;j<12;++j) {
                    s.vb.insert(s.vb.end(),vertices.begin(),vertices.end());
                    bits=bits*1664525u+1013904223u;
                    for(UINT k:{0u,1u,2u,2u,1u,3u}) s.indices.push_back(4*j+((k+(bits>>30))&3));
                }
                seed.mesh.parts.push_back({i,ClipSource::perspective({1,1},1,.1f,100)});
            }
        }
        std::vector<uint8_t> bytes;
        for(auto& s:seed.draws) {
            s.vbOffset=UINT(bytes.size());
            s.vbBytes=UINT(s.vb.size());
            bytes.insert(bytes.end(),s.vb.begin(),s.vb.end());
            s.vb.clear();
        }
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth=ticket->bytes=UINT(bytes.size());
        desc.Usage=D3D11_USAGE_IMMUTABLE;desc.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        const D3D11_SUBRESOURCE_DATA initial{bytes.data(),0,0};
        check(eye.dev->CreateBuffer(&desc,&initial,&page),"resident vertex page");
        ticket->state=StreamTicket::done;
        for(auto& s:seed.draws) publish(s);
    }
    Scene current() const {
        auto scene=seed;
        for(auto& s:scene.draws) borrow(s);
        return scene;
    }
    NativeStereo::LightViews lights() const {
        NativeStereo::LightViews result;
        result.vb=page;result.ticket=ticket;
        return result;
    }
};
void residentSwitch(bool on) {
    expect(LiveSwitch::set("resident-indices",on),"missing resident index switch");
}
void residentShelfTrial(Device& eye,const ResidentFixture& f,Target& target) {
    auto scene=f.current();
    auto less=scene.mesh;
    less.parts.erase(less.parts.begin()+1);
    good_render::Camera camera{};
    camera.front[2]=camera.up[1]=1;camera.fov=1.570796327f;camera.aspect=1;
    size_t charge=0;
    std::array<Image,2> reference;
    for(bool enabled:{false,true}) {
        residentSwitch(enabled);
        NativeStereo old,next;
        old.keepStill=next.keepStill=true;
        scenery::Fringe before,after;
        before.motion.active=after.motion.active=true;
        before.motion.tags=after.motion.tags={11,12,13};
        after.motion.absent.push_back({12});
        old.init(eye.dev.Get(),scene.draws,scene.mesh,{},true,nullptr,{},nullptr,nullptr,std::move(before));
        old.handOffCache(next);
        next.init(eye.dev.Get(),scene.draws,less,{},true,nullptr,{},nullptr,nullptr,std::move(after));
        if(enabled) next.stillLimits.bytes=charge;
        expect(next.adoptStill(old,camera,1000,camera,1100,{},{}),"shelf adoption failed");
        const auto& shelf=next.stillScenery();
        expect(shelf.calls()==1 && shelf.shelves().size()==1,"one retained mesh exceeded the original allowance");
        const auto& kept=shelf.shelves()[0].draws.front();
        expect(!kept.indexPage && !kept.stillIndex && !kept.firstIndex,"shelf kept an entire index page");
        if(!enabled) charge=shelf.bytes();
        else expect(charge && charge==shelf.bytes() && next.residentIndices().hits==2,
                    "still-scene admission changed with resident indices");
        next.beginPair(1104);
        for(unsigned i=0;i<2;++i) {
            auto retained=target.render(next,i?.032f:-.032f);
            expect(std::count(retained.color.begin(),retained.color.end(),colors[1])>100,
                   "missing stationary mesh witness");
            if(!enabled) reference[i]=std::move(retained);
            else expect(reference[i].color==retained.color && reference[i].depth==retained.depth,
                        "wrong geometry after moving a page slice to a shelf");
        }
    }
}
void residentPressureTrial(Device& eye,const ResidentFixture& f) {
    // Drop every CPU owner while its old render can still be displayed.
    // Exhaust the page slots, exercise ordinary fallback, free just one.
    residentSwitch(true);
    std::vector<std::unique_ptr<NativeStereo>> live;
    SurfaceMesh mesh;
    mesh.parts.push_back(f.seed.mesh.parts[0]);
    for(unsigned i=0;i<ResidentIndices::maxPages+2;++i) {
        auto next=std::make_unique<NativeStereo>();
        if(!live.empty()) live.back()->handOffCache(*next);
        auto draw=f.seed.draws[0];
        f.publish(draw);
        ResidentFixture::borrow(draw);
        if(i==ResidentIndices::maxPages+1) live.front().reset();
        next->init(eye.dev.Get(),{draw},mesh);
        const auto& r=next->residentIndices();
        const bool full=i==ResidentIndices::maxPages;
        expect(next->count()==1 && r.eligible==1 && !r.hits && r.fallback==unsigned(full) &&
               r.uploads==unsigned(!full) && r.pages==std::min<size_t>(i+1,ResidentIndices::maxPages) &&
               r.retainedBytes==r.pages*24 && next->cachedBufferBytes()<=(64u<<20) && next->bufferCount()<=4096,
               "pinned page capacity, fallback or retirement failure");
        live.push_back(std::move(next));
    }
    // No room left in the shared byte allowance. A valid old offset in
    // the same packet remains reusable while a new range falls back.
    ResidentIndices store;
    ResidentIndices::Batch bindings;
    ResidentIndices::Report report;
    const auto input=f.current();
    store.prepare(eye.dev.Get(),input.draws,input.mesh,true,24,4096,bindings,report);
    expect(report.retainedBytes==24 && report.uploads==1,"index cache bypassed shared byte limit");
    ResidentIndices::Lease lease;
    ComPtr<ID3D11Buffer> gpu;
    UINT first{};
    expect(store.bind(bindings,0,input.draws[0],gpu,first,lease,report) && !first && lease &&
           !store.bind(bindings,1,input.draws[1],gpu,first,lease,report) && report.fallback==1,
           "mixed page and fallback binding failure");
}
void residentIndexCost(Device& eye,bool warp,bool stationary) {
    const unsigned count=warp?72:640;
    ResidentFixture f(eye,count);
    const auto scene=f.current();
    Target target(eye,32);
    NativeStereo render[2];
    std::array<std::vector<double>,2> builds,submits;
    unsigned binds[2]{},creates[2]{};
    Image reference;
    for(unsigned i=0;i<(warp?6u:22u);++i) for(unsigned pass=0;pass<2;++pass) {
        const unsigned test=pass^(i&1);
        auto& r=render[test];
        residentSwitch(test!=0);
        r.keepStill=true;
        scenery::Fringe fringe;
        if(stationary) {
            fringe.motion.active=true;
            for(unsigned j=0;j<count;++j) fringe.motion.tags.push_back(j+1);
        }
        const auto start=std::chrono::steady_clock::now();
        r.init(eye.dev.Get(),scene.draws,scene.mesh,{},true,nullptr,{},nullptr,nullptr,std::move(fringe));
        const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        expect(r.count()==count && !r.failed(),"incomplete repeated resident packet");
        if(!i) creates[test]=r.bufferCreates();
        if(i && test) expect(r.residentIndices().hits==count && !r.residentIndices().uploads,
                             "unexpected repeat page upload");
        auto out=target.render(r,(i&1)?.032f:-.032f);
        if(!pass) reference=std::move(out);
        else expect(out.color==reference.color && out.depth==reference.depth,"repeated page render mismatch");
        binds[test]=r.submission().indexBinds;
        if(i>=2) {builds[test].push_back(ms);submits[test].push_back(r.submission().cpuMs);}
    }
    expect(binds[0]>1 && binds[1]==1 && (stationary?creates[1]==creates[0]+1:creates[0]>creates[1]),
           "unexpected index creation or bind count");
    auto median=[](auto& times) {
        std::sort(times.begin(),times.end());
        return .5*(times[(times.size()-1)/2]+times[times.size()/2]);
    };
    std::printf("Resident %u %s draws | first build buffers %u -> %u | index binds %u -> %u | "
                "warm build median ms %.4f -> %.4f | submit median ms %.4f -> %.4f\n",
                count,stationary?"shelf-eligible":"ordinary",creates[0],creates[1],binds[0],binds[1],
                median(builds[0]),median(builds[1]),median(submits[0]),median(submits[1]));
}
void residentIndexTrial(Device& eye,bool warp) {
    const bool initial=switches::residentIndices.on();
    ResidentFixture f(eye);
    auto scene=f.current();
    Target target(eye,128);
    NativeStereo cold,warm,reference;
    cold.keepStill=warm.keepStill=reference.keepStill=true;
    residentSwitch(true);
    cold.init(eye.dev.Get(),f.seed.draws,f.seed.mesh,f.lights());
    const auto& first=cold.residentIndices();
    expect(cold.count()==3 && first.eligible==3 && first.packed==3 && !first.hits && !first.fallback &&
           first.uploads==1 && first.pages==1 && first.uploadBytes==48,"first packet did not batch indices");
    auto compare=[&](NativeStereo& candidate,const Scene& input,unsigned binds) {
        residentSwitch(false);
        reference.init(eye.dev.Get(),input.draws,input.mesh);
        residentSwitch(true);
        expect(reference.count()==candidate.count() && reference.primaryBytes()==candidate.primaryBytes(),
               "resident pages changed draw count or scene charge");
        for(float x:{-.032f,.032f}) {
            const auto before=target.render(reference,x);
            const auto after=target.render(candidate,x);
            expect(before.color==after.color && before.depth==after.depth,"resident index color or depth changed");
            expect(candidate.submission().indexBinds==binds,"incorrect resident index bind count");
        }
    };
    compare(cold,scene,1);
    expect(reference.submission().indexBinds==3,"control did not vary index buffers");
    const auto original=target.render(cold,.032f);
    cold.handOffCache(warm);
    scene.draws[0].cb=scene.draws[2].cb;
    std::swap(scene.mesh.parts[0],scene.mesh.parts[2]);
    warm.init(eye.dev.Get(),scene.draws,scene.mesh);
    expect(warm.residentIndices().hits==3 && !warm.residentIndices().uploads,"repeated indices uploaded again");
    compare(warm,scene,1);
    const auto fresh=target.render(warm,.032f);
    expect(fresh.color!=original.color && fresh.depth==original.depth,"stale uniforms on a resident mesh");
    auto& changed=scene.draws[1];
    changed.indices={2,1,3};
    f.publish(changed);
    ResidentFixture::borrow(changed);
    warm.init(eye.dev.Get(),scene.draws,scene.mesh);
    const auto& replacement=warm.residentIndices();
    expect(replacement.hits==2 && replacement.packed==1 && replacement.uploads==1 &&
           replacement.uploadBytes==12 && replacement.pages==2,"replacement was not isolated");
    compare(warm,scene,3);
    expect(target.render(warm,.032f).depth!=fresh.depth,"new topology failed to affect coverage");
    std::weak_ptr<const VerifiedIndices> retired=changed.borrowed;
    changed=f.seed.draws[1];
    ResidentFixture::borrow(changed);
    expect(retired.expired(),"resident table kept CPU topology alive");
    scene.mesh.parts.erase(scene.mesh.parts.begin()+1);
    warm.init(eye.dev.Get(),scene.draws,scene.mesh);
    expect(warm.count()==2 && warm.residentIndices().hits==2 && warm.residentIndices().pages==1,
           "dropped geometry or retired page survived");
    compare(warm,scene,1);
    const auto retained=target.render(cold,.032f);
    expect(retained.color==original.color && retained.depth==original.depth,"cache handoff mutated an old pair");
    // A different proof with the same byte count must not authorize
    // another range. Its neighbors must still submit unchanged.
    auto mismatched=f.current();
    mismatched.draws[1].borrowed=mismatched.draws[2].borrowed;
    warm.init(eye.dev.Get(),mismatched.draws,mismatched.mesh);
    expect(warm.failed()==1 && warm.count()==2 && warm.residentIndices().eligible==2,
           "wrong range identity authorized an index page");
    cold.init(eye.dev.Get(),{},{});
    for(unsigned i=0;i<=ResidentIndices::maxAge;++i) warm.init(eye.dev.Get(),{},{});
    expect(!warm.residentIndices().pages && !warm.residentIndices().retainedBytes,"idle pages did not expire");
    warm.init(eye.dev.Get(),scene.draws,scene.mesh);
    expect(warm.residentIndices().packed==2 && !warm.residentIndices().hits,"expired topology reused");
    residentSwitch(false);
    warm.init(eye.dev.Get(),scene.draws,scene.mesh);
    expect(!warm.residentIndices().pages && !warm.residentIndices().eligible,"disabled cache still active");
    residentShelfTrial(eye,f,target);
    residentPressureTrial(eye,f);
    for(bool stationary:{false,true}) residentIndexCost(eye,warp,stationary);
    residentSwitch(initial);
    std::printf("Resident index replay (%s) passed. Two eyes, fresh constants, replacement, removal and expiry.\n",
                warp?"WARP":"hardware");
}
