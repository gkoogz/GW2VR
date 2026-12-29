// Included by the eye warp fixture inside its local namespace.
vr::LensBands makeLens(unsigned index) {
    struct Point { float x,y; };
    constexpr unsigned n=96;
    const float center=index?.038f:-.038f;
    Point points[n+1]{{center,0.f}};
    unsigned triangles[n*3]{};
    for(unsigned j=0;j<n;++j) {
        const float angle=float(j)*6.283185307f/n;
        points[j+1]={center+.975f*std::cos(angle),.967f*std::sin(angle)};
        triangles[j*3+1]=j+1;triangles[j*3+2]=(j+1)%n+1;
    }
    return vr::LensBands::project(points,n+1,triangles,n*3,-1.f,1.f,-1.f,1.f);
}
void verifyShapes() {
    vr::WarpCover::Shape shape;
    for(unsigned i=0;i<2;++i) {
        const auto lens=makeLens(i);
        if(!lens.active())throw std::runtime_error("fixture without hidden corners");
        for(unsigned height:{64u,79u,127u,256u,345u,1080u,1821u,2160u,3024u,4096u}) {
            for(unsigned width:{128u,321u,1821u,1920u,3840u}) {
                if(!vr::WarpCover::shape(&lens,width,height,shape))throw std::runtime_error("no bands");
                for(unsigned y=0;y<height;++y) {
                    const auto& s=lens.rows[((2*y+1)*vr::LensBands::count)/(2*height)];
                    if(s.l==s.r)continue;
                    const float v=1.f-float(2*y+1)/height;
                    unsigned supported=0;
                    for(unsigned j=0;j<shape.rows;++j) {
                        const auto& r=shape.clips[j];
                        if(r.t>=v && r.b<v && r.l<=2.f*s.l-1 && r.r>=2.f*s.r-1)++supported;
                    }
                    if(supported!=1)throw std::runtime_error("missing or overlapping band");
                }
            }
        }
        auto reject=[&](const vr::LensBands* l) {
            if(vr::WarpCover::shape(l,1920,1080,shape))throw std::runtime_error("invalid mask accepted");
        };
        reject(nullptr);
        vr::LensBands empty;reject(&empty);
        auto bad=lens;bad.rows[4].l=-1;reject(&bad);
        bad=lens;bad.rows[3].t=.9f;reject(&bad);
        bad=lens;bad.rows[30].r=.25f;reject(&bad);
        bad=lens;bad.rows[22].r=.25f;reject(&bad);
        bad=lens;bad.fraction=1;reject(&bad);
    }
}

