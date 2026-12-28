// Included by LitStereoTests.cpp in the scope of its private D3D11 fixture.

// Explicit development command only. Time the projection for both eyes
// on a real D3D11 adapter. Measure guide preparation separately.
// Mesh submission is deliberately excluded from both measurements.
void timeReflections(Fixture& f) {
    constexpr UINT w=1320,h=1362,sw=2560,sh=1440;
    auto& v=f.frame.info;
    v.width=sw;v.height=sh;v.lens={1.24517f,.700408f};
    v.camera={};v.camera.position[1]=4;v.camera.up[1]=v.camera.front[2]=1;
    v.zFar=858;v.sequence=7;v.capturedMs=100000;
    f.frame.separated=true;
    auto ctx=f.ctx.Get();
    std::vector<unsigned> rgb(sw*sh,0xff4080a0);
    std::vector<float> depth(sw*sh,.1f);
    f.frame.world=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,rgb.data(),sw,sh);
    f.frame.depth=f.input(DXGI_FORMAT_R32_FLOAT,depth.data(),sw,sh);
    auto source=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,rgb.data(),sw,sh);
    auto eye=f.texture(w,h,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(eye.Get(),nullptr,&target),"GPU timing target");
    std::vector<float> z(w*h);
    auto plane=ReflectionPlane::water(v.camera,v.lens);
    for(UINT y=0;y<h*4/10;++y) for(UINT x=0;x<w;++x) {
        const float slope=((y+.5f)*2/h-1)*v.lens.tanY;
        z[y*w+x]=1+plane.scale*(slope+plane.height/(31+x%123));
    }
    auto guide=f.input(DXGI_FORMAT_R32_FLOAT,z.data(),w,h);
    expect(f.lit.measureReference(ctx,target.Get(),w,h,f.frame,[&](auto* view,const Eye&){
        const float c[4]{};ctx->ClearRenderTargetView(view,c);
        return guide.Get();
    }),"timing reference");
    auto query=[&](D3D11_QUERY kind) {
        D3D11_QUERY_DESC d{kind,0};
        ComPtr<ID3D11Query> value;
        check(f.device->CreateQuery(&d,&value),"timing query");
        return value;
    };
    auto awaitQuery=[&](ID3D11Query* q,auto& result) {
        const auto deadline=GetTickCount64()+5000;
        HRESULT hr;
        do {
            hr=ctx->GetData(q,&result,sizeof(result),0);
            if(hr==S_FALSE) SwitchToThread();
        } while(hr==S_FALSE && GetTickCount64()<deadline);
        expect(hr==S_OK,"timing query failed or timed out");
    };
    auto sample=[&](int i) {
        float yaw=.3f*std::sin(.07f*i);
        for(float side:{-.032f,.032f}) {
            Eye e;
            e.left=-1.14f+side*4;e.right=1.14f+side*4;
            e.down=-1.19f;e.up=1.11f;
            e.position[0]=side+4*yaw;e.position[1]=2;
            e.orientation[1]=std::sin(yaw*.5f);e.orientation[3]=std::cos(yaw*.5f);
            expect(f.lit.reflection(ctx,w,h,e,v,source.Get()),"time projection");
        }
    };
    auto time=[&](const char* label,auto run) {
        for(int i=0;i<24;i++) run(i);
        std::vector<double> times;
        constexpr unsigned frames=20;
        for(unsigned group=0;group<9;group++) {
            auto hz=query(D3D11_QUERY_TIMESTAMP_DISJOINT);
            auto a=query(D3D11_QUERY_TIMESTAMP),b=query(D3D11_QUERY_TIMESTAMP);
            ctx->Begin(hz.Get());ctx->End(a.Get());
            for(unsigned j=0;j<frames;j++) run(group*frames+j);
            ctx->End(b.Get());ctx->End(hz.Get());
            UINT64 first{},last{};
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
            awaitQuery(hz.Get(),clock);awaitQuery(a.Get(),first);awaitQuery(b.Get(),last);
            if(!clock.Disjoint && clock.Frequency && last>=first)
                times.push_back(double(last-first)*1000/(double(clock.Frequency)*frames));
        }
        expect(times.size()>=5,"insufficient GPU timing samples");
        std::sort(times.begin(),times.end());
        std::printf("%s: %.3f ms (median), %.3f..%.3f ms across %zu batches of %u, at %ux%u per eye.\n",
                    label,times[times.size()/2],times.front(),times.back(),times.size(),frames,w,h);
    };
    time("Angular projection per pair",sample);
    // Alternate two SRVs to force one guide update per sample. Actual
    // scene mesh submission depends on GW2 and is outside this timer.
    auto alternate=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,rgb.data(),sw,sh);
    time("Depth conditioning per scene (excluding mesh replay)",[&](int i){
        auto* input=i%2?source.Get():alternate.Get();
        expect(f.lit.measureReflection(ctx,w,h,f.frame.info,input,
            [&](const auto&){return guide.Get();}),"timing mirror guide");
    });
    expect(f.lit.reflectionDepth(v,source.Get()),"timing did not bind guide");
    time("Guided projection per pair",sample);
}


