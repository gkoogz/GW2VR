// Compare direct loads and filtered shadow lookups after the producer
// has already repurposed the source D24S8. No captured game assets.
void scalarShadow(Device& game,Device& eyes,UINT side) {
    if(!ShadowDepth::supported(game.gpu.Get()) || !ShadowDepth::supported(eyes.gpu.Get())) {
        std::puts("Comparison texture export unavailable on this device.");
        return;
    }
    std::vector<UINT> pattern(size_t(side)*side);
    for(UINT i=0;i<pattern.size();++i)pattern[i]=(i*2654435761u)^(i>>2);
    pattern[0]=0;pattern[1]=~0u;
    D3D11_SUBRESOURCE_DATA data{pattern.data(),side*4,0};
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=side;
    d.Format=DXGI_FORMAT_R24G8_TYPELESS;
    d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
    d.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> src,original;
    check(game.gpu->CreateTexture2D(&d,&data,&src),"Shadow source");
    check(eyes.gpu->CreateTexture2D(&d,&data,&original),"Shadow control");
    ShadowDepth frozen;
    expect(!frozen.snapshot(game.ctx.Get(),original.Get()),"Foreign shadow accepted");
    expect(frozen.snapshot(game.ctx.Get(),src.Get()),"Shadow snapshot rejected");
    D3D11_DEPTH_STENCIL_VIEW_DESC ds{};
    ds.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;ds.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
    ComPtr<ID3D11DepthStencilView> clear;
    check(game.gpu->CreateDepthStencilView(src.Get(),&ds,&clear),"Light depth view");
    game.ctx->ClearDepthStencilView(clear.Get(),D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,.75f,0);
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;sv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
    sv.Texture2D.MipLevels=1;
    ComPtr<ID3D11ShaderResourceView> oldView,control,after;
    check(game.gpu->CreateShaderResourceView(src.Get(),&sv,&oldView),"Old shader binding");
    check(eyes.gpu->CreateShaderResourceView(original.Get(),&sv,&control),"Depth control");
    game.ctx->CSSetShaderResources(0,1,oldView.GetAddressOf());
    expect(!frozen.convert(eyes.ctx.Get()),"Converted on the wrong context");
    auto* scalar=frozen.convert(game.ctx.Get());
    game.ctx->CSGetShaderResources(0,1,&after);
    expect(after.Get()==oldView.Get(),"Compute texture lost at the world boundary");
    ID3D11ShaderResourceView* nulls[2]{};
    game.ctx->CSSetShaderResources(0,1,nulls);
    LightPublisher exporter;
    auto ticket=exporter.publish(game.ctx.Get(),scalar,DXGI_FORMAT_R32_FLOAT);
    if(!ticket && test::hardware(game.gpu.Get())) {
        std::puts("This adapter needs the staging fallback.");
        return;
    }
    expect(ticket!=nullptr,"No shared shadow export");
    game.fence();
    LightReader reader;
    expect(!reader.open(eyes.gpu.Get(),ticket,side,side) &&
           reader.open(eyes.gpu.Get(),ticket,side,side,DXGI_FORMAT_R32_FLOAT) &&
           reader.copy(eyes.ctx.Get()),"Comparison import failed");
    const auto result=reader.view();
    expect(result && result->srv,"No private comparison map");
    static const char shader[]=R"(
        Texture2D<float> a:register(t0);
        Texture2D<float> b:register(t1);
        SamplerComparisonState cmp:register(s0);
        RWStructuredBuffer<uint> errors:register(u0);
        [numthreads(16,16,1)]
        void main(uint3 p:SV_DispatchThreadID) {
            uint w,h;a.GetDimensions(w,h);
            if(p.x>=w||p.y>=h)return;
            float x=a.Load(int3(p.xy,0)),y=b.Load(int3(p.xy,0));
            if(asuint(x)!=asuint(y))InterlockedAdd(errors[0],1);
            float2 uv=(p.xy+float2(.375,.785))/float2(w,h);
            float r=frac((p.x*21+p.y*139)*.000793);
            float z=a.SampleCmpLevelZero(cmp,uv,r);
            float t=b.SampleCmpLevelZero(cmp,uv,r);
            if(abs(z-t)>.00001)InterlockedAdd(errors[1],1);
            if(abs(z-t)>.01)InterlockedAdd(errors[2],1);
        })";
    ComPtr<ID3DBlob> compiled;
    check(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"main","cs_5_0",0,0,
                     &compiled,nullptr),"Comparison validation program");
    ComPtr<ID3D11ComputeShader> program;
    check(eyes.gpu->CreateComputeShader(compiled->GetBufferPointer(),compiled->GetBufferSize(),nullptr,&program),
          "Comparison validator");
    D3D11_BUFFER_DESC counters{};
    counters.ByteWidth=12;counters.StructureByteStride=4;
    counters.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    counters.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
    UINT zero[4]{};
    D3D11_SUBRESOURCE_DATA initial{zero,0,0};
    ComPtr<ID3D11Buffer> totals,staging;
    ComPtr<ID3D11UnorderedAccessView> sums;
    check(eyes.gpu->CreateBuffer(&counters,&initial,&totals),"Counter buffer");
    check(eyes.gpu->CreateUnorderedAccessView(totals.Get(),nullptr,&sums),"Counter view");
    counters.Usage=D3D11_USAGE_STAGING;counters.BindFlags=counters.MiscFlags=counters.StructureByteStride=0;
    counters.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    check(eyes.gpu->CreateBuffer(&counters,nullptr,&staging),"Counter staging");
    D3D11_SAMPLER_DESC desc{};
    desc.Filter=D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    desc.AddressU=desc.AddressV=desc.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    desc.ComparisonFunc=D3D11_COMPARISON_LESS_EQUAL;
    desc.MaxLOD=FLT_MAX;desc.MaxAnisotropy=1;
    ComPtr<ID3D11SamplerState> sampler;
    check(eyes.gpu->CreateSamplerState(&desc,&sampler),"Light comparison sampler");
    ID3D11ShaderResourceView* input[]{control.Get(),result->srv.Get()};
    {
        ComPtr<ID3D11DeviceContext1> ctx;
        check(eyes.ctx.As(&ctx),"Eye context");
        ComputeBindings save(ctx.Get());
        ctx->CSSetShader(program.Get(),nullptr,0);
        ctx->CSSetShaderResources(0,2,input);
        ctx->CSSetSamplers(0,1,sampler.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(0,1,sums.GetAddressOf(),nullptr);
        ctx->Dispatch((side+15)/16,(side+15)/16,1);
    }
    eyes.ctx->CopyResource(staging.Get(),totals.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    check(eyes.ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped),"Verify light samples");
    UINT differences[3]{};
    std::memcpy(differences,mapped.pData,sizeof(differences));
    eyes.ctx->Unmap(staging.Get(),0);
    std::printf("Light depth %u samples, load, filtered and major differences %u/%u/%u.\n",
                side*side,differences[0],differences[1],differences[2]);
    expect(!differences[0] && !differences[2] && differences[1]<=side,
           "Shared light depth changed the shadow");
}
