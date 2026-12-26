// Vary the charged scene footprint without allocating a gigabyte of unique
// GPU memory. Repeated, degenerate draws share one small immutable buffer,
// just as in the manual-to-walking pressure test. Never time the padding.
// Green is visible only from the previous packet. Require every pixel of
// both eyes to match the unconstrained result or the fresh-only control.
void sceneryBudgetTrial(Device& eyes,Target& target) {
    using M=scenery::SceneryBudget;
    auto camera=[](float z) {
        good_render::Camera c{};
        c.up[1]=c.front[2]=1;c.position[2]=z;
        return c;
    };
    constexpr size_t chunk=4*M::unit;
    Scene scene;
    scene.draws[0].vb.resize(chunk);
    scene.draws[0].indices={0,0,0};
    auto fill=[&](NativeStereo& renderer,unsigned index,unsigned charge) {
        SurfaceMesh mesh;
        mesh.parts.assign(charge/4,scene.mesh.parts[0]);
        mesh.parts.push_back(scene.mesh.parts[index]);
        renderer.init(eyes.dev.Get(),scene.draws,mesh);
        expect(renderer.primaryBytes()>=charge*M::unit && renderer.primaryBytes()<(charge+1)*M::unit,
               "pressure fixture changed size");
    };
    auto advance=[&](NativeStereo& next,NativeStereo& old,float start,float end,
                     unsigned limit,uint64_t from=1000,uint64_t to=1100) {
        return next.rollAngles(old,camera(start),from,camera(end),to,{},{},{},false,limit);
    };
    auto show=[&](NativeStereo& renderer) {
        return std::array<Image,2>{target.render(renderer,-.032f),target.render(renderer,.032f)};
    };
    NativeStereo control,base,origin;
    fill(control,2,0);fill(base,2,0);fill(origin,1,0);
    expect(advance(base,origin,0,1.25f,512),"tiny comparison rejected");
    const auto fresh=show(control),both=show(base);
    for(unsigned e=0;e<2;++e) {
        expect(std::count(both[e].color.begin(),both[e].color.end(),colors[1])>100 &&
               std::count(fresh[e].color.begin(),fresh[e].color.end(),colors[1])==0 &&
               both[e].depth!=fresh[e].depth,"no stereo witness");
    }
    expect(both[0].depth!=both[1].depth,"missing parallax");
    for(unsigned total:{440u,600u,860u,1040u}) {
        NativeStereo old,next;
        for(unsigned cap:{512u,768u,1024u}) {
            const unsigned prior=total/8*4;
            fill(old,1,prior);
            fill(next,2,total-prior);
            const auto before=old.count();
            const bool keep=advance(next,old,0,1.25f,cap);
            const auto h=next.historyAccounting();
            expect(keep==(cap>total) && h.scenes==1 && h.low==cap && h.high==cap &&
                   h.extended==unsigned(keep && total>512) &&
                   h.memory==unsigned(!keep) && !h.slots && !h.records,"wrong retained packet");
            expect(keep?old.count()==0:old.count()==before,"rejected source mutated");
            expect(keep ? NativeStereo::fitsRolling(next.primaryBytes(),next.rollingBytes(),cap)
                        : !next.rollingBytes(),"capacity exceeded");
            const auto frame=show(next);
            const auto& expected=keep?both:fresh;
            for(unsigned e=0;e<2;++e)
                expect(frame[e].color==expected[e].color && frame[e].depth==expected[e].depth,
                       "stereo pixels changed for same accepted geometry");
            std::printf("History %u MiB requested, %u MiB limit, retained %u, refused %u, both eyes verified.\n",
                        total,cap,unsigned(keep),h.memory);
            if(!keep) continue;
            if(total>512) {
                // The next packet can have a smaller cap. The old picture
                // remains a valid immutable view whichever decision wins.
                NativeStereo smaller;
                fill(smaller,2,total-prior);
                advance(smaller,next,1.25f,1.25f,512,1100,1200);
                expect(!smaller.rollingBytes() && smaller.historyAccounting().memory>0,
                       "shrinking limit did not evict unaffordable views");
                const auto after=show(smaller);
                for(unsigned e=0;e<2;++e)
                    expect(after[e].color==fresh[e].color && after[e].depth==fresh[e].depth,
                           "stale pixels after capacity shrink");
            } else {
                NativeStereo expiry;
                fill(expiry,2,0);
                expect(!advance(expiry,next,1.25f,1.25f,cap,1100,14000) && !expiry.rollingBytes(),
                       "large allowance bypassed history expiry");
            }
        }
    }
}
