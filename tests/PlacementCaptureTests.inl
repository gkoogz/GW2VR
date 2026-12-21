// Called by the test-only DrawBatch friend. Feed identical geometry through
// ordinary and instanced D3D11 submissions. Compare the original raster with
// the exact bytes and declaration that the XR renderer receives.
static void placementCapture(ID3D11Device* gpu=nullptr) {
    using namespace drawfixture;
    using Microsoft::WRL::ComPtr;
    Fixture f(gpu);
    const auto ctx=f.ctx.Get();
    auto verts=compile(R"(
        cbuffer View:register(b0){row_major float4x4 projection;};
        struct V { float4 p:SV_Position; float mask:TEXCOORD; };
        V main(float3 p:POSITION,float3 move:TEXCOORD0,float mask:TEXCOORD1) {
            V v; v.p=mul(float4(p+move,1),projection); v.mask=mask; return v;
        })","vs_5_0");
    auto pixels=compile(R"(
        float main(float4 p:SV_Position,float mask:TEXCOORD):SV_Target {
            clip(mask-.1); clip(frac(p.x*.112+p.y*.061)-.35); return mask;
        })","ps_5_0");
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    expect(SUCCEEDED(f.device->CreateVertexShader(verts->GetBufferPointer(),verts->GetBufferSize(),nullptr,&vs)) &&
           SUCCEEDED(f.device->CreatePixelShader(pixels->GetBufferPointer(),pixels->GetBufferSize(),nullptr,&ps)),
           "Placement shader creation");
    ctx->VSSetShader(vs.Get(),nullptr,0);
    ctx->PSSetShader(ps.Get(),nullptr,0);
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=width;desc.Height=height;desc.MipLevels=desc.SampleDesc.Count=desc.ArraySize=1;
    desc.Format=DXGI_FORMAT_R32_FLOAT;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> read;
    ComPtr<ID3D11Resource> target;
    f.target->GetResource(&target);
    expect(SUCCEEDED(f.device->CreateTexture2D(&desc,nullptr,&read)),"Placement readback");
    const auto raster=[&]() {
        ctx->CopyResource(read.Get(),target.Get());
        std::vector<float> values(width*height);
        D3D11_MAPPED_SUBRESOURCE m{};
        expect(SUCCEEDED(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&m)),"Read placement image");
        for(UINT y=0;y<height;++y)
            std::memcpy(&values[width*y],static_cast<const BYTE*>(m.pData)+y*m.RowPitch,width*sizeof(float));
        ctx->Unmap(read.Get(),0);
        return values;
    };
    const float rows[3][4]={{99,99,99,0},{.18f,.09f,.25f,.625f},{.24f,.32f,.5f,.375f}};
    const UINT row=sizeof(rows[0]);
    auto stream=f.buffer(D3D11_BIND_VERTEX_BUFFER,sizeof(rows),rows);
    // One value per vertex, with three leading records before the first
    // referenced vertex. The per-vertex input can be shorter than slot 0.
    std::array<std::array<float,4>,51> split{};
    for(unsigned i=3;i<split.size();++i)
        split[i]={float(int(i%4)-2)*.023f,float(i%3)*.013f,.005f*i,(i/4)%2?.625f:.375f};
    auto varying=f.buffer(D3D11_BIND_VERTEX_BUFFER,sizeof(split),split.data());
    const float clear[4]{};
    const auto run=[&](D3D11_INPUT_CLASSIFICATION cls,UINT rate,UINT step,UINT offset,UINT copies,
                       UINT first,bool accept,bool bound=true,bool companion=false) {
        auto batch=std::make_unique<DrawBatch>();
        const D3D11_INPUT_ELEMENT_DESC fields[]{
            element,{"TEXCOORD",0,DXGI_FORMAT_R32G32B32_FLOAT,1,0,cls,rate},
            {"TEXCOORD",1,DXGI_FORMAT_R32_FLOAT,1,D3D11_APPEND_ALIGNED_ELEMENT,cls,rate}};
        ComPtr<ID3D11InputLayout> layout;
        expect(SUCCEEDED(f.device->CreateInputLayout(fields,3,verts->GetBufferPointer(),verts->GetBufferSize(),&layout)),
               "Placement declaration invalid");
        batch->program(vs.Get(),verts->GetBufferPointer(),verts->GetBufferSize());
        batch->layout(layout.Get(),fields,3);
        expect(batch->arm(f.device.Get()),"Placement capture not armed");
        ctx->IASetInputLayout(layout.Get());
        ctx->IASetIndexBuffer(f.indices.Get(),DXGI_FORMAT_R16_UINT,2);
        ctx->IASetVertexBuffers(0,1,f.vertices.GetAddressOf(),&stride,&stride);
        auto* vb=bound?(companion?varying.Get():stream.Get()):nullptr;
        ctx->IASetVertexBuffers(1,1,&vb,&step,&offset);
        batch->sample(ctx,vs.Get(),fixtureCount,3,1,copies,first);
        if(!accept) {
            expect(batch->work_.empty(),"Unsafe placement was staged");
            return;
        }
        expect(batch->work_.size()==1,companion?"Missing draw with two per-vertex streams":
               "Missing ordinary draw with a bound placement record");
        ctx->ClearRenderTargetView(f.target.Get(),clear);
        if(copies) ctx->DrawIndexedInstanced(fixtureCount,copies,3,1,first);
        else ctx->DrawIndexed(fixtureCount,3,1);
        const auto original=raster();
        if(companion) {
            expect(std::count_if(original.begin(),original.end(),[](float q){return q>.38f && q<.62f;})>100,
                   "Second stream did not vary across the original triangles");
        } else expect(std::count(original.begin(),original.end(),.625f)>100,"Original cutout mesh invisible");
        // Reuse the dynamic source before unpacking. Its first row was a
        // sentinel, so both the physical draw and the snapshot must skip it.
        const float reset[3][4]{};
        ctx->UpdateSubresource(stream.Get(),0,nullptr,reset,0,0);
        std::array<std::array<float,4>,51> empty{};
        if(companion) ctx->UpdateSubresource(varying.Get(),0,nullptr,empty.data(),0,0);
        f.waitHost();
        auto& pending=batch->work_[0];
        std::vector<Snapshot> draws{pending.draw};
        std::vector<GeometryPages::Slice> slices{pending.slice};
        batch->pages_.map(ctx);
        const auto bad=batch->pages_.resolve(draws,slices,batch->indices_);
        batch->pages_.unmap(ctx,batch->pool_);
        batch->indices_.finish(draws);
        expect(!bad && draws.size()==1,"Placement bytes were lost in readback");
        const auto& d=draws[0];
        expect(CalibrationCache::validStreams(d) && d.instanceCount==std::max(1u,copies) &&
               d.instanceStride==row,"Incorrect secondary stream");
        if(companion) {
            expect(d.instances.size()==48*row && !std::memcmp(d.instances.data(),split[3].data(),48*row),
                   "Vertex buffer offsets or index minimum do not match");
            auto broken=d;
            broken.instances.resize(broken.instances.size()-row);
            expect(!CalibrationCache::validStreams(broken),"Mismatched per-vertex lengths");
        } else expect(!std::memcmp(d.instances.data(),rows[1],row),"Incorrect placement rebase");
        auto vertex=f.buffer(D3D11_BIND_VERTEX_BUFFER,UINT(d.vb.size()),d.vb.data());
        auto index=f.buffer(D3D11_BIND_INDEX_BUFFER,UINT(d.indices.size()*4),d.indices.data());
        auto inst=f.buffer(D3D11_BIND_VERTEX_BUFFER,UINT(d.instances.size()),d.instances.data());
        ComPtr<ID3D11InputLayout> normalized;
        expect(SUCCEEDED(VertexInput::create(f.device.Get(),d,&normalized)),"Recreate placement input");
        ID3D11Buffer* inputs[]{vertex.Get(),inst.Get()};
        const UINT strides[]{d.stride,d.instanceStride},offsets[2]{};
        ctx->IASetInputLayout(normalized.Get());
        ctx->IASetIndexBuffer(index.Get(),DXGI_FORMAT_R32_UINT,0);
        ctx->IASetVertexBuffers(0,2,inputs,strides,offsets);
        ctx->ClearRenderTargetView(f.target.Get(),clear);
        ctx->DrawIndexedInstanced(UINT(d.indices.size()),d.instanceCount,0,0,0);
        expect(raster()==original,"Replayed cutout coverage or displacement differs from D3D11");
        ctx->UpdateSubresource(stream.Get(),0,nullptr,rows,0,0);
        if(companion) ctx->UpdateSubresource(varying.Get(),0,nullptr,split.data(),0,0);
    };
    constexpr auto instance=D3D11_INPUT_PER_INSTANCE_DATA,vertex=D3D11_INPUT_PER_VERTEX_DATA;
    run(instance,1,row,0,2,1,true);
    run(instance,1,row,row,0,0,true);
    run(instance,1,0,row,0,0,true);
    run(instance,0,0,row,0,0,true);
    run(instance,0,row,row,0,0,true);
    run(vertex,0,0,row,0,0,true);
    run(instance,1,row,row,0,0,false,false);
    run(instance,1,row,sizeof(rows)-4,0,0,false);
    run(instance,1,row,0,2,UINT_MAX,false);
    run(instance,0,row,row,2,0,false);
    run(vertex,0,row,row,0,0,false);
    run(vertex,0,0,sizeof(rows)-4,0,0,false);
    run(instance,1,0,row,2,0,false);
    run(instance,1,4,row,0,0,false);
    run(vertex,0,row,row,0,0,true,true,true);
    run(vertex,0,row,row,1,0,true,true,true);
    std::puts("Secondary input dispatch 8 exact raster matches, 8 unsupported ranges or layouts rejected.");
}