int coverTest(bool software,bool timing) {
    verifyShapes();
    side=software?353:1821;
    Bench b(software?D3D_DRIVER_TYPE_WARP:D3D_DRIVER_TYPE_HARDWARE);
    if(!software && !vr::test::hardware(b.d.Get()))throw std::runtime_error("hardware required");
    vr::WarpCover mask;
    if(!mask.initialize(b.d.Get()))throw std::runtime_error("band program failed");
    vr::LensBands eyes[]{makeLens(0),makeLens(1)};
    const auto from=eye(3,-4,2,.02f,.01f,-.03f);
    b.render(from,b.color,b.depth,true,true);
    if(!b.warp.store(b.c.Get(),b.depth.view.Get(),{side,side},b.kept.target.Get(),b.nearest.target.Get()))
        throw std::runtime_error("source depth");
    const auto solid=b.image(side,side,DXGI_FORMAT_R16_FLOAT);
    constexpr float wet[]{.005f,0,0,0};
    b.c->ClearRenderTargetView(solid.target.Get(),wet);
    unsigned long long same=0,outside=0;
    unsigned w=side,h=side;
    auto output=b.output,z=b.moved;
    const auto draw=[&](unsigned i,unsigned scene,bool clipped,bool name) {
        auto to=scene==0?from:scene==1?eye(7,-3,3,.055f,.02f,-.016f):eye(12,-10,6,-.36f,.10f,-.022f);
        if(i) {to.left-=.06f;to.right-=.06f;}
        const auto& lens=eyes[i];
        auto band=mask.prepare(b.c.Get(),i,clipped?&lens:nullptr,w,h);
        if(bool(band)!=clipped)throw std::runtime_error("wrong coverage path");
        b.warp.displayTrial=band;
        if(!b.warp.draw(b.c.Get(),output.target.Get(),w,h,to,
                {b.color.view.Get(),b.kept.view.Get(),b.nearest.view.Get(),{side,side},from,
                 scene?solid.view.Get():nullptr,scene==2},name ? z.target.Get():nullptr))
            throw std::runtime_error("warp coverage");
    };
    for(unsigned turn=0;turn<8;++turn) {
        const unsigned i=turn&1;
        const bool names=turn!=5;
        if(turn==4) {
            w-=50;h-=21;
            output=b.image(w,h,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
            z=b.image(w,h,DXGI_FORMAT_R32_FLOAT);
        }
        if(turn==6) std::swap(eyes[0],eyes[1]); // live mask invalidation
        draw(i,turn%3,false,names);
        auto before=b.read(output),z0=b.read(z);
        draw(i,turn%3,true,names);
        auto after=b.read(output),z1=b.read(z);

        for(unsigned y=0;y<h;++y) {
            const auto& r=eyes[i].rows[((2*y+1)*vr::LensBands::count)/(2*h)];
            const int lo=std::max(0,int(std::floor(r.l*w))-1), hi=std::min(int(w),int(std::ceil(r.r*w))+1);
            for(unsigned x=0;x<w;++x) {
                auto offset=(y*w+x)*4;
                if(r.l<r.r && int(x)>=lo && int(x)<hi) {
                    if(std::memcmp(before.data()+offset,after.data()+offset,4) ||
                       (names && std::memcmp(z0.data()+offset,z1.data()+offset,4)))
                        throw std::runtime_error("visible color or label depth differs");
                    ++same;
                } else {
                    constexpr unsigned black=0xff000000;constexpr float empty=-1;
                    if(std::memcmp(&black,after.data()+offset,4) ||
                       (names && std::memcmp(&empty,z1.data()+offset,4)))
                        throw std::runtime_error("stale hidden pixel");
                    ++outside;
                }
            }
        }
    }
    if(!same || !outside)throw std::runtime_error("coverage test did not exercise both paths");
    std::printf("Lens: %llu visible samples matched, %llu hidden cleared.\n",same,outside);
    if(!timing)return 0;
    output=b.output;z=b.moved;w=h=side;
    const auto query=[&](D3D11_QUERY type) {
        D3D11_QUERY_DESC desc{type,0};
        ComPtr<ID3D11Query> q;
        if(FAILED(b.d->CreateQuery(&desc,&q)))throw std::runtime_error("GPU query creation");
        return q;
    };
    constexpr unsigned n=64;
    const auto timer=query(D3D11_QUERY_TIMESTAMP_DISJOINT);
    ComPtr<ID3D11Query> stamp[n+1];
    for(auto& s:stamp)s=query(D3D11_QUERY_TIMESTAMP);
    constexpr unsigned order[]{0,1,1,0,1,0,0,1};
    for(unsigned scene=0;scene<3;++scene) {
        for(auto pass:order)for(unsigned i=0;i<2;++i)draw(i,scene,pass!=0,true);
        b.c->Begin(timer.Get());
        b.c->End(stamp[0].Get());
        for(unsigned j=0;j<n;++j) {
            for(unsigned i=0;i<2;++i)draw(i,scene,order[j%8]!=0,true);
            b.c->End(stamp[j+1].Get());
        }
        b.c->End(timer.Get());b.c->Flush();
        const auto deadline=GetTickCount64()+6000;
        const auto get=[&](ID3D11Query* q,auto& v) {
            HRESULT hr{};
            while((hr=b.c->GetData(q,&v,sizeof(v),D3D11_ASYNC_GETDATA_DONOTFLUSH))==S_FALSE) {
                if(GetTickCount64()>=deadline)throw std::runtime_error("GPU query timeout");
                Sleep(1);
            }
            if(hr!=S_OK)throw std::runtime_error("GPU query read");
        };

        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq{};
        get(timer.Get(),freq);
        if(freq.Disjoint || !freq.Frequency)throw std::runtime_error("disjoint samples");
        std::vector<double> samples[2];
        UINT64 left{};get(stamp[0].Get(),left);
        for(unsigned j=0;j<n;++j) {
            UINT64 right{};get(stamp[j+1].Get(),right);
            if(right<=left)throw std::runtime_error("unordered timing");
            samples[order[j%8]].push_back(1000.*double(right-left)/double(freq.Frequency));
            left=right;
        }
        for(unsigned arm=0;arm<2;++arm) {
            auto& v=samples[arm];
            std::sort(v.begin(),v.end());
            double total=0;for(auto t:v)total+=t;
            std::printf("Warp %u %s %ux%u ms/pair n=%zu mean %.4f median %.4f p95 %.4f\n",
                scene,arm?"bands":"full",w,h,v.size(),total/v.size(),(v[15]+v[16])*.5,v[30]);
        }
    }
    return 0;
}
