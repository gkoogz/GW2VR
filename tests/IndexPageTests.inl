// Included in the replay fixture for testing the real D3D path.
void compareIndexPage(Device& source,Device& eyes,Target& target,Scene scene) {
    auto* dev=eyes.dev.Get();
    auto& a=scene.draws;
    // Different lengths and different first triangles, in non-source order.
    // The same mesh appears twice. Comparing the two page paths to themselves
    // would miss a shifted first index.
    a[0].indices={0,1,2};
    a[1].indices={2,1,3};
    a[2].indices={0,1,2,2,1,3};
    auto& parts=scene.mesh.parts;
    std::swap(parts[0],parts[2]);
    parts.push_back(parts.front());
    IndexPage page;
    ComPtr<ID3D11Buffer> buffer;
    UINT pos=0;
    expect(page.build(dev,a,scene.mesh) && page.bytes()==48 && page.rows()==3 &&
        page.lookup(2,buffer,pos) && pos==0 && page.lookup(1,buffer,pos) && pos==6 &&
        page.lookup(0,buffer,pos) && pos==9 && !page.lookup(3,buffer,pos),"index offsets or duplicate charging");
    D3D11_BUFFER_DESC desc{};
    buffer->GetDesc(&desc);
    expect(desc.Usage==D3D11_USAGE_IMMUTABLE && desc.ByteWidth==page.bytes() &&
           desc.BindFlags==D3D11_BIND_INDEX_BUFFER,"private index page description");
    IndexPage::Previous saved;
    expect(page.build(dev,a,scene.mesh,&saved) && !page.reused(),"phantom page hit");
    auto initial=saved.buffer;
    expect(page.build(dev,a,scene.mesh,&saved) && page.reused() && initial==saved.buffer,
           "identical ordered indices missed");
    a[0].indices[1]=2;
    expect(page.build(dev,a,scene.mesh,&saved) && !page.reused() && initial!=saved.buffer,
           "changed middle index reused");
    a[0].indices[1]=1;
    expect(page.build(dev,a,scene.mesh,&saved) && !page.reused(),"restored indices reused");
    expect(page.build(source.dev.Get(),a,scene.mesh,&saved) && !page.reused(),
           "foreign device index buffer accepted");
    expect(!page.build(nullptr,a,scene.mesh,&saved) && !saved.buffer &&
           !saved.data,"invalid setup retained previous owner");
    auto bad=a;
    bad[2].instances.resize(48);
    expect(page.build(dev,bad,scene.mesh) && !page.lookup(2,buffer,pos) &&
           page.rows()==2,"lost canonical index identity");
    bad[1].indices.resize(IndexPage::maxRow/4+2);
    expect(!page.build(dev,bad,scene.mesh) && !page.lookup(0,buffer,pos) &&
        !page.bytes() && !page.rows(),"single remaining row retained a stale page");
    bad=a;
    bad[1].indices.push_back(2);
    expect(page.build(dev,bad,scene.mesh) && !page.lookup(1,buffer,pos) &&
           page.lookup(0,buffer,pos) && pos==6,"partial triangle alias");
    expect(!page.build(nullptr,a,scene.mesh) && !page.lookup(1,buffer,pos),"stale buffer on failed creation");
    // At the capacity boundary still use the ordinary path for every spill.
    auto many=scene;
    many.draws.resize(35,many.draws[0]);
    many.mesh.parts.clear();
    for(unsigned i=0;i<many.draws.size();++i) {
        many.draws[i].indices.resize(IndexPage::maxRow/4-1);
        many.mesh.parts.push_back({i,parts.front().source});
    }
    expect(page.build(dev,many.draws,many.mesh) && page.rows()==32 &&
           page.bytes()==(IndexPage::maxRow-4)*32 && !page.lookup(32,buffer,pos),
           "index page over capacity");
    // In both versions compare complete colors and depth, including reuse
    // and an unrelated second packet while the earlier one remains live.
    const auto prior=switches::indexPages.on();
    NativeStereo control,candidate,later;
    LiveSwitch::set("index-pages",false);
    control.init(dev,a,scene.mesh);
    LiveSwitch::set("index-pages",true);
    candidate.init(dev,a,scene.mesh);
    candidate.handOffCache(later);
    later.init(dev,a,scene.mesh);
    expect(later.indicesReused(),"page lost during builder swap");
    std::swap(a[0].indices,a[1].indices);
    later.init(dev,a,scene.mesh);
    expect(!later.indicesReused(),"wrong page after changing row offsets");
    expect(!control.indexRows() && candidate.indexRows()==3 && candidate.indexBytes()==48 &&
           !candidate.failed() && !control.failed() && candidate.count()==4 &&
           candidate.count()==control.count(),"did not execute both index paths");
    for(float offset:{-.032f,.032f}) for(bool reuse:{false,true}) {
        const auto from=target.render(control,offset,false,reuse);
        const auto next=target.render(later,offset,false,reuse);
        const auto to=target.render(candidate,offset,false,reuse);
        expect(from.color!=next.color && from.depth!=next.depth,"fixture cannot detect wrong indices");
        expect(from.color==to.color && from.depth==to.depth,"changed a pixel or depth while batching");
    }
    std::swap(a[0].indices,a[1].indices);
    a[1].indices[2]=1000;
    candidate.init(dev,a,scene.mesh);
    LiveSwitch::set("index-pages",false);
    control.init(dev,a,scene.mesh);
    expect(candidate.count()==3 && candidate.failed()==1 && candidate.failed()==control.failed(),
           "index page bypassed vertex limits");
    for(float offset:{-.032f,.032f}) {
        auto from=target.render(control,offset),to=target.render(candidate,offset);
        expect(from.color==to.color && from.depth==to.depth,"invalid row spoiled another draw");
    }
    LiveSwitch::set("index-pages",prior);
    std::puts("Index pages: distinct offsets, duplicate, spill, malformed, both eyes color/depth equal.");
}