// A nearby reflected object hides the far bank in the original capture.
// During translation a strip of that bank should reappear. The guide is
// single-layer, so only broad colour can be checked in the revealed strip.
void mirrorOcclusion(Fixture& f,float tilt=0) {
    auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=1.5f;
    info.sequence=59;info.capturedMs=54000;
    f.frame.separated=true;
    const auto plane=ReflectionPlane::water(info.camera,info.lens);
    auto ctx=f.ctx.Get();
    std::vector<uint32_t> rgb(W*H,0xff0000ff);
    std::vector<float> guide(W*H);
    for(int y=0;y<99;y++) for(int x=0;x<int(W);x++) {
        const bool nearWall=x>=217 && x<283 && y>=32 && y<69;
        const float sy=(y+.5f-H*.5f)/250;
        const float u=(x+.5f-W*.5f)/250;
        guide[y*W+x]=1+plane.scale*(sy+plane.height*(nearWall?(1+tilt*u)/6:1.f/24));
        rgb[y*W+x]=nearWall?0xffff0000:0xff00ff00;
    }
    auto source=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,rgb.data());
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,guide.data());
    f.frame.world=source;f.frame.depth=z;
    auto eye=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> rt;
    check(f.device->CreateRenderTargetView(eye.Get(),nullptr,&rt),"occlusion eye");
    expect(f.lit.measureReference(ctx,rt.Get(),W,H,f.frame,[&](auto* view,const Eye&){
        const float c[4]{};ctx->ClearRenderTargetView(view,c);
        return z.Get();
    }),"occlusion frame");
    expect(f.lit.measureReflection(ctx,W,H,f.frame.info,source.Get(),[&](const auto&){return z.Get();}),
           "occlusion guide");
    auto stage=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM,0);
    unsigned count=0,bad=0,other=0;
    for(float x:{-1.2f,-.9f,-.3f,.3f,.9f,1.2f}) {
        auto image=f.lit.reflection(ctx,W,H,pose(x),info,source.Get());
        expect(image,"missing occlusion image");
        ComPtr<ID3D11Resource> texture;image->GetResource(&texture);
        ctx->CopyResource(stage.Get(),texture.Get());
        D3D11_MAPPED_SUBRESOURCE p{};
        check(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&p),"reflected occlusion readback");
        for(int y=44;y<57;y++) for(int col=145;col<355;col++) {
            const auto pixel=static_cast<const unsigned char*>(p.pData)+y*p.RowPitch+4*col;
            // Intersect the eye ray with -Z + tilt * X = 6 and the
            // parallel-to-screen background at -Z = 24 independently.
            const float nearX=(col+.5f-W*.5f+250*x/6)/(1-tilt*x/6)+W*.5f;
            const float farX=col+.5f+250*x/24;
            const bool front=nearX>=218 && nearX<282;
            const bool back=nearX<216 || nearX>=284;
            const bool hidden=back && farX>=218 && farX<282;
            if(hidden) {
                count++;
                if(pixel[1]<250 || pixel[0]>5 || pixel[2]>5) bad++;
            } else if((front && pixel[0]<250) || (back && pixel[1]<250)) {
                if(y==50) std::fprintf(stderr,"reflection x=%.2f column %d near=%.3f far=%.3f RGB %u %u %u\n",
                                       x,col,nearX,farX,pixel[0],pixel[1],pixel[2]);
                other++;
            }
        }
        ctx->Unmap(stage.Get(),0);
    }
    f.frame=saved;
    std::printf("Reflected disocclusions at slope %.2f, %u newly visible, %u wrong, %u in known regions.\n",
                tilt,count,bad,other);
    expect(count>1200 && bad==0 && other==0,"wrong colour behind the departing reflection");
}


