// A desktop camera near the ground looks up through a foreground figure.
// The fixed viewer is elevated and behind it. In the area revealed by
// that displacement we know the exact material/silhouette independently
// of both the desktop depth repair and the native stereo renderer.
void canopy(Renderer& r,const std::filesystem::path& directory) {
    using namespace DirectX;
    constexpr float up=.83f;
    struct Panel { float pad,x,y,z,w,h,u,v; };
    const Panel actor[]{
        {0,0,.806f,2.6f,.273f,.273f,.16f,.5f},
        {0,0,-.22f,2,.37f,.63f,.16f,.5f},
        {0,0,.24f,2,.71f,.16f,.16f,.5f}
    };
    const auto figure=[&](float x,float y,float margin=0.f) {
        float nearest=100.f;
        for(const auto& part:actor)
            if(std::abs(x*part.z/2-part.x)<part.w+margin && std::abs(y*part.z/2-part.y)<part.h+margin)
                nearest=std::min(nearest,part.z);
        return nearest;
    };
    constexpr UINT columns=20,rows=12;
    constexpr uint32_t foreground=0xff0f18e8u,sky=0xffa45121u;
    uint32_t leaves[rows][columns]{};
    // Transparent texels also have green RGB. Drawing a zero-alpha texel
    // as opaque black must never pass simply because it is not green.
    for(UINT y=0;y<rows;++y) for(UINT x=0;x<columns;++x)
        leaves[y][x]=0x0017950bu+(((2*x+y)%5)*0xb00u) + ((x+2*y)%5 ? 0xff000000u:0u);
    auto body=fixture(false);
    std::memcpy(body.material->textures[0]->pixels.data(),&foreground,sizeof foreground);
    body.instances=copyBytes(actor,sizeof(actor));
    auto& c=*body.camera;
    std::vector<uint32_t> colors(width*height);
    for(UINT y=0;y<height;++y) for(UINT x=0;x<width;++x) {
        const float z=figure((float(x)-249.5f)*.008f,(149.5f-y)*.008f);
        const bool front=z<c.zFar;
        const auto texel=leaves[y/25][x/25];
        const bool behind=(texel>>24)!=0;
        colors[y*width+x]=front?foreground:behind?texel:sky;
        c.depth[y*width+x]=front?z/c.zFar:behind?(x<width/2?.16f:.18f):1.f;
    }
    auto leaf=fixture(false);
    leaf.camera=body.camera;
    // A real depth step permits an independent fit of the clip transform.
    const Panel sheet[]{{0,-8.25f,0,16,8,9.6f,.25f,.5f},{0,8.75f,0,18,9,10.8f,.75f,.5f}};
    leaf.instances=copyBytes(sheet,sizeof(sheet));leaf.instanceCount=2;
    leaf.vs->code=compile(R"(
        cbuffer Camera:register(b0) { row_major float4x4 projection; };
        Texture2D<float> field:register(t3);
        struct V { float4 pos:SV_Position; float2 uv:TEXCOORD0; };
        V main(float2 p:POSITION,float3 offset:TEXCOORD1,float2 extent:TEXCOORD2,float2 uv:TEXCOORD3) {
            V v;
            offset.x+=field.Load(int3(0,0,0));
            v.pos=mul(float4(offset+float3(p*extent,0),1),projection);
            v.uv=uv+p*float2(.25,-.5);
            return v;
        })","vs_5_0");
    expect(classifyVertex(leaf.vs->code.data(),leaf.vs->code.size(),&leaf.vs->vertex)==VertexUse::Calibratable,
           "Canopy vertex program");
    auto map=std::make_shared<VertexMap>();map->count=1;
    auto& tex=*(map->mips[0]=std::make_shared<TransientImage>());
    const float shift=.25f;
    tex.w=tex.h=1;tex.format=DXGI_FORMAT_R32_FLOAT;tex.pitch=sizeof(shift);
    tex.pixels=copyBytes(&shift,sizeof(shift));
    leaf.vertexSample=std::make_shared<VertexSample>(VertexSample{map,{}});
    auto& material=*leaf.material;
    material.program->code=compile(R"(
        Texture2D<float4> a:register(t0); SamplerState p:register(s0);
        float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            float4 result=a.Sample(p,uv);clip(result.a-.5);return result;
        })","ps_5_0");
    auto& image=*material.textures[0];
    image.w=columns;image.h=rows;image.pitch=sizeof(leaves[0]);
    image.pixels=copyBytes(leaves,sizeof(leaves));
    const auto input=[&](DXGI_FORMAT format,const void* data) {
        D3D11_TEXTURE2D_DESC t{};
        t.Width=width;t.Height=height;t.MipLevels=t.ArraySize=t.SampleDesc.Count=1;
        t.Format=format;t.BindFlags=D3D11_BIND_SHADER_RESOURCE;t.Usage=D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA src{data,width*4,0};
        ComPtr<ID3D11Texture2D> resource;
        ComPtr<ID3D11ShaderResourceView> view;
        expect(SUCCEEDED(r.device->CreateTexture2D(&t,&src,&resource)) &&
               SUCCEEDED(r.device->CreateShaderResourceView(resource.Get(),nullptr,&view)),"Canopy input");
        return view;
    };
    Sample frame;
    frame.info.width=width;frame.info.height=height;frame.info.zFar=c.zFar;frame.info.lens=c.lens;
    frame.info.camera.front[1]=std::sin(up);frame.info.camera.front[2]=std::cos(up);
    frame.info.camera.up[1]=std::cos(up);frame.info.camera.up[2]=-std::sin(up);
    frame.info.capturedMs=1000;frame.separated=true;
    frame.depth=input(DXGI_FORMAT_R32_FLOAT,c.depth.data());
    frame.world=input(DXGI_FORMAT_R8G8B8A8_UNORM,colors.data());
    auto* ctx=r.ctx.Get();
    auto* target=r.target.Get();
    // Only the standalone synthetic test can export its own pixel data.
    // Each raw file is 500x300 RGBA8, with alternating L/R eye frames.
    if(!directory.empty()) {
        expect(std::filesystem::create_directory(directory),"Use a new canopy output directory");
        std::ofstream flat(directory/"source.rgba",std::ios::binary);
        flat.write(reinterpret_cast<const char*>(colors.data()),colors.size()*sizeof(uint32_t));
        expect(bool(flat.flush()),"Could not write synthetic source");
        // Store optical centres in pixel-edge coordinates. The raw L/R
        // rectangles are asymmetric, so centring both on pixel 250 would
        // add about 84 pixels of false disparity to a flat comparison.
        std::ofstream axes(directory/"axes.tsv");
        for(const auto& lens:audit::frameLenses)
            axes<<-double(width)*lens.left/(lens.right-lens.left)<<'\t'
                <<height*double(lens.up)/(lens.up-lens.down)<<'\n';
        expect(bool(axes.flush()),"Could not write synthetic optical centres");
    }
    LitStereo lit;lit.init(r.device.Get());
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=width;desc.Height=height;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_R32_FLOAT;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> depth;
    expect(SUCCEEDED(r.device->CreateTexture2D(&desc,nullptr,&depth)),"Canopy depth staging");
    auto depthRead=[&] {
        std::vector<float> result(width*height);
        ComPtr<ID3D11Resource> resource;
        r.native.depthView()->GetResource(&resource);
        ctx->CopyResource(depth.Get(),resource.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        expect(SUCCEEDED(ctx->Map(depth.Get(),0,D3D11_MAP_READ,0,&m)),"Inspect canopy depth");
        for(UINT y=0;y<height;++y)
            std::memcpy(&result[y*width],static_cast<const BYTE*>(m.pData)+y*m.RowPitch,width*sizeof(float));
        ctx->Unmap(depth.Get(),0);
        return result;
    };
    auto read=[&]() {
        std::vector<uint32_t> out(width*height);
        ctx->CopyResource(r.staging.Get(),r.color.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        expect(SUCCEEDED(ctx->Map(r.staging.Get(),0,D3D11_MAP_READ,0,&m)),"Inspect canopy");
        for(UINT y=0;y<height;++y)
            std::memcpy(&out[y*width],static_cast<const BYTE*>(m.pData)+y*m.RowPitch,width*4);
        ctx->Unmap(r.staging.Get(),0);
        return out;
    };
    // Identical optical axis and sources. The control permits only desktop
    // reconstruction of the leaves. Then run both input organizations.
    for(unsigned layout:{0u,1u,2u}) {
        const bool restored=layout!=0;
        std::ofstream output;
        if(!directory.empty())
            output.open(directory/(layout==2?"split.rgba":restored?"native.rgba":"control.rgba"),std::ios::binary);
        SurfaceMesh mesh;
        std::vector<Snapshot> batch{body};
        if(restored) batch.push_back(leaf);
        if(layout==2) {
            auto& draw=batch.back();
            draw.splitVertices=draw.transientGeometry=true;
            draw.instanceCount=1;
            for(auto& a:draw.layout) a.step=0;
            draw.vb.insert(draw.vb.end(),leaf.vb.begin(),leaf.vb.end());
            for(auto i:leaf.indices) draw.indices.push_back(i+4);
            Panel positions[8];
            for(unsigned i=0;i<8;++i) positions[i]=sheet[i/4];
            draw.instances=copyBytes(positions,sizeof positions);
        }
        auto report=replaySnapshots(batch,&mesh);
        if(mesh.parts.size()!=batch.size()) std::puts(report.c_str());
        expect(mesh.parts.size()==batch.size(),"Canopy calibration");
        r.native.init(r.device.Get(),batch,mesh);
        expect(r.native.count()==batch.size() && !r.native.failed(),"Canopy submission");
        ++frame.info.sequence;
        expect(lit.measureReference(ctx,target,width,height,frame,[&](auto* rt,const Eye& original) {
            return r.native.drawReference(ctx,rt,width,height,original,nullptr);
        }),"Missing desktop reference");
        unsigned revealed=0,missing=0,gaps=0,filled=0,covered=0,painted=0,front=0,lost=0,moved=0;
        unsigned depthErrors=0;
        for(int k=0;k<12;++k) for(unsigned side:{0u,1u}) {
            const float phase=XM_2PI*float(k)/12;
            const auto lens=audit::frameLenses[side];
            Eye eye{};
            eye.left=lens.left;eye.right=lens.right;eye.up=lens.up;eye.down=lens.down;
            eye.position[0]=lens.x;
            eye.position[1]=6.5f*std::sin(up)+2.1f*std::cos(up);
            eye.position[2]=6.5f*std::cos(up)-2.1f*std::sin(up);
            const auto q=XMQuaternionRotationRollPitchYaw(.09f*std::cos(phase),.13f*std::sin(phase),0);
            XMFLOAT4 orientation;
            XMStoreFloat4(&orientation,q);
            std::memcpy(eye.orientation,&orientation,sizeof(orientation));
            r.native.drawEye(ctx,target,width,height,eye,false,false,nullptr);
            auto raw=read();
            const auto depthValues=depthRead();
            expect(lit.draw(ctx,target,width,height,eye,frame,r.native.depthView(),true,false,true,false,true,
                            r.native.walkingDepth(),true,side) && lit.denseActive(),"Canopy eye recovery");
            const auto final=read();
            if(!directory.empty()) {
                output.write(reinterpret_cast<const char*>(final.data()),final.size()*sizeof(uint32_t));
                expect(bool(output.flush()),"Could not write synthetic eye");
            }
            const auto visible=[](uint32_t p) {return ((p>>8)&255)>120 && ((p>>8)&255)>2*(p&255) &&
                                                      ((p>>8)&255)>2*((p>>16)&255);};
            for(UINT y=0;y<height;++y) for(UINT x=0;x<width;++x) {
                const float sx=lens.left+(x+.5f)*(lens.right-lens.left)/width;
                const float sy=lens.up-(y+.5f)*(lens.up-lens.down)/height;
                XMFLOAT3 ray;
                XMStoreFloat3(&ray,XMVector3Rotate(XMVectorSet(sx,sy,-1,0),q));
                float edge=100.f;
                for(const auto& part:actor) {
                    const float t=-(part.z+eye.position[2])/ray.z;
                    const float dx=std::abs(eye.position[0]+t*ray.x-part.x)-part.w;
                    const float dy=std::abs(eye.position[1]+t*ray.y-part.y)-part.h;
                    edge=std::min(edge,std::max(dx,dy));
                }
                const auto i=y*width+x;
                if(edge<-.04f) {
                    ++front;
                    lost+=((final[i]&255)<120 || (final[i]&255)<2*((final[i]>>8)&255));
                }
                if(edge<.06f) continue;
                const float z=eye.position[0]-(16+eye.position[2])*ray.x/ray.z<0 ? 16.f:18.f;
                const float farT=-(z+eye.position[2])/ray.z;
                const float u=.5f+(eye.position[0]+farT*ray.x)/(2*z);
                const float v=.5f-(eye.position[1]+farT*ray.y)/(1.2f*z);
                if(u<.03f || v<.03f || u>=.97f || v>=.97f) continue;
                // Exclude the few edge texels that round differently at
                // source and eye resolution. No other mask uses eye RGB.
                const float a=u*columns,b=v*rows;
                if(std::abs(a-std::round(a))<.12f || std::abs(b-std::round(b))<.12f) continue;
                const bool behind=figure((u-.5f)*4,(.5f-v)*2.4f,-.04f)<16;
                const bool clear=figure((u-.5f)*4,(.5f-v)*2.4f,.04f)>16;
                const bool opaque=(leaves[UINT(b)][UINT(a)]>>24)!=0;
                const float depthExpected=opaque && restored?.08f/farT:0.f;
                depthErrors+=!(std::abs(depthValues[i]-depthExpected)<.00001f);
                if(!opaque) {
                    ++gaps;filled+=visible(final[i]);
                } else if(behind) {
                    ++revealed;missing+=!visible(final[i]);moved+=!visible(raw[i]);
                } else if(clear) {
                    ++covered;painted+=visible(final[i]);
                }
            }
        }
        std::printf("Canopy %s. Hidden leaves missing %u/%u before repair, %u after. Clear leaves %u/%u, "
                    "filled openings %u/%u, lost figure %u/%u.\n",layout==2?"split":restored?"native":"control",moved,revealed,
                    missing,painted,covered,filled,gaps,lost,front);
        expect(revealed>4000 && gaps>4000 && front>2000 && covered>10000,"No exposed silhouette control");
        if(depthErrors) std::printf("Incorrect canopy depth %u\n",depthErrors);
        expect(!depthErrors,"Wrong depth through the holes or on the foliage");
        expect(!lost && !filled,"Foliage occluded a real sky gap or a foreground figure");
        if(restored) expect(!missing && !moved && covered==painted,"Native leaves masked by desktop figure");
        else expect(missing>revealed*9/10 && painted>covered/2,"Control did not reproduce a silhouette");
    }
}