void indexCost(Device& eyes,const Scene& src) {
    constexpr unsigned count=768;
    const auto prior=switches::indexPages.on();
    for(unsigned replace:{0u,5u,1u}) {
        Scene scene;
        auto& a=scene.draws;
        auto& parts=scene.mesh.parts;
        a.clear();parts.clear();
        for(unsigned i=0;i<count;++i) {
            a.push_back(src.draws[i%3]);
            parts.push_back({i,src.mesh.parts[0].source});
            auto& row=a.back().indices;
            row.resize(3*(96+i%240));
            for(unsigned j=0;j<row.size();++j) row[j]=(i+j)%4;
            for(unsigned j=0;j<6;++j) row[row.size()-j-1]=(i>>(j*2))&3;
        }
        NativeStereo original,packed;
        double cost[2]{},wall[2]{},created[2]{},hits[2]{};
        for(unsigned step=0;step<28;++step) {
            if(replace) for(unsigned i=step%replace;i<count;i+=replace)
                a[i].indices[2]=(a[i].indices[2]+1)&3;
            for(unsigned t=0;t<2;++t) {
                unsigned mode=t^(step&1u);
                LiveSwitch::set("index-pages",mode!=0);
                auto& eye=mode ? packed : original;
                auto now=std::chrono::steady_clock::now();
                eye.init(eyes.dev.Get(),a,scene.mesh);
                const auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-now).count();
                expect(eye.count()==count && !eye.failed() && eye.indexRows()==(mode?count:0),
                       "index benchmark did not execute");
                if(step<4) continue;
                wall[mode]+=elapsed/24;
                cost[mode]+=eye.bufferMs()/24;
                created[mode]+=eye.bufferCreates()/24.;
                hits[mode]+=eye.bufferHits()/24.;
            }
        }
        std::printf("Change %u%%, page %zu KiB. Builder %.3f -> %.3f ms, buffers %.3f -> %.3f ms, "
                    "creates %.1f -> %.1f, hits %.1f -> %.1f\n",replace?100/replace:0,
                    packed.indexBytes()/1024,wall[0],wall[1],cost[0],cost[1],created[0],created[1],hits[0],hits[1]);
    }
    LiveSwitch::set("index-pages",prior);
}
