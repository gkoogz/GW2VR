// Compare actual colour / reverse depth, query coverage and the cost of
// drawing through a reflection. The timed path uses one eye at a time.
// All readback and timestamp polling is confined to this test program.
template<class Part>
void mirrorVisibilityTest(Fixture& f,const SurfaceMesh& mesh,Part part,
                          ID3D11ShaderResourceView* source,bool hardware) {
    const UINT width=hardware?1821:W,height=hardware?1821:H;
    auto* ctx=f.ctx.Get();
    auto& v=f.frame.info;
    auto eye=f.texture(width,height,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(eye.Get(),nullptr,&target),"occlusion target");
    auto read=[&](ID3D11Resource* image,DXGI_FORMAT format) {
        auto stage=f.texture(width,height,format,0);
        ctx->CopyResource(stage.Get(),image);
        std::vector<UINT> values(size_t(width)*height);
        D3D11_MAPPED_SUBRESOURCE m{};
        check(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&m),"mirror comparison read");
        for(UINT y=0;y<height;++y)
            std::memcpy(values.data()+size_t(y)*width,static_cast<const uint8_t*>(m.pData)+size_t(y)*m.RowPitch,width*4);
        ctx->Unmap(stage.Get(),0);
        return values;
    };
    auto query=[&](D3D11_QUERY type) {
        D3D11_QUERY_DESC desc{type,0};
        ComPtr<ID3D11Query> out;
        check(f.device->CreateQuery(&desc,&out),"reflection query");
        return out;
    };
    auto wait=[&](ID3D11Asynchronous* q,auto& value) {
        const auto limit=GetTickCount64()+10000;
        HRESULT hr;
        while((hr=ctx->GetData(q,&value,sizeof(value),0))==S_FALSE && GetTickCount64()<limit)
            SwitchToThread();
        expect(hr==S_OK,"reflection query timeout");
    };
    auto timing=query(D3D11_QUERY_TIMESTAMP_DISJOINT);
    auto first=query(D3D11_QUERY_TIMESTAMP),last=query(D3D11_QUERY_TIMESTAMP);
    auto pipeline=query(D3D11_QUERY_PIPELINE_STATISTICS);
    unsigned matches=0,hidden=0,lit=0,skipped=0;
    for(unsigned k=0;k<10;++k) {
        if(!hardware && k>=4 && k<8) continue;
        NativeStereo scene;
        NativeStereo::LightViews lights;
        lights.mirror=std::make_shared<PrivateLight>(PrivateLight{{},source});
        auto wall=part(false),lake=part(true);
        if(k==1 || k==5 || k==7 || k==9) {
            const float nearWall[]={-3,-3,.5f,3,-3,.5f,3,3,.5f,-3,3,.5f};
            std::memcpy(wall.vb.data(),nearWall,sizeof(nearWall));
        }
        if(k==2 || k==8) {
            // Only the right eye sees this thin strip.
            const float edge[]={2.004f,-.9f,2,2.018f,-.9f,2,2.018f,.9f,2,2.004f,.9f,2};
            std::memcpy(lake.vb.data(),edge,sizeof(edge));
        }
        if(k>=4 && k<8) {
            // Two progressively denser grids with unchanged lake coverage.
            const unsigned n=k<6?96:180;
            std::vector<float> vertices;
            lake.indices.clear();
            for(unsigned y=0;y<=n;++y) for(unsigned x=0;x<=n;++x) {
                vertices.insert(vertices.end(),{-20.f+40.f*x/n,-1.f,.25f+39.75f*y/n});
                if(x==n || y==n) continue;
                const unsigned a=y*(n+1)+x,b=a+n+1;
                lake.indices.insert(lake.indices.end(),{a,a+1,b,b,a+1,b+1});
            }
            lake.vb.resize(vertices.size()*sizeof(float));
            std::memcpy(lake.vb.data(),vertices.data(),lake.vb.size());
        }
        lake.material->program->fixedCoverage=k!=3;
        if(k==9) {
            // A non-reflective pane uses the same opaque background and
            // linear depth but remains visible in front of a hidden lake.
            auto glass=part(true,false);
            const float pane[]={-.2f,-.2f,.35f,.2f,-.2f,.35f,.2f,.2f,.35f,-.2f,.2f,.35f};
            std::memcpy(glass.vb.data(),pane,sizeof(pane));
            auto trio=mesh;
            trio.parts.push_back({2,mesh.parts[0].source});
            scene.init(f.device.Get(),{wall,lake,glass},trio,std::move(lights));
            expect(scene.count()==3 && !scene.exclusiveMirror(),"Missing shared reflection input");
        } else {
            scene.init(f.device.Get(),{wall,lake},mesh,std::move(lights));
            expect(scene.exclusiveMirror(),"Unexpected second refraction reader");
        }
        ++v.sequence;v.capturedMs+=50;
        expect(f.lit.measureReflection(ctx,width,height,v,scene.mirror(),[&](const ReflectionPlane& plane) {
            return scene.reflectedDepth(ctx,width,height,plane);
        }),"occlusion guide");
        auto rounds=(hardware && k!=3 && k<6) || k==8 ? 14u:2u;
        for(unsigned i=0;i<rounds;++i) {
            unsigned side=i&1;
            auto e=pose(side?.032f:-.032f);
            if(k<2) e.position[1]=std::sin(float(i)*.5f)*.08f;
            const unsigned step=i/2;
            // Change sides of the thin strip during and after the
            // open-water bypass. A hidden result can never persist.
            const bool across=step==1 || step==3 || step==6;
            if(k==8) e=pose(across?.032f:-.032f);
            const bool expected=k==0 || (k==2 && side) || k==4 || k==6 || (k==8 && across);
            std::vector<UINT> original,originalZ;
            const bool capture=k==8 || i<2 || i>=rounds-2;
            for(unsigned t=0;t<2;++t) {
                unsigned active=t^((i/2)&1);
                if(hardware) Sleep(145);
                scene.draw(ctx,target.Get(),width,height,e);
                const unsigned draws=scene.submission().draws;
                if(hardware) {ctx->Begin(timing.Get());ctx->End(first.Get());}
                auto* visible=active ? scene.mirrorVisibility(ctx,width,height,e,side):nullptr;
                const bool checked=k==8 ? (step<2 || step>=5) : k==9 || (k!=3 && k<6 && (!expected || step%4==0));
                expect(bool(visible)==bool(active && checked),"Unsafe mirror coverage or wrong probe cadence");
                expect(draws==scene.submission().draws,"Query counted as a scene update");
                auto* sharedTest=scene.exclusiveMirror()?visible:nullptr;
                auto* background=f.lit.background(ctx,target.Get(),width,height,sharedTest);
                if(capture) ctx->Begin(pipeline.Get());
                auto* reflection=f.lit.reflection(ctx,width,height,e,v,scene.mirror(),visible);
                if(capture) ctx->End(pipeline.Get());
                auto* depth=f.lit.linearDepth(ctx,scene.depthView(),width,height,v.zFar,e,sharedTest);
                NativeStereo::Refraction inputs{background,depth,reflection};
                expect(background && depth && reflection,"missing reflection inputs");
                scene.draw(ctx,target.Get(),width,height,e,false,true,false,false,nullptr,false,nullptr,nullptr,&inputs);
                if(hardware) {
                    ctx->End(last.Get());ctx->End(timing.Get());
                    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT hz{};
                    UINT64 a{},b{};
                    wait(timing.Get(),hz);wait(first.Get(),a);wait(last.Get(),b);
                    if(!capture && !hz.Disjoint && hz.Frequency && b>a)
                        std::printf("Reflection %u %u %u %u %.6f\n",k,i,side,active,1000.*double(b-a)/hz.Frequency);
                }
                if(!capture) continue;
                Microsoft::WRL::ComPtr<ID3D11Predicate> still;
                BOOL state=FALSE;
                ctx->GetPredication(&still,&state);
                expect(!still,"Mirror predicate leaked into another pass");
                D3D11_QUERY_DATA_PIPELINE_STATISTICS statistics{};
                wait(pipeline.Get(),statistics);
                if(visible) {
                    BOOL result{};
                    wait(visible,result);
                    expect(bool(result)==expected,"Incorrect eye visibility");
                    if(expected) ++lit;else ++hidden;
                }
                if(!statistics.CSInvocations) {
                    expect(visible && !expected,"Skipped a required mirror");
                    ++skipped;
                }
                ComPtr<ID3D11Resource> z;
                scene.depthView()->GetResource(&z);
                auto c=read(eye.Get(),DXGI_FORMAT_R8G8B8A8_UNORM);
                auto d=read(z.Get(),DXGI_FORMAT_R32_TYPELESS);
                if(k==9) {
                    const UINT center=c[size_t(height/2)*width+width/2];
                    expect((center&0xff00ff)==0xff00ff && (center&0xff00),"Missing glass background or depth");
                }
                if(t==0) {original=std::move(c);originalZ=std::move(d);}
                else {expect(c==original && d==originalZ,"Reflection changed colour or depth");++matches;}
            }
        }
    }
    expect(matches && hidden && lit,"Insufficient reflection coverage");
    std::printf("Mirror visibility. %u matching colour/depth pairs, %u visible and %u occluded checks, %u with zero compute invocations.\n",
                matches,lit,hidden,skipped);
}
