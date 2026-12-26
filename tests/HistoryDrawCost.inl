// Optional hardware experiment only. Run --history-cost with GW2 closed.
// Separate the cost of *visible* historical draws from the budget's
// admission rescue. Smaller cache ceilings do not directly buy frame time.
// Generated surfaces use the real submission path but a very cheap shader.
int historyCost(Device& device) {
    constexpr unsigned extent=1822,cells=24;
    Target target(device,extent);
    Scene scene;
    auto* gpu=device.dev.Get();
    auto* ctx=device.ctx.Get();
    const auto clip=scene.mesh.parts[0].source;
    auto tiles=[&](NativeStereo& renderer,unsigned nx,unsigned ny,bool history) {
        std::vector<Snapshot> packet;
        packet.reserve(nx*ny);
        SurfaceMesh surfaces;
        auto quad=scene.draws[history?1:0];
        quad.indices.clear();
        for(unsigned y=0;y<cells;++y) for(unsigned x=0;x<cells;++x) {
            const unsigned v=y*(cells+1)+x;
            for(unsigned index:{v,v+cells+1,v+1,v+1,v+cells+1,v+cells+2})
                quad.indices.push_back(index);
        }
        // Current scenery covers most of the eye. The missing strip on
        // the right comes from a view captured 1.25 m farther back.
        const float z=history?7.25f:6.f;
        const float x0=history?.2f:-.86f,w=history?.64f:1.06f;
        for(unsigned y=0;y<ny;++y) for(unsigned x=0;x<nx;++x) {
            std::vector<float> data;
            data.reserve(3*(cells+1)*(cells+1));
            for(unsigned j=0;j<=cells;++j) for(unsigned i=0;i<=cells;++i) {
                const float u=float(x*cells+i)/float(nx*cells);
                const float v=float(y*cells+j)/float(ny*cells);
                data.push_back(6.f*(x0+w*u));
                data.push_back(6.f*(-.8f+1.6f*v));
                data.push_back(z);
            }
            surfaces.parts.push_back({unsigned(packet.size()),clip});
            auto& draw=packet.emplace_back(quad);
            draw.vb.resize(data.size()*sizeof(float));
            std::memcpy(draw.vb.data(),data.data(),draw.vb.size());
        }
        renderer.init(gpu,packet,surfaces);
        expect(renderer.count()==packet.size(),"tile fixture failed to import");
    };
    good_render::Camera a{},b{};
    a.position[2]=-1.25f;
    a.front[2]=b.front[2]=a.up[1]=b.up[1]=1;
    constexpr unsigned counts[]{0,160,320};
    struct Run {
        NativeStereo frame;
        std::vector<double> gpuTime,recordTime;
        unsigned drawn{},covered[2]{};
    };
    auto runs=std::make_unique<Run[]>(3);
    for(unsigned t=0;t<3;++t) {
        auto& r=runs[t];
        tiles(r.frame,30,30,false);
        if(t) {
            NativeStereo earlier;
            tiles(earlier,counts[t]/16,16,true);
            expect(r.frame.rollAngles(earlier,a,1000,b,1060),"visible neighbours lost");
            r.frame.draw(ctx,target.view.Get(),extent,extent,Eye{},false,true,false,false);
            r.frame.keepPrimaryDepth(clip.lens);
        }
        for(unsigned e=0;e<2;++e) {
            auto image=target.render(r.frame,e?.032f:-.032f);
            r.covered[e]=unsigned(std::count(image.color.begin(),image.color.end(),colors[1]));
            expect(t?r.covered[e]>10000:r.covered[e]==0,"missing or unexpected test strip");
            if(t==2) expect(std::abs(int(r.covered[e])-int(runs[1].covered[e]))<1000,
                            "tile count changed coverage");
            r.drawn=r.frame.submission().draws;
            expect(r.drawn==900+counts[t],"unexpected clipping of test tiles");
        }
    }
    auto query=[&](D3D11_QUERY type) {
        ComPtr<ID3D11Query> q;
        const D3D11_QUERY_DESC desc{type,0};
        check(gpu->CreateQuery(&desc,&q),"timing query");
        return q;
    };
    auto clock=query(D3D11_QUERY_TIMESTAMP_DISJOINT);
    auto first=query(D3D11_QUERY_TIMESTAMP),last=query(D3D11_QUERY_TIMESTAMP);
    // Balance the order of the cases over all permutations. Collect a
    // timestamp bracket for the pair. Report CPU recording separately.
    constexpr unsigned order[]{0,1,2,1,2,0,2,0,1,2,1,0,0,2,1,1,0,2};
    for(unsigned round=0;round<9;++round) for(unsigned t:order) {
        auto& r=runs[t];
        ctx->Begin(clock.Get());
        ctx->End(first.Get());
        double cpu=0;
        for(float ipd:{-.032f,.032f}) {
            Eye eye;
            eye.position[0]=ipd;
            r.frame.draw(ctx,target.view.Get(),extent,extent,eye,false,true,false,true);
            cpu+=r.frame.submission().cpuMs;
        }
        ctx->End(last.Get());
        ctx->End(clock.Get());
        device.fence();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq{};
        UINT64 from=0,to=0;
        if(!round || ctx->GetData(clock.Get(),&freq,sizeof(freq),0)!=S_OK || freq.Disjoint || !freq.Frequency ||
           ctx->GetData(first.Get(),&from,sizeof(from),0)!=S_OK ||
           ctx->GetData(last.Get(),&to,sizeof(to),0)!=S_OK || to<=from) continue;
        r.gpuTime.push_back(1000.*double(to-from)/double(freq.Frequency));
        r.recordTime.push_back(cpu);
    }
    auto p=[](auto& v,size_t pct) {
        std::sort(v.begin(),v.end());
        return v[(v.size()-1)*pct/100];
    };
    for(unsigned t=0;t<3;++t) {
        auto& r=runs[t];
        expect(r.gpuTime.size()>=40,"not enough timing samples");
        std::printf("Generated %u square, %u live + %u retained per eye, pixels gained L/R %u/%u, %zu pairs. "
                    "Median/p95 GPU bracket %.3f/%.3f ms and CPU record %.3f/%.3f ms per pair.\n",
                    extent,r.drawn-counts[t],counts[t],r.covered[0],r.covered[1],r.gpuTime.size(),
                    p(r.gpuTime,50),p(r.gpuTime,95),p(r.recordTime,50),p(r.recordTime,95));
    }
    return 0;
}
