// Compare the late path with a fresh complete scene, pixel for pixel.
// Two adjacent draws share the same bindings. Change topology, position,
// tint and camera together, then verify restoration on a third draw.
void particleMotion(const Snapshot& solid,ID3D11Device* gpu=nullptr) {
    good_render::Camera camera{};
    camera.front[2]=1;camera.up[1]=1;camera.aspect=float(w)/h;camera.fov=2*std::atan(lens.tanY);
    WalkAvatar feet{{0,0,2},true};
    const auto source=ClipSource::perspective(lens,1,n,f);
    auto code=compile(R"(
        Texture2D<float4> pattern:register(t0);
        SamplerState textureSampler:register(s2);
        cbuffer Tint:register(b0) { float4 gain; }
        float4 main(float2 uv:TEXCOORD0):SV_Target {
            return gain*pattern.Sample(textureSampler,uv);
        })","ps_5_0");
    auto ps=std::make_shared<PixelProgram>();
    ps->textures=1;ps->samplers=4;ps->constants=1;
    assign(ps->code,code->GetBufferPointer(),code->GetBufferSize());
    auto sprite=[&](int part,bool moving,float origin) {
        auto s=solid;
        s.material=std::make_shared<Material>();
        auto& m=*s.material;
        m.program=ps;m.textures[0]=solid.material->textures[3];m.samplers[2]=solid.material->samplers[2];
        const float tint[]={1.f,moving?.23f:.84f,1.f,.72f};
        assign(m.constants[0],tint,sizeof tint);
        s.surfaceOnly=true;s.transientGeometry=true;s.overlay=OverlayBlend::Alpha;
        s.indices.resize(moving && !part?3:6);
        s.vb.resize(4*s.stride);
        for(unsigned i=0;i<4;++i) {
            const float x=(i&1?.17f:-.17f)+(moving?.41f:-.63f);
            const float y=(i&2?-.14f:.14f)+.35f*float(part-1);
            const float xyz[]{x,y,1.5f};
            std::memcpy(s.vb.data()+i*s.stride,xyz,sizeof xyz);
        }
        DirectX::XMFLOAT4X4 matrix;
        DirectX::XMStoreFloat4x4(&matrix,DirectX::XMMatrixTranslation((moving?.15f:0)-origin,0,0)*
            DirectX::XMMatrixPerspectiveFovLH(camera.fov,camera.aspect,n,f));
        assign(s.cb,&matrix,sizeof matrix);
        return s;
    };
    auto group=std::make_shared<ParticleGroup>();
    group->feed=std::make_shared<ParticleFeed>();group->token=34;group->scene=13;group->count=2;
    group->vsBytes=64;group->psBytes=16;group->stride=solid.stride;
    std::vector<Snapshot> original{sprite(0,false,0),sprite(1,false,0),sprite(2,false,0)};
    std::vector<Snapshot> changed{sprite(0,true,0),sprite(1,true,0),original.back()};
    auto tagged=original;
    tagged[0].particle={group,0};tagged[1].particle={group,1};
    SurfaceMesh mesh;mesh.parts={{0,source}};
    Replay xr({solid},gpu),oracle({solid},gpu);
    auto init=[&](Replay& r,const auto& data) {
        r.native.init(r.gpu.Get(),{solid},mesh,{},true,&data,source);
        r.native.enableSurfaces(true);
        expect(r.native.surfaceMask()==std::vector<uint8_t>({1,1,1}),"Particle fixture rejected");
    };
    init(xr,tagged);
    auto frame=std::make_shared<ParticleFrame>();
    // The report is displaced. The two shader buffers actually belong
    // to the registered origin, delivered AFTER the particle readback.
    frame->camera=camera;frame->camera.position[0]=-.19f;frame->player=feet;
    auto sourceView=DrawCamera::begin();frame->view=sourceView;
    frame->time=1030;frame->ordinal=1;frame->scene=14;
    for(unsigned i=0;i<2;++i) {
        auto fresh=sprite(i,true,.125f);
        ParticleFrame::Row row{};
        row.group=group->token;row.part=i;row.expected=2;
        row.vertex=UINT(frame->geometry.size());
        frame->geometry.insert(frame->geometry.end(),fresh.vb.begin(),fresh.vb.end());
        row.count=UINT(fresh.indices.size());row.index=UINT(frame->geometry.size());
        for(auto k:fresh.indices) {
            frame->geometry.push_back(uint8_t(k));frame->geometry.push_back(uint8_t(k>>8));
        }
        expect(ParticleFrame::valid(frame->geometry.data()+row.index,row.count,4) &&
               !ParticleFrame::valid(frame->geometry.data()+row.index,row.count,2),"Invalid particle bounds");
        while(frame->geometry.size()%4) frame->geometry.push_back(0);
        row.vs=UINT(frame->constants.size());row.ps=row.vs+256;
        frame->constants.resize(row.ps+256);
        std::memcpy(frame->constants.data()+row.vs,fresh.cb.data(),group->vsBytes);
        std::memcpy(frame->constants.data()+row.ps,fresh.material->constants[0].data(),group->psBytes);
        frame->rows.push_back(row);
    }
    auto draw=[&](Replay& r,float shift) {
        Eye eye;eye.position[0]=shift;eye.down=-lens.tanY;eye.up=lens.tanY;
        const float black[4]{};
        auto* c=r.ctx.Get();
        c->ClearRenderTargetView(r.target.Get(),black);
        r.native.draw(c,r.target.Get(),w,h,eye);
        r.native.draw(c,r.target.Get(),w,h,eye,false,true,true,false,nullptr,true);
        c->CopyResource(r.stage.Get(),r.out.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        expect(SUCCEEDED(c->Map(r.stage.Get(),0,D3D11_MAP_READ,0,&map)),"Read late effects");
        Image image(w*h);
        for(unsigned y=0;y<h;++y)
            std::memcpy(&image[y*w],static_cast<const BYTE*>(map.pData)+y*map.RowPitch,w*sizeof(Pixel));
        c->Unmap(r.stage.Get(),0);
        return image;
    };
    auto check=[&](unsigned updates,uint64_t now) {
        init(oracle,updates?changed:original);
        xr.native.animate(xr.ctx.Get(),camera,feet,1000,now);
        for(float eye:{-.032f,.032f}) {
            const auto expected=draw(oracle,eye),actual=draw(xr,eye);
            const auto& count=xr.native.submission();
            expect(count.particleUpdates==updates && count.supplemental==3,"Unexpected effect count");
            expect(!std::memcmp(expected.data(),actual.data(),actual.size()*sizeof(Pixel)),
                   "Moving emission differs from complete stereo frame");
        }
    };
    check(0,1010);
    group->feed->publish(frame);
    auto measured=camera;measured.position[0]=.125f;
    sourceView->publish(measured,true);
    check(2,1040);
    auto incomplete=std::make_shared<ParticleFrame>(*frame);
    incomplete->rows.pop_back();incomplete->ordinal=2;
    expect(!incomplete->match(group->token,1),"Truncated packet looked complete");
    group->feed->publish(incomplete);
    group->feed->publish(frame);
    check(0,1050);
    auto old=std::make_shared<ParticleFrame>(*frame);
    old->ordinal=3;
    group->feed->publish(old);
    check(0,1190);
    std::puts("PASS: both eyes match full particle replay with changing topology, tint, view, expiry and incomplete groups.");
}