// A second, independent check covers the *entire interior* of a mirror
// image. Centroids alone cannot detect cracks or the image staying behind
// a translated edge. Green marks coverage. Periodic red and blue ramps
// identify subpixel motion of the two texture axes. The colour attachment
// is wider than the depth guide. All test planes stay below the horizon.
void mirrorCoverage(Fixture& f,float kx=0,float ky=0) {
    using namespace DirectX;
    constexpr UINT uw=960,uh=540;
    constexpr float distance=20,rx=.325f,ry=.14f,cy=-.385f;
    const auto saved=f.frame;
    auto& v=f.frame.info;
    v.camera={};v.camera.position[1]=2.5f;
    v.camera.front[1]=std::sin(-.12f);v.camera.front[2]=std::cos(-.12f);
    v.camera.up[1]=v.camera.front[2];v.camera.up[2]=-v.camera.front[1];
    v.width=uw;v.height=uh;v.lens={1.245f,.70031f};v.capturedMs=48000;v.sequence=53;
    f.frame.separated=true;
    const auto plane=ReflectionPlane::water(v.camera,v.lens);
    auto slope=[&](UINT x,UINT y,UINT w,UINT h) {
        return XMFLOAT2{((x+.5f)*2/w-1)*v.lens.tanX,((y+.5f)*2/h-1)*v.lens.tanY};
    };
    auto inside=[](XMFLOAT2 p){return std::abs(p.x)<rx && std::abs(p.y-cy)<ry;};
    std::vector<uint32_t> colours(uw*uh,0xff0000ffu);
    std::vector<float> depth(uw*uh,1);
    auto ramp=[](int i){return unsigned(std::abs((i&31)-16)*15);};
    for(UINT y=0;y<uh;y++) for(UINT x=0;x<uw;x++)
        if(inside(slope(x,y,uw,uh))) colours[y*uw+x]=0xff00ff00u|(ramp(x)<<16)|ramp(y);
    auto& world=f.frame.world;
    world=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,colours.data(),uw,uh);
    f.frame.depth=f.input(DXGI_FORMAT_R32_FLOAT,depth.data(),uw,uh);
    std::vector<float> dz(W*H);
    for(UINT y=0;y<H;y++) for(UINT x=0;x<W;x++) {
        const auto p=slope(x,y,W,H);
        const float inv=(1+kx*p.x+ky*(p.y-cy))/distance;
        if(inside(p)) dz[y*W+x]=1+plane.scale*(plane.up[1]*p.y+plane.up[2]+plane.height*inv);
    }
    auto guide=f.input(DXGI_FORMAT_R32_FLOAT,dz.data());
    auto ctx=f.ctx.Get();
    ComPtr<ID3D11RenderTargetView> rt;
    auto eye=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    check(f.device->CreateRenderTargetView(eye.Get(),nullptr,&rt),"mirror sweep target");
    expect(f.lit.measureReference(ctx,rt.Get(),W,H,f.frame,[&](auto* view,const Eye&){
        const float c[4]{};ctx->ClearRenderTargetView(view,c);
        return guide.Get();
    }),"scene for reflection coverage");
    expect(f.lit.measureReflection(ctx,W,H,f.frame.info,world.Get(),[&](const auto&){
        return guide.Get();
    }),"guide for reflection coverage");
    auto stage=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM,0);
    unsigned total=0,missing=0,extra=0,drift=0;
    double absolute=0;
    auto expected=[&](float x) {
        int i=int(x);
        return (1-(x-i))*ramp(i)+(x-i)*ramp(i+1);
    };
    for(int i=-8;i<=8;++i) for(float ipd:{-.032f,.032f}) {
        float t=i/8.f;
        Eye e;
        e.left=-1.12f+ipd*3;e.right=1.12f+ipd*3;e.down=-1.04f;e.up=1.10f;
        e.position[0]=3.7f*t+ipd;e.position[1]=.45f+1.6f*t;e.position[2]=-3*t;
        const auto rot=XMQuaternionRotationRollPitchYaw(-.21f*t,.57f*t,.28f*std::sin(4*t));
        XMFLOAT4 q;
        XMStoreFloat4(&q,rot);std::memcpy(e.orientation,&q,16);
        const auto view=f.lit.reflection(ctx,W,H,e,v,world.Get());
        expect(view,"reflection sweep returned no image");
        ComPtr<ID3D11Resource> texture;view->GetResource(&texture);
        ctx->CopyResource(stage.Get(),texture.Get());
        D3D11_MAPPED_SUBRESOURCE pixels{};
        check(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&pixels),"read mirror coverage");
        for(UINT y=0;y<H;++y) {
            auto row=static_cast<const uint8_t*>(pixels.pData)+y*pixels.RowPitch;
            for(UINT x=0;x<W;++x) {
                const auto local=XMVectorSet(e.left+(x+.5f)*(e.right-e.left)/W,
                                             e.down+(y+.5f)*(e.up-e.down)/H,-1,0);
                XMFLOAT3 r;
                XMStoreFloat3(&r,XMVector3Rotate(local,rot));
                if(r.z>=-.1f) continue;
                const auto& o=e.position;
                // Solve the original plane in view space. This reference
                // does not use any estimated slope, depth or shader output.
                const float dp=kx*r.x+ky*r.y-(1-ky*cy)*r.z;
                if(dp<.01f) continue;
                const float d=(distance+(1-ky*cy)*o[2]-kx*o[0]-ky*o[1])/dp;
                const float z=-o[2]-d*r.z;
                if(z<=.08f) continue;
                float u=(o[0]+d*r.x)/z,w=(o[1]+d*r.y)/z;
                const float margin=std::min((rx-std::abs(u))*W/(2*v.lens.tanX),
                                            (ry-std::abs(w-cy))*H/(2*v.lens.tanY));
                // Exclude edge filtering and subpixel phase at the border.
                if(margin>2) {
                    ++total;if(row[4*x+1]<248) ++missing;
                    const float a=expected((.5f+.5f*u/v.lens.tanX)*uw-.5f);
                    const float b=expected((.5f+.5f*w/v.lens.tanY)*uh-.5f);
                    const float err=std::max(std::abs(a-row[4*x]),std::abs(b-row[4*x+2]));
                    absolute+=err;
                    if(err>1) ++drift;
                }
                if(margin < -2 && row[4*x+1]>7) ++extra;
            }
        }
        ctx->Unmap(stage.Get(),0);
    }
    std::printf("Mirror slopes %.2f %.2f, 34 eye views, %u interior, %u cracks, %u leaks, %u off, %.4f error.\n",
                kx,ky,total,missing,extra,drift,absolute/std::max(1u,total));
    expect(total>75000 && !missing && !extra,"cracks or duplicate outside reflected surface");
    expect(drift<=total/10000 && absolute<.36*total,"subpixel drift on a reflected surface");
    f.frame=saved;
}


