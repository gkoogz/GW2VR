// Sample an explicit LOD from a partial texture view. The expected
// displacement cancels a deliberate shift in the vertex stream. A null
// resource, wrong sampler, base mip or first level moves all three panels.
void positionTextures(Renderer& dst) {
    Renderer src(dst.driver);
    expect(src.device!=nullptr,"Missing source device");
    auto draw=fixture(false);
    draw.vs->code=compile(R"(
        cbuffer Camera:register(b0) { row_major float4x4 projection; };
        Texture2D<float> field:register(t3);
        SamplerState tile:register(s2);
        struct V { float4 position:SV_Position; float2 uv:TEXCOORD0; };
        V main(float2 corner:POSITION,float3 offset:TEXCOORD1,float2 extent:TEXCOORD2,float2 uv:TEXCOORD3) {
            V v;
            float dx=field.SampleLevel(tile,float2(1.25f,.25f),1);
            v.position=mul(float4(offset+float3(corner*extent,0)+float3(dx-.5,0,0),1),projection);
            v.uv=uv;
            return v;
        })","vs_5_0");
    auto& slots=draw.vs->vertex;
    expect(classifyVertex(draw.vs->code.data(),draw.vs->code.size(),&slots)==VertexUse::Calibratable &&
           slots.resource==4 && slots.sampler==3,"Texture VS declaration lost its binding");
    auto invalid=[](const char* hlsl) {
        auto code=compile(hlsl,"vs_5_0");
        VertexRead slots;
        expect(classifyVertex(code.data(),code.size(),&slots)==VertexUse::Unsupported && !slots.active(),
               "Out-of-contract shader admitted");
    };
    invalid("cbuffer C:register(b0){float4 offset;}; Texture2D<float4> a,b;"
            "float4 main(float4 p:POSITION):SV_Position{return p+offset+a.Load(0)+b.Load(0);}");
    invalid("cbuffer C:register(b0){float4 offset;}; Texture2DArray<float4> a;"
            "float4 main(float4 p:POSITION):SV_Position{return p+offset+a.Load(0);}");
    invalid("cbuffer C:register(b0){float4 offset;}; Texture2D<float4> a;"
            "float4 main(float4 p:POSITION,uint i:SV_InstanceID):SV_Position{return p+offset+a.Load(int3(i,0,0));}");
    invalid("cbuffer C:register(b0){float4 offset;}; Texture2D<float4> a:register(t17);"
            "float4 main(float4 p:POSITION):SV_Position{return p+offset+a.Load(0);}");
    auto capture=std::make_unique<MaterialCapture>();
    const auto ctx=src.ctx.Get();
    expect(!capture->vertex(ctx,slots),"Missing vertex texture admitted");
    D3D11_TEXTURE2D_DESC tex{};
    tex.Width=tex.Height=8;tex.MipLevels=4;tex.ArraySize=tex.SampleDesc.Count=1;
    tex.BindFlags=D3D11_BIND_SHADER_RESOURCE;tex.Usage=D3D11_USAGE_IMMUTABLE;tex.Format=DXGI_FORMAT_R32_FLOAT;
    float a[64]{},b[16]{},c[4]{.5f,1.f,0.f,0.f},d[1]{};
    D3D11_SUBRESOURCE_DATA data[]={{a,32,0},{b,16,0},{c,8,0},{d,4,0}};
    ComPtr<ID3D11Texture2D> image;
    ComPtr<ID3D11ShaderResourceView> view;
    D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
    desc.Format=tex.Format;desc.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;desc.Texture2D={1,2};
    expect(SUCCEEDED(src.device->CreateTexture2D(&tex,data,&image)) &&
           SUCCEEDED(src.device->CreateShaderResourceView(image.Get(),&desc,&view)),"Vertex texture fixture");
    ctx->VSSetShaderResources(3,1,view.GetAddressOf());
    expect(!capture->vertex(ctx,slots),"Missing vertex sampler accepted");
    auto sampler=draw.material->samplers[0];
    sampler.AddressU=D3D11_TEXTURE_ADDRESS_WRAP;
    ComPtr<ID3D11SamplerState> state;
    expect(SUCCEEDED(src.device->CreateSamplerState(&sampler,&state)),"Position sampler");
    ctx->VSSetSamplers(2,1,state.GetAddressOf());
    draw.vertexSample=capture->vertex(ctx,slots);
    expect(draw.vertexSample && !draw.vertexSample->map->valid(),"Incomplete vertex texture became drawable");
    auto second=capture->vertex(ctx,slots);
    expect(second && draw.vertexSample->map==second->map,"Repeated immutable view copied twice");
    auto wait=[&]() {
        D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        ComPtr<ID3D11Query> done;
        expect(SUCCEEDED(src.device->CreateQuery(&q,&done)),"Position input fence");
        ctx->End(done.Get());ctx->Flush();
        const auto start=GetTickCount64();
        while(ctx->GetData(done.Get(),nullptr,0,0)==S_FALSE) {
            expect(GetTickCount64()-start<5000,"Position input timeout");
            Sleep(1);
        }
        // The event alone does not guarantee a mappable texture. Simulate
        // later host polls with the original source already overwritten.
        capture->mapReadback(ctx);
        unsigned later=0;
        while(!capture->retryBusy(ctx)) {
            expect(GetTickCount64()-start<5000,"Position staging timeout");
            ++later;
            Sleep(1);
        }
        if(later) std::printf("Position transfer observed actual busy texture across %u later polls.\n",later);
        capture->copyReadback();
        capture->unmapReadback(ctx);
    };
    wait();
    expect(draw.vertexSample->map->valid() && draw.vertexSample->map->count==2 &&
           draw.vertexSample->map->mips[0]->w==4 && draw.vertexSample->map->mips[1]->w==2 &&
           !std::memcmp(draw.vertexSample->map->mips[1]->pixels.data(),c,sizeof(c)),"Lost a map subresource");
    SurfaceMesh mesh;
    const auto report=replaySnapshots({draw},&mesh);
    if(mesh.parts.size()!=1) std::puts(report.c_str());
    expect(mesh.parts.size()==1 && mesh.vertices.size()==18,"Displaced vertex calibration");
    for(const auto& p:mesh.vertices)
        if(std::abs(p.z-2)<.001f) expect(std::abs(std::abs(p.x)-.32f)<.003f,"Calibration ignored displacement");
    dst.native.init(dst.device.Get(),{draw},mesh);
    expect(dst.native.count()==1 && !dst.native.failed(),"Texture-dependent vertex replay omitted");
    dst.verify(-1);dst.verify(1);
    ComPtr<ID3D11ShaderResourceView> residue;
    ComPtr<ID3D11SamplerState> remaining;
    dst.ctx->VSGetShaderResources(3,1,&residue);
    dst.ctx->VSGetSamplers(2,1,&remaining);
    expect(!residue && !remaining,"Vertex bindings leaked across eyes");
    auto missing=draw;missing.vertexSample.reset();
    dst.native.init(dst.device.Get(),{missing},mesh);
    expect(!dst.native.count(),"Missing position input used a previous map");
    replaySnapshots({missing},&mesh);
    expect(mesh.parts.empty(),"WARP calibrated unbound position texture");
    capture->nextFrame();
    // Single-level writable textures may change in the middle of a pass.
    tex.Width=tex.Height=2;tex.MipLevels=1;tex.Usage=D3D11_USAGE_DEFAULT;
    image.Reset();view.Reset();
    expect(SUCCEEDED(src.device->CreateTexture2D(&tex,data+2,&image)) &&
           SUCCEEDED(src.device->CreateShaderResourceView(image.Get(),nullptr,&view)),"Updated position fixture");
    ctx->VSSetShaderResources(3,1,view.GetAddressOf());
    auto first=capture->vertex(ctx,slots);
    ctx->UpdateSubresource(image.Get(),0,nullptr,b,8,0);
    auto next=capture->vertex(ctx,slots);
    wait();
    expect(first && next && first->map->valid() && next->map->valid(),"Writable position input missing");
    expect(first->map!=next->map && !std::memcmp(first->map->mips[0]->pixels.data(),c,sizeof c) &&
           !std::memcmp(next->map->mips[0]->pixels.data(),b,sizeof c),"Writable position map reused across changes");
    // DEFAULT still permits UpdateSubresource even with a shader-only
    // bind mask, no CPU access flags and a complete authored mip chain.
    capture->nextFrame();
    tex.Width=tex.Height=8;tex.MipLevels=4;
    image.Reset();view.Reset();
    expect(SUCCEEDED(src.device->CreateTexture2D(&tex,data,&image)) &&
           SUCCEEDED(src.device->CreateShaderResourceView(image.Get(),&desc,&view)),"Mutable mip-chain fixture");
    ctx->VSSetShaderResources(3,1,view.GetAddressOf());
    first=capture->vertex(ctx,slots);
    ctx->UpdateSubresource(image.Get(),2,nullptr,b,8,0);
    next=capture->vertex(ctx,slots);
    wait();
    expect(first && next && first->map->valid() && next->map->valid(),"Writable mip-chain input missing");
    expect(!std::memcmp(first->map->mips[1]->pixels.data(),c,sizeof c) &&
           !std::memcmp(next->map->mips[1]->pixels.data(),b,sizeof c) &&
           first->map->mips[0]->pixels==next->map->mips[0]->pixels,"Stale position mip across updates");
    VertexMapCache cache;
    auto gpu=cache.upload(dst.device.Get(),first->map);
    auto clone=std::make_shared<VertexMap>(*first->map);
    clone->mips[0]=std::make_shared<TransientImage>(*clone->mips[0]);
    expect(gpu && cache.upload(dst.device.Get(),clone)==gpu,"Identical map uploaded twice");
    // Deliberately collide on dimensions and the sparse lookup bytes.
    clone->mips[0]->pixels[3]^=1;
    const auto other=cache.upload(dst.device.Get(),clone);
    expect(other && other!=gpu,"A key collision aliased a different position input");
    expect(!CalibrationCache::validStreams(missing),"Refresh accepted absent displacement input");
    // The desktop populates a two-channel displacement field in a prior
    // pass, then reuses the same view for more than one group of meshes.
    // Force the per-draw versions to differ visibly. Calibration must
    // still see the first version after the original has changed.
    capture->nextFrame();
    tex.Width=tex.Height=512;tex.MipLevels=1;
    tex.Format=DXGI_FORMAT_R16G16_FLOAT;
    tex.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
    image.Reset();view.Reset();
    ComPtr<ID3D11RenderTargetView> generated;
    expect(SUCCEEDED(src.device->CreateTexture2D(&tex,nullptr,&image)) &&
           SUCCEEDED(src.device->CreateRenderTargetView(image.Get(),nullptr,&generated)) &&
           SUCCEEDED(src.device->CreateShaderResourceView(image.Get(),nullptr,&view)),"Generated position input");
    auto write=[&](float dx) {
        const float clear[]{dx,1,0,0};
        ctx->ClearRenderTargetView(generated.Get(),clear);
        ctx->VSSetShaderResources(3,1,view.GetAddressOf());
    };
    write(.5f);
    draw.vertexSample=capture->vertex(ctx,slots);
    write(.0f);
    wait();
    expect(CalibrationCache::validStreams(draw),"Calibration lost a generated vertex field");
    replaySnapshots({draw},&mesh);
    expect(mesh.parts.size()==1 && mesh.vertices.size()==18,"Lost displaced calibration geometry");
    dst.native.init(dst.device.Get(),{draw},mesh);
    dst.verify(-1);dst.verify(1);
    capture->nextFrame();
    write(.5f);
    auto original=draw,changed=draw;
    original.vertexSample=capture->vertex(ctx,slots,true);
    expect(!CalibrationCache::validStreams(original),"Unpublished field marked ready");
    write(.0f);
    changed.vertexSample=capture->vertex(ctx,slots,true);
    write(1.f);
    wait();
    expect(CalibrationCache::validStreams(original) && CalibrationCache::validStreams(changed) &&
           draw.vertexSample->generated && original.vertexSample->generated && changed.vertexSample->generated &&
           original.vertexSample->field && changed.vertexSample->field &&
           original.vertexSample->field!=changed.vertexSample->field &&
           !original.vertexSample->map && !changed.vertexSample->map,"Reused or staged a changing GPU field");
    scenery::Evidence evidence;
    capture->detailEvidence(evidence);
    expect(evidence.inputs.position.shared==2 && evidence.inputs.position.sharedKiB==2048 &&
           evidence.inputs.kiB==2048 && !evidence.inputs.positionBudget,"Field transfer accounting");
    BlockReader reader;
    auto imported=NativeStereo::acquireLights(dst.device.Get(),dst.ctx.Get(),{original,changed},nullptr,&reader);
    expect(imported.blocks.tiles.size()==2 && !imported.blocks.failures,"Missing private vertex field");
    // Use the same sampler and calibrated mesh with both versions. The
    // near panel must shift by 0.5 m / 2 m * 250 px between updates.
    dst.native.init(dst.device.Get(),{original},mesh,imported);
    dst.verify(-1);dst.verify(1);
    expect(dst.native.primaryBytes()>=(1u<<20),"Position memory not charged");
    dst.native.init(dst.device.Get(),{changed},mesh,std::move(imported));
    for(int side:{-1,1}) {
        const auto row=dst.scan(dst.native,side);
        expect(row[188-4*side]==green && row[250-4*side]!=green,"Previous version reused after a GPU write");
    }
    dst.native.init(dst.device.Get(),{original},mesh);
    expect(!dst.native.count(),"Missing GPU lease silently reused the previous field");
    std::puts("PASS: generated field calibration and two distinct versions in both eyes.");
    std::puts("PASS: vertex texture subview, LOD, sampler, calibration, stereo, isolation and mutation.");
}
