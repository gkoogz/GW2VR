// Independent of game assets. Keep an older draw alive while reusing
// scratch for a different camera packet. Exercise group equality through
// handoff, an index change, loss of sight and expiration.
void packingTrial(Device& eyes,Target& target) {
    std::vector<uint8_t> tmp,cb(16,23);
    {
        ConstantPage p(512,&tmp);ConstantRanges line{};
        expect(p.add(cb,line,0) && p.bytes()==256,"first scratch row");
        cb.front()=99;
        expect(p.add(cb,line,1) && p.bytes()==512,"second scratch row");
    }
    const size_t capacity=tmp.capacity();
    {
        ConstantPage p(256,&tmp);ConstantRanges line{};
        expect(capacity>=512 && !p.bytes() && !p.unique() && p.add(cb,line,0) && !line.first[0],
               "previous page survived scratch reuse");
        cb[3]=30;
        expect(!p.add(cb,line,1) && p.unique()==1 && p.bytes()==256,"scratch capacity bypassed byte limit");
    }
    expect(tmp.empty() && tmp.capacity()==capacity,"same scratch allocation not returned");
    auto set=[](bool indices,bool constants) {
        expect(LiveSwitch::set("keep-indices",indices) && LiveSwitch::set("reuse-constants",constants),
               "missing independent switches");
    };
    auto* dev=eyes.dev.Get();
    Scene scene;
    Scene changed=scene;
    changed.draws[1].indices={0,1,2,2,2,2};
    changed.draws[2].cb=scene.draws[0].cb;
    // All original indices are shared. Replace them in every call.
    for(auto& d:changed.draws) d.indices=changed.draws[1].indices;
    NativeStereo original,different;
    set(false,false);
    original.init(dev,scene.draws,scene.mesh);
    different.init(dev,changed.draws,changed.mesh);
    for(bool extend:{false,true}) for(bool recycle:{false,true}) {
        set(extend,recycle);
        auto current=std::make_unique<NativeStereo>();
        auto work=std::make_unique<NativeStereo>();
        current->init(dev,scene.draws,scene.mesh);
        const bool packed=current->packedRanges()!=0;
        auto next=[&](const Scene& capture) {
            current->handOffCache(*work);
            work->init(dev,capture.draws,capture.mesh);
            expect(work->bufferCount()<=4096 && work->cachedBufferBytes()<=(64ull<<20) &&
                   work->constantCapacity()<=ConstantPage::reuseLimit &&
                   (!packed || bool(work->constantCapacity())==switches::reuseConstants.on()),"cache capacity or switch");
            std::swap(current,work);
        };
        next(changed);
        for(float ipd:{-.032f,.032f}) for(bool bind:{false,true}) {
            const auto before=target.render(original,ipd,false,bind);
            const auto after=target.render(different,ipd,false,bind);
            const auto old=target.render(*work,ipd,false,bind);
            const auto fresh=target.render(*current,ipd,false,bind);
            expect(before.color!=after.color && before.depth!=after.depth,"missing changed geometry witness");
            expect(old.color==before.color && old.depth==before.depth &&
                   fresh.color==after.color && fresh.depth==after.depth,"scratch changed a packet in either eye");
        }
        for(int i=0;i<6;++i) next(changed);
        next(scene);
        const auto cold=current->bufferCreates();
        next(scene);
        const auto hot=current->bufferCreates();
        expect(cold==hot+unsigned(!extend),"index revisit did not follow its setting");
        // The material and all other streams remain in use.
        for(int i=0;i<97;++i) next(changed);
        next(scene);
        expect(current->bufferCreates()==hot+1,"inactive indices outlived the budget");
        set(false,false);
        next(scene);
        expect(!current->constantCapacity(),"scratch survived switch off");
    }
    std::puts("Packing passed: stereo, retained old owners, caps, both options independent, age and eviction.");
}