// Mirror the two marker points in world space independently of the
// shader. A pure angular warp will place both at the wrong depth.
// At a two-to-one reduction a full-width alternating line pair
// integrates to a constant. Sliding the virtual eye by half a texel must
// not flip it from black to white. A broad low frequency marker stays sharp.
void reflectedPattern(Fixture& f) {
    const auto saved=f.frame;
    auto& v=f.frame.info;
    v.camera={};v.camera.front[2]=v.camera.up[1]=1;v.camera.position[1]=2;
    v.width=W*2;v.height=H*2;v.lens={1,.6f};v.sequence=89;v.capturedMs=137000;
    auto plane=ReflectionPlane::water(v.camera,v.lens);
    std::vector<float> depth(W*H);
    std::vector<uint32_t> color(W*H*4);
    for(unsigned y=0;y<H;++y) for(unsigned x=0;x<W;++x) {
        float down=(y+.5f-H/2)*2/W;
        depth[y*W+x]=down<-.11f?1+plane.scale*(down+.1f):0;
    }
    for(unsigned y=0;y<H*2;++y) for(unsigned x=0;x<W*2;++x) {
        unsigned r=x<W?(x&1?225u:31u):(x>W+W/2?224u:16u);
        unsigned g=y&1?225u:31u;
        color[y*(2*W)+x]=(r<<16)|(g<<8)|0xff000080u;
    }
    auto ctx=f.ctx.Get();
    auto src=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,color.data(),W*2,H*2);
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,depth.data(),W,H);
    expect(f.lit.measureReflection(ctx,W,H,v,src.Get(),[&](const auto&){return z.Get();}),"Pattern guide");
    auto staging=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM,0);
    int peak=0,marker=0;
    for(int i=0;i<17;++i) for(float ipd:{-.032f,.032f}) {
        auto eye=pose(ipd+.005f*i);
        eye.position[1]=.005f*i;
        auto view=f.lit.reflection(ctx,W,H,eye,v,src.Get());
        ComPtr<ID3D11Resource> resource;
        expect(view!=nullptr,"No pattern view");
        view->GetResource(&resource);
        ctx->CopyResource(staging.Get(),resource.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        check(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m),"Pattern readback");
        for(int y=44;y<98;y+=5) {
            const auto* p=static_cast<const uint8_t*>(m.pData)+y*m.RowPitch;
            for(int x=60;x<195;x+=5)
                for(int c:{0,1}) peak=std::max(peak,std::abs(int(p[x*4+c])-128));
            marker=std::max({marker,std::abs(int(p[330*4])-16),std::abs(int(p[410*4])-224)});
        }
        ctx->Unmap(staging.Get(),0);
    }
    std::printf("Reflected line pairs in 34 stereo samples, peak error %d, broad markers %d/255.\n",peak,marker);
    expect(peak<=5 && marker==0,"High-frequency shimmer or loss of broad detail");
    f.frame=saved;
}

