    // Only generated inside a separate, explicitly hardware-only program.
    explicit Cost(UINT index) {
        ComPtr<IDXGIFactory1> factory;
        ComPtr<IDXGIAdapter1> gpu;
        DXGI_ADAPTER_DESC1 d{};
        check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"DXGI factory");
        check(factory->EnumAdapters1(index,&gpu),"Unknown adapter");
        check(gpu->GetDesc1(&d),"Adapter identity");
        require(!(d.Flags&(DXGI_ADAPTER_FLAG_SOFTWARE|DXGI_ADAPTER_FLAG_REMOTE)),"Nonlocal or software adapter");
        check(D3D11CreateDevice(gpu.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
                                &device,nullptr,&ctx),"Explicit hardware device");
        require(device->GetFeatureLevel()>=D3D_FEATURE_LEVEL_11_0,"Need SM5");
        std::printf("{\"adapter\":[%u,%u,%u,%llu,%u]}\n",index,d.VendorId,d.DeviceId,
                    static_cast<unsigned long long>(d.DedicatedVideoMemory),unsigned(device->GetFeatureLevel()));
        candidate.init(device.Get());
        D3D11_QUERY_DESC ev{D3D11_QUERY_EVENT};
        check(device->CreateQuery(&ev,&done),"Completion event");
    }
    template<class T> T obtain(ID3D11Query* q) {
        const auto stop=Clock::now()+std::chrono::seconds(2);
        T result{};
        for(;;) {
            auto hr=ctx->GetData(q,&result,sizeof(T),D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if(hr==S_OK)return result;
            require(hr==S_FALSE && Clock::now()<stop,"Unresolved query");
            SwitchToThread();
        }
    }
//@@
        if(suite=="paired" || suite=="split" || suite=="sham") {
            const bool split=suite=="split",sham=suite=="sham";
            if(sham)general->gateSet(programs[0][0].Get(),programs[0][1].Get());
            const auto layer=natural?LitStereo::Layer::OpaqueBeforeRefraction:LitStereo::Layer::Combined;
            const auto* source=scene.world.Get();
            const auto* rawDepth=scene.depth.Get();
            const auto initialTime=s.capturedMs;
            const bool observer=scene.observerLight;
            ComPtr<ID3D11Query> hz,ticks[9],stats;
            auto allocate=[&](D3D11_QUERY kind,ComPtr<ID3D11Query>& q) {
                D3D11_QUERY_DESC desc{kind};
                check(device->CreateQuery(&desc,&q),"Required query unavailable");
            };
            allocate(D3D11_QUERY_TIMESTAMP_DISJOINT,hz);
            for(unsigned k=0;k<(split?9u:5u);++k)allocate(D3D11_QUERY_TIMESTAMP,ticks[k]);
            allocate(D3D11_QUERY_PIPELINE_STATISTICS,stats);
            std::vector<uint32_t> priorColor,priorDepth;
            auto reset=[&] {
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
                ctx->CopyResource(rt.Get(),native.Get());
                ctx->CopyResource(z.Get(),nz.Get());
            };
            for(unsigned cached=0;cached<=(tail?1u:0u);++cached) {
                const unsigned rounds=cached?4u:8u;
                for(unsigned i=0;i<rounds+2;++i) {
                    if(!cached)++s.sequence;
                    // Within each block of four, the lead arm is B, S, S, B.
                    const unsigned lead=(i<2)?i:((i-2)^((i-2)>>1))&1u;
                    UINT flags[2]{};
                    for(unsigned order=0;order<2;++order) {
                        const unsigned arm=lead^order;
                        auto& light=arm?*general:candidate;
                        auto mark=[&](unsigned k){if(i)ctx->End(ticks[k].Get());};
                        auto witness=[&](bool cold) {
                            ctx->OMSetRenderTargets(0,nullptr,nullptr);
                            auto c=image(rt.Get()),depth=image(z.Get());
                            if(!order) {priorColor=c;priorDepth=depth;}
                            else {same(c,priorColor,"endpoint RGBA");same(depth,priorDepth,"endpoint D32");}
                            const auto count=cold?obtain<D3D11_QUERY_DATA_PIPELINE_STATISTICS>(stats.Get()).PSInvocations:0;
                            require(!cold || count,"Missing half draw invocations");
                            std::printf("{\"point\":%u,\"pose\":%u,\"cache\":%u,\"arm\":%u,\"ps\":%llu,"
                                        "\"color\":\"%016llx\",\"depth\":\"%016llx\"}\n",
                                        unsigned(!cold),id,cached,arm,count,pixelHash(c),pixelHash(depth));
                        };
                        ctx->ClearState();
                        reset();finish();
                        const auto begun=Clock::now();
                        if(i)ctx->Begin(hz.Get());
                        mark(0);
                        if(!cached)measure(light);
                        mark(1);
                        for(unsigned side=0;side<2;++side) {
                            if(side){reset();mark(3);}
                            light.gate={};
                            light.gateFirst=nullptr;
                            light.gateStats=(!cached && !i && !side)?stats.Get():nullptr;
                            light.gateBegin=(split && i && !cached)?ticks[5+side*2].Get():nullptr;
                            light.gateEnd=(split && i && !cached)?ticks[6+side*2].Get():nullptr;
                            light.selectCover(side,nullptr);
                            require(light.draw(ctx.Get(),target.Get(),w,h,eye,scene,in.Get(),true,false,true,false,true,
                                depthTarget.Get(),true,side,layer,{},{},directions.Get()),"Timed lighting");
                            mark(2+2*side);
                            light.gateBegin=light.gateEnd=light.gateStats=nullptr;
                            const auto& g=light.gate;
                            constexpr UINT mask=1u|4u|8u|16u|256u|512u|1024u|4096u|8192u;
                            constexpr UINT need=1u|4u|16u|256u|512u|1024u|8192u;
                            require(g.active && g.read && g.built==!cached && !g.guided && g.before==natural &&
                                    g.rest && !g.first && light.denseActive() &&
                                    (g.flags&mask)==(need|(natural?4096u:0u)),"Timed route changed");
                            if(!order)flags[side]=g.flags;
                            else require(flags[side]==g.flags,"Unequal dispatch flags");
                            if(!cached && !i && !side)witness(true);
                        }
                        if(i)ctx->End(hz.Get());
                        const auto issued=Clock::now();
                        finish();
                        require(scene.world.Get()==source && scene.depth.Get()==rawDepth &&
                                s.capturedMs==initialTime && scene.observerLight==observer,"Shared input changed");
                        if(!i)continue;
                        auto q=obtain<D3D11_QUERY_DATA_TIMESTAMP_DISJOINT>(hz.Get());
                        require(!q.Disjoint && q.Frequency,"Unreliable clock");
                        UINT64 t[9]{};
                        for(unsigned k=0;k<(split&&!cached?9u:5u);++k)t[k]=obtain<UINT64>(ticks[k].Get());
                        require(t[0]<=t[1] && (cached || t[0]<t[1]) && t[1]<t[2] && t[2]<=t[3] &&
                                t[3]<t[4],"Invalid timestamp order");
                        if(split && !cached)require(t[1]<=t[5] && t[5]<t[6] && t[6]<=t[2] &&
                            t[3]<=t[7] && t[7]<t[8] && t[8]<=t[4],"Invalid half timestamps");
                        if(i==rounds+1)witness(false);
                        if(i<2)continue;
                        const double us=std::chrono::duration<double,std::micro>(issued-begun).count();
                        std::printf("{\"pose\":%u,\"cache\":%u,\"iteration\":%u,\"order\":%u,\"arm\":%u,"
                           "\"width\":%u,\"height\":%u,\"flags\":[%u,%u],\"built\":%u,\"hz\":%llu,"
                           "\"ticks\":[%llu,%llu,%llu,%llu,%llu,%llu],\"issueUs\":%.3f,\"program\":\"%s\"}\n",
                           id,cached,i-2,order,arm,w,h,flags[0],flags[1],cached?0:2,q.Frequency,
                           t[1]-t[0],t[2]-t[1],t[3]-t[2],t[4]-t[3],t[6]-t[5],t[8]-t[7],us,
                           ids[sham?0:arm][natural].c_str());
                    }
                }
            }
            return;
        }
//@@
int main(int argc,char** argv) try {
    require(argc>=5 && argc<=6 && std::string(argv[1])=="--hardware","Use the guarded driver");
    const unsigned adapter=std::stoul(argv[2]);
    const std::string mode=argv[3];
    require(mode=="smoke" || mode=="matrix" || mode=="paired" || mode=="split" || mode=="sham","Unknown mode");
    const bool incident=std::getenv("GW2VR_COST_INCIDENT")!=nullptr;
    std::unique_ptr<Cost> app;
    for(int i=4;i<argc;++i) {
        const unsigned pose=std::stoul(argv[i]);
        require(pose<100,"Invalid pose");
        if(incident)app.reset();
        if(!app)app=std::make_unique<Cost>(adapter);
        app->run(pose,mode,incident || i+1==argc);
        std::fflush(stdout);
    }
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