void mirrorMotion(Fixture& f) {
    const auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=1;
    info.sequence=11;info.capturedMs=2000;
    f.frame.separated=true;
    std::fill(f.depth.begin(),f.depth.end(),.16f);
    std::fill(f.rgb.begin(),f.rgb.end(),gray);
    f.upload();
    const auto plane=ReflectionPlane::water(info.camera,info.lens);
    struct Marker {int x,y;float z;uint32_t bgra;};
    const Marker marks[]={{217,64,6,0xffff0000},{312,96,18,0xff00ff00}};
    std::vector<uint32_t> rgb(W*H,0xff000080);
    std::vector<float> guide(W*H,0);
    for(auto m:marks) for(int dy=-10;dy<=10;dy++) for(int dx=-10;dx<=10;dx++) {
        unsigned k=(m.y+dy)*W+m.x+dx;
        float sy=(m.y+dy+.5f-H*.5f)/250;
        guide[k]=1+plane.scale*(sy+plane.height/m.z);
        if(std::abs(dx)<=4 && std::abs(dy)<=4) rgb[k]=m.bgra;
    }
    auto source=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,rgb.data());
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,guide.data());
    auto eye=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(eye.Get(),nullptr,&target),"mirror test eye");
    auto ctx=f.ctx.Get();
    expect(f.lit.measureReference(ctx,target.Get(),W,H,f.frame,[&](auto* ref,const Eye&){
        const float c[]={.5,.5,.5,1};ctx->ClearRenderTargetView(ref,c);
        return f.frame.depth.Get();
    }),"reflection source measurement");
    auto stage=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM,0);
    unsigned draws=0;
    auto measure=[&](const ReflectionPlane& reflected){
        expect(reflected.height==1 && reflected.up[1]==1,"wrong water plane");
        ++draws;
        return z.Get();
    };
    auto sweep=[&](bool corrected) {
        float peak=0,total=0;
        unsigned count=0;
        for(int i=-9;i<=9;++i) for(float ipd:{-.032f,.032f}) {
            float t=i/9.f, yaw=t*.23f;
            const float co=std::cos(yaw),si=std::sin(yaw);
            auto e=pose(.48f*t+ipd*co);
            e.position[1]=.12f*t;e.position[2]=.18f*t-ipd*si;
            e.orientation[1]=std::sin(.5f*yaw);e.orientation[3]=std::cos(.5f*yaw);
            e.left+=ipd*3;e.right+=ipd*3;
            e.up+=.045f;e.down+=.045f;
            if(corrected) expect(f.lit.measureReflection(ctx,W,H,f.frame.info,source.Get(),measure),"guide rejected");
            auto* image=f.lit.reflection(ctx,W,H,e,info,source.Get());
            expect(image,"no reflected eye image");
            ComPtr<ID3D11Resource> texture;
            image->GetResource(&texture);
            ctx->CopyResource(stage.Get(),texture.Get());
            D3D11_MAPPED_SUBRESOURCE pixels{};
            check(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&pixels),"read reflection sweep");
            double cx[2]{},cy[2]{},sum[2]{};
            for(UINT y=0;y<H;++y) {
                auto row=static_cast<const uint8_t*>(pixels.pData)+y*pixels.RowPitch;
                for(UINT x=0;x<W;++x) for(int k=0;k<2;k++) {
                    const auto w=row[4*x+k];
                    if(w) {cx[k]+=w*(x+.5);cy[k]+=w*(y+.5);sum[k]+=w;}
                }
            }
            ctx->Unmap(stage.Get(),0);
            for(int k=0;k<2;++k) {
                expect(sum[k]>32*255,"reflected marker disappeared");
                const auto& m=marks[k];
                float x=(m.x+.5f-W*.5f)/250*m.z-e.position[0];
                float y=(m.y+.5f-H*.5f)/250*m.z-e.position[1];
                float axial=m.z+e.position[2];
                float along=co*axial-si*x;
                float u=((co*x+si*axial)/along-e.left)*W/(e.right-e.left);
                float v=(y/along-e.down)*H/(e.up-e.down);
                const auto error=float(std::hypot(cx[k]/sum[k]-u,cy[k]/sum[k]-v));
                peak=std::max(peak,error);total+=error;count++;
            }
        }
        std::printf("Reflection motion %s, %u positions, mean %.3f px, peak %.3f px.\n",
                    corrected?"measured":"rotation only",count,total/count,peak);
        return peak;
    };
    expect(sweep(false)>15,"motion control did not expose angular-only drift");
    const auto drift=sweep(true);
    expect(drift<1.25f && draws==1,"reflection drift, duplicate image or repeated guide draw");
    auto other=info;++other.sequence;
    expect(!f.lit.reflectionDepth(other,source.Get()),"mirror depth survived a new capture");
    other=info;other.camera.position[0]+=.5f;
    expect(!f.lit.reflectionDepth(other,source.Get()),"mirror depth survived source motion");
    other=info;other.zFar+=10;
    expect(!f.lit.reflectionDepth(other,source.Get()),"mirror depth survived a changed depth range");
    other=info;std::swap(other.camera.front[2],other.camera.front[0]);
    expect(!f.lit.reflectionDepth(other,source.Get()),"mirror depth survived a turned camera");
    for(UINT slot:{0,1,3,4,6,19}) {
        ComPtr<ID3D11ShaderResourceView> bound;
        ctx->CSGetShaderResources(slot,1,&bound);
        expect(!bound,"mirror retained an input");
    }
    f.frame=saved;
}

#include "ReflectionVisibility.inl"

// Integrate the three stages. A vertical bank above a flat lake supplies
// the measured geometry. A known patch of light in the reflected image
// must appear at the projection of its *virtual world point*, after the
// actual planar mesh has sampled t10 in both eyes. Generate the image at
// a different resolution from the eyes to catch stale screen constants.
void waterSurfaceMotion(Fixture& f,bool visibility=false,bool hardware=false) {
    using namespace DirectX;
    const auto saved=f.frame;
    auto& v=f.frame.info;
    v.camera={};v.camera.front[2]=v.camera.up[1]=1;
    v.camera.position[1]=1;
    v.sequence=28;v.capturedMs=6100;
    v.width=W*2;v.height=H*2;
    f.frame.separated=false; // No late particles in this capture.
    std::vector<uint32_t> reflected(v.width*v.height,0xff000000);
    std::vector<float> sourceZ(reflected.size(),.1f);
    // The centre of these even-sized squares is exactly at a known
    // camera direction (slope x=-.10, y=-.34). At ten metres the
    // virtual point is (-1,-3.4,-10), its real counterpart (-1,1.4,-10).
    for(int y=120;y<140;y++) for(int x=440;x<460;x++) reflected[y*v.width+x]=0xffff0000;
    f.frame.world=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,reflected.data(),v.width,v.height);
    f.frame.depth=f.input(DXGI_FORMAT_R32_FLOAT,sourceZ.data(),v.width,v.height);
    const auto source=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,reflected.data(),v.width,v.height);
    auto program=[](const char* code,const char* profile) {
        ComPtr<ID3DBlob> bytes;
        check(D3DCompile(code,std::strlen(code),nullptr,nullptr,nullptr,"main",profile,0,0,&bytes,nullptr),
              "reflective mesh fixture");
        auto data=static_cast<const uint8_t*>(bytes->GetBufferPointer());
        return std::vector<uint8_t>(data,data+bytes->GetBufferSize());
    };
    auto vs=std::make_shared<Program>();
    vs->code=program(R"(
        cbuffer Projection:register(b0) { float4 coeff; }
        struct V { float4 clip:SV_Position; float2 uv:TEXCOORD0; };
        V main(float3 p:POSITION) {
            V v;v.clip=float4(p.x,p.y*coeff.z,p.z*coeff.x+coeff.y,p.z);
            v.uv=coeff.ww;return v;
        })","vs_5_0");
    const auto clip=ClipSource::perspective(v.lens,1,.1f,100);
    auto meshPart=[&](bool lake,bool reflective=true) {
        Snapshot s;
        s.vs=vs;s.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0}};
        const float wall[]={-5,-1,10,5,-1,10,5,3,10,-5,3,10};
        const float plane[]={-20,-1,.25,20,-1,.25,20,-1,40,-20,-1,40};
        const float coeff[]={clip.zScale,clip.zBias,1/v.lens.tanY,.5f};
        s.indices={0,1,2,2,3,0};
        s.stride=12;s.cull=D3D11_CULL_NONE;
        s.vb.resize(sizeof(wall));s.cb.resize(sizeof(coeff));
        std::memcpy(s.vb.data(),lake?plane:wall,sizeof(wall));
        std::memcpy(s.cb.data(),coeff,sizeof(coeff));
        auto& m=*(s.material=std::make_shared<Material>());
        auto& ps=*(m.program=std::make_shared<PixelProgram>());
        ps.samplers=1;
        auto& sampler=m.samplers[0];
        sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.MaxAnisotropy=1;sampler.ComparisonFunc=D3D11_COMPARISON_NEVER;
        if(!lake) {
            ps.textures=1;ps.fixedCoverage=true;
            ps.code=program(R"(
                Texture2D<float4> colour:register(t0);
                SamplerState s:register(s0);
                float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target {
                    return colour.Sample(s,uv);
                })","ps_5_0");
            auto& image=*(m.textures[0]=std::make_shared<TransientImage>());
            image.w=image.h=1;image.pitch=4;
            image.format=DXGI_FORMAT_R8G8B8A8_UNORM;
            image.pixels={0,255,0,255};
        } else {
            m.sourceW=v.width;m.sourceH=v.height;m.refractive=true;
            ps.textures=m.screenInputs=Material::reflection|Material::softDepth|Material::background;
            ps.code=program(R"(
                Texture2D<float4> mirror:register(t10);
                Texture2D<float> depth:register(t12);
                Texture2D<float4> back:register(t14);
                SamplerState s:register(s0);
                cbuffer Screen:register(b0) { float2 pixel;float2 other; }
                float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target {
                    float2 t=p.xy*pixel;
                    return float4(mirror.Sample(s,float2(t.x,1-t.y)).r,
                        back.Sample(s,t).g,depth.Sample(s,t),1);
                })","ps_5_0");
            if(!reflective) {
                ps.textures=m.screenInputs=Material::softDepth|Material::background;
                ps.code=program(R"(
                    Texture2D<float> depth:register(t12);
                    Texture2D<float4> back:register(t14);
                    SamplerState s:register(s0);
                    cbuffer Screen:register(b0) { float2 pixel;float2 other; }
                    float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target {
                        float2 t=p.xy*pixel;
                        return float4(back.Sample(s,t).g,depth.Sample(s,t),1,1);
                    })","ps_5_0");
            }
            ps.constants=1;ps.viewport={{0,1,false}};
            float params[]={1.f/v.width,1.f/v.height,0,0};
            m.constants[0].resize(sizeof(params));
            std::memcpy(m.constants[0].data(),params,sizeof(params));
        }
        return s;
    };
    NativeStereo scene;SurfaceMesh mesh;
    mesh.parts={{0,clip},{1,clip}};
    if(visibility) {
        mirrorVisibilityTest(f,mesh,meshPart,source.Get(),hardware);
        f.frame=saved;
        return;
    }
    NativeStereo::LightViews lights;
    lights.mirror=std::make_shared<PrivateLight>(PrivateLight{{},source});
    scene.init(f.device.Get(),{meshPart(false),meshPart(true)},mesh,std::move(lights));
    expect(scene.refractiveInputs()&Material::reflection,"planar surface missing");
    auto eye=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    auto stage=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM,0);
    ComPtr<ID3D11RenderTargetView> target;
    check(f.device->CreateRenderTargetView(eye.Get(),nullptr,&target),"lake target");
    auto* ctx=f.ctx.Get();
    unsigned guides=0,views=0;
    float maximum=0;
    for(int i=-6;i<=6;i++) for(int side:{-1,1}) {
        const float t=i/6.f;
        auto e=pose(.65f*t+side*.032f);
        e.left+=.08f*side;e.right+=.08f*side;
        e.up+=.03f;e.down+=.03f;
        e.position[1]=.16f*t;e.position[2]=-.24f*t;
        const auto q=XMQuaternionRotationRollPitchYaw(.07f*t,.2f*t,.06f*t);
        XMFLOAT4 a;XMStoreFloat4(&a,q);std::memcpy(e.orientation,&a,sizeof(a));
        expect(f.lit.measureReflection(ctx,W,H,f.frame.info,scene.mirror(),[&](const ReflectionPlane& plane){
            ++guides;
            return scene.reflectedDepth(ctx,W,H,plane);
        }),"lake reflection measurement");
        scene.draw(ctx,target.Get(),W,H,e);
        const NativeStereo::Refraction inputs{f.lit.background(ctx,target.Get(),W,H),
            f.lit.linearDepth(ctx,scene.depthView(),W,H,v.zFar),f.lit.reflection(ctx,W,H,e,v,scene.mirror())};
        expect(inputs.depth && inputs.background && inputs.reflection,"lake inputs");
        scene.draw(ctx,target.Get(),W,H,e,false,true,false,false,nullptr,false,nullptr,nullptr,&inputs);
        expect(scene.submission().draws==2,"missing or repeated lake draw");
        ctx->CopyResource(stage.Get(),eye.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&mapped),"lake read");
        double xSum=0,ySum=0,weight=0;
        for(UINT y=0;y<H;++y) {
            auto row=static_cast<const uint8_t*>(mapped.pData)+y*mapped.RowPitch;
            for(UINT x=0;x<W;++x) {
                auto value=row[4*x]/255.;
                value=value<.04045?value/12.92:std::pow((value+.055)/1.055,2.4);
                weight+=value;xSum+=value*(x+.5);ySum+=value*(y+.5);
            }
        }
        ctx->Unmap(stage.Get(),0);
        expect(weight>50 && weight<175,"reflection absent or duplicated on lake");
        XMFLOAT3 p;
        XMStoreFloat3(&p,XMVector3InverseRotate(XMVectorSet(-1-e.position[0],-3.4f-e.position[1],-10-e.position[2],0),q));
        const auto x=(-p.x/p.z-e.left)*W/(e.right-e.left);
        const auto y=(e.up+p.y/p.z)*H/(e.up-e.down);
        maximum=std::max(maximum,float(std::hypot(xSum/weight-x,ySum/weight-y)));
        ++views;
    }
    std::printf("Rendered lake, %u eye views, depth passes %u, peak drift %.3f px.\n",views,guides,maximum);
    expect(guides==1 && maximum<.3f,"reflected bank slipped during eye motion");
    f.frame=saved;
}

// Re-run a captured reflection with identical poses on both paths. The
// files are *inputs to a water material*, not the post-shading result.
// Nothing in the headset build reads or writes these files.
void mirrorArc(Fixture& f,const std::string& tag,const Eye& eye,UINT w,UINT h,
               std::vector<uint32_t>& rgba,const std::vector<float>& guide) {
    using namespace DirectX;
    const auto& info=f.frame.info;
    expect(rgba.size()==size_t(info.width)*info.height && guide.size()==size_t(w)*h,
           "mirror input dimensions");
    for(auto& c:rgba) c=(c&0xff00ff00u)|((c&255u)<<16)|((c>>16)&255u);
    auto source=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,rgba.data(),info.width,info.height);
    auto measured=f.input(DXGI_FORMAT_R32_FLOAT,guide.data(),w,h);
    auto buffer=f.texture(w,h,DXGI_FORMAT_R8G8B8A8_UNORM,0);
    auto ctx=f.ctx.Get();
    const std::string poses=tag+"-poses.tsv";
    expect(!std::filesystem::exists(poses),"mirror pass already recorded");
    reserveExport(16384);
    std::ofstream metadata(poses);
    metadata.precision(9);
    for(int method=0;method<2;method++) {
        if(method) expect(f.lit.measureReflection(ctx,w,h,f.frame.info,source.Get(),
            [&](const auto&){return measured.Get();}),"cannot replay measured reflection");
        for(unsigned i=0;i<24;i++) {
            const float t=6.283185307f*i/24;
            Eye e=eye;
            // A periodic pose in the source camera's coordinates,
            // deliberately covering more translation than IPD alone.
            e.position[0]+=4*std::sin(t);
            e.position[1]+=.85f*std::sin(2*t);
            e.position[2]+=1.2f*std::sin(t);
            const auto base=XMVectorSet(eye.orientation[0],eye.orientation[1],eye.orientation[2],eye.orientation[3]);
            const auto turn=XMQuaternionRotationRollPitchYaw(.035f*std::sin(2*t),.11f*std::sin(t),.025f*std::sin(t));
            XMFLOAT4 q;XMStoreFloat4(&q,XMQuaternionMultiply(turn,base));
            std::memcpy(e.orientation,&q,16);
            if(!method) {
                metadata<<i;
                for(auto a:e.orientation) metadata<<' '<<a;
                for(auto a:e.position) metadata<<' '<<a;
                metadata<<' '<<e.left<<' '<<e.right<<' '<<e.down<<' '<<e.up<<'\n';
            }
            auto image=f.lit.reflection(ctx,w,h,e,info,source.Get());
            expect(image,"failed to project captured reflection");
            ComPtr<ID3D11Resource> view;image->GetResource(&view);
            ctx->CopyResource(buffer.Get(),view.Get());
            std::string name=tag+(method?"-depth-":"-angle-")+(i<10?"0":"")+std::to_string(i)+".ppm";
            expect(!std::filesystem::exists(name),"mirror frame already exists");
            reserveExport(4096+3ULL*w*h);
            std::ofstream file(name,std::ios::binary);
            file<<"P6\n"<<w<<" "<<h<<"\n255\n";
            D3D11_MAPPED_SUBRESOURCE pixels{};
            std::vector<char> row(3*w);
            check(ctx->Map(buffer.Get(),0,D3D11_MAP_READ,0,&pixels),"read reflected view");
            for(UINT y=0;y<h;y++) {
                auto src=static_cast<const char*>(pixels.pData)+y*pixels.RowPitch;
                for(UINT x=0;x<w;x++) std::memcpy(row.data()+3*x,src+4*x,3);
                file.write(row.data(),row.size());
            }
            ctx->Unmap(buffer.Get(),0);
            file.close();
            expect(bool(file),"reflection output failed");
        }
    }
    metadata.close();
    expect(bool(metadata),"reflection pose log failed");
}



// A sampler can have valid reflected colour where the measured mesh
// has a hole. Compare a patterned missing strip against a fully covered
// wall, with an actual open window in the same image. The opening is
// sky, even though the depths on the two jambs agree.
void mirrorGap(Fixture& f) {
    auto saved=f.frame;
    auto& info=f.frame.info;
    info.camera={};info.camera.front[2]=info.camera.up[1]=1;
    info.camera.position[1]=1;info.sequence=18;info.capturedMs=53000;
    f.frame.separated=true;
    const auto plane=ReflectionPlane::water(info.camera,info.lens);
    auto ctx=f.ctx.Get();
    std::vector<uint32_t> rgb(W*H,0xff0000ff);
    std::vector<float> guide(W*H,0);
    for(int y=10;y<117;++y) for(int x=120;x<380;++x) {
        if(x>=185 && x<206) continue;
        const float slope=(y+.5f-H*.5f)/250;
        if(x<265 || x>=284) guide[y*W+x]=1+plane.scale*(slope+plane.height/12);
        rgb[y*W+x]=0xff004900+(((x/4)&1)?0x000c0c0cu:0);
    }
    auto source=f.input(DXGI_FORMAT_B8G8R8A8_UNORM,rgb.data());
    auto z=f.input(DXGI_FORMAT_R32_FLOAT,guide.data());
    f.frame.world=source;f.frame.depth=z;
    auto eye=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> rt;
    check(f.device->CreateRenderTargetView(eye.Get(),nullptr,&rt),"gap eye");
    expect(f.lit.measureReference(ctx,rt.Get(),W,H,f.frame,[&](auto* view,const Eye&){
        const float c[4]{};ctx->ClearRenderTargetView(view,c);return z.Get();
    }),"gap reference");
    expect(f.lit.measureReflection(ctx,W,H,f.frame.info,source.Get(),[&](const auto&){return z.Get();}),
           "gap reflection");
    auto stage=f.texture(W,H,DXGI_FORMAT_R8G8B8A8_UNORM,0);
    unsigned samples=0,bad=0,painted=0;
    for(int i:{-24,-16,-8,-4,0,4,8,16,24}) {
        auto image=f.lit.reflection(ctx,W,H,pose(i*12.f/250),info,source.Get());
        expect(image,"missing gap reflection");
        ComPtr<ID3D11Resource> texture;image->GetResource(&texture);
        ctx->CopyResource(stage.Get(),texture.Get());
        D3D11_MAPPED_SUBRESOURCE p{};
        check(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&p),"read reflected gap");
        for(int y=20;y<107;y++) {
            auto row=static_cast<const unsigned char*>(p.pData)+y*p.RowPitch;
            for(int x=266;x<283;x++) {
                auto pixel=row+4*(x-i);
                int target=(rgb[y*W+x]>>8)&255;
                if(std::abs(int(pixel[1])-target)>2) ++bad;
                ++samples;
            }
            for(int x=186;x<205;x++) {
                const auto pixel=row+4*(x-i);
                if(pixel[1]>2 || pixel[2]<253) ++painted;
            }
        }
        ctx->Unmap(stage.Get(),0);
    }
    f.frame=saved;
    std::printf("Reflected wall with missing depth, %u samples, %u wrong, %u incorrect window pixels.\n",
                samples,bad,painted);
    expect(!bad && !painted,"reflection depth hole or painted-over opening");
}
