// Run the regular coverage solver and each specialized stage on identical
// inputs. An equal final colour is insufficient if another source pixel
// won the competition behind it.
struct EffectResult {
    bool timeOnGPU{};
    uint64_t pixels{},covered{},changed{};
    unsigned pictures{};
    void show() const {
        std::printf("PASS: %u image comparisons, %llu pixels and owners, %llu reference winners, %llu visible.\n",
                    pictures,pixels,covered,changed);
    }
    void compare(Fixture& f,UINT w,UINT h,DXGI_FORMAT format,ID3D11ShaderResourceView* z,
                 const Eye& e,unsigned kind,float sign,int checkEmpty,bool measure=false);
};

void EffectResult::compare(Fixture& f,UINT w,UINT h,DXGI_FORMAT format,ID3D11ShaderResourceView* z,
                           const Eye& e,unsigned kind,float sign,int checkEmpty,bool measure) {
    auto colour=f.texture(w,h,format,D3D11_BIND_RENDER_TARGET);
    auto read=f.texture(w,h,format,0);
    auto keys=f.texture(w,h,DXGI_FORMAT_R32_UINT,0);
    ComPtr<ID3D11RenderTargetView> rt;
    check(f.device->CreateRenderTargetView(colour.Get(),nullptr,&rt),"Effect test target");
    const float background[4]{.08f,.14f,.33f,.65f};
    f.ctx->ClearRenderTargetView(rt.Get(),background);
    const auto base=f.readback(colour.Get(),read.Get(),w,h);
    Image reference{},ownership{};
    for(unsigned mode:{0u,2u,1u,3u,0u}) {
        f.lit.testEffectRoute(mode);
        f.ctx->ClearRenderTargetView(rt.Get(),background);
        expect(f.lit.effects(f.ctx.Get(),rt.Get(),w,h,e,f.frame,z),"Missing effect pass");
        auto actual=f.readback(colour.Get(),read.Get(),w,h);
        ComPtr<ID3D11Resource> source;
        f.lit.effectWinners()->GetResource(&source);
        ComPtr<ID3D11Texture2D> winners;
        check(source.As(&winners),"Effect source winner texture");
        auto owner=f.readback(winners.Get(),keys.Get(),w,h);
        if(reference.rgb.empty()) {
            uint64_t touched=0,visible=0;
            for(size_t p=0;p<actual.rgb.size();++p) {
                touched+=owner.rgb[p]!=0;
                visible+=actual.rgb[p]!=base.rgb[p];
            }
            if(checkEmpty>=0)expect(checkEmpty ? !touched && !visible : touched && visible,"Effect reference is inconsistent");
            covered+=touched;changed+=visible;
            reference=std::move(actual);ownership=std::move(owner);
        } else {
            if(actual.rgb!=reference.rgb || owner.rgb!=ownership.rgb) {
                size_t rgba=0,id=0;
                for(size_t p=0;p<actual.rgb.size();++p) {
                    rgba+=actual.rgb[p]!=reference.rgb[p];id+=owner.rgb[p]!=ownership.rgb[p];
                }
                std::printf("Scene %u separated %u eye %.0f route %u RGBA %zu owner %zu\n",
                            kind,unsigned(f.frame.separated),sign,mode,rgba,id);
                throw std::runtime_error("Changed an effect or its source owner");
            }
            ++pictures;pixels+=actual.rgb.size();
        }
    }
    if(!measure)return;
    // Each mode runs all stages of the composite on the same existing eye.
    // Balanced orders remove first/last position and the preceding pass.
    ComPtr<ID3D11Query> clock,from,to;
    D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP_DISJOINT};
    check(f.device->CreateQuery(&q,&clock),"Effect clock");
    q.Query=D3D11_QUERY_TIMESTAMP;
    check(f.device->CreateQuery(&q,&from),"Effect start time");
    check(f.device->CreateQuery(&q,&to),"Effect end time");
    std::array<std::vector<double>,4> cost;
    constexpr unsigned order[4][4]={{0,1,3,2},{1,2,0,3},{2,3,1,0},{3,0,2,1}};
    constexpr unsigned passes=4;
    for(unsigned j=0;j<24;++j)for(auto mode:order[j%4]) {
        f.lit.testEffectRoute(mode);
        f.ctx->ClearRenderTargetView(rt.Get(),background);
        f.ctx->Begin(clock.Get());f.ctx->End(from.Get());
        for(unsigned i=0;i<passes;++i)
            expect(f.lit.effects(f.ctx.Get(),rt.Get(),w,h,e,f.frame,z),"Failed to time effect pass");
        f.ctx->End(to.Get());f.ctx->End(clock.Get());f.ctx->Flush();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d{};
        UINT64 a=0,b=0;
        bool ready=false;
        for(unsigned i=0;i<2000 && !ready;++i) {
            ready=f.ctx->GetData(clock.Get(),&d,sizeof d,0)==S_OK &&
                  f.ctx->GetData(from.Get(),&a,sizeof a,0)==S_OK && f.ctx->GetData(to.Get(),&b,sizeof b,0)==S_OK;
            if(!ready)Sleep(1);
        }
        expect(ready,"Effect timestamp timeout");
        if(!d.Disjoint && d.Frequency && b>a)
            cost[mode].push_back(1.e6*double(b-a)/double(d.Frequency)/passes);
    }
    std::printf("Pose %u eye %.0f. GPU median us for reference / scatter / resolve / both:",kind,sign);
    for(auto& values:cost) {
        expect(values.size()>=20,"Unstable effect clock");
        std::sort(values.begin(),values.end());
        std::printf(" %.3f",.5*(values[(values.size()-1)/2]+values[values.size()/2]));
    }
    std::puts("");
}

void effectRoute(bool hardware) {
    Fixture f(hardware);
    EffectResult result;
    for(unsigned kind=0;kind<6;++kind) {
        const UINT sw=kind%2?503:W,sh=kind%2?301:H;
        const UINT w=kind%3==0?W:kind%3==1?331:689,h=kind%3==0?H:kind%3==1?333:451;
        std::vector<uint32_t> colours(sw*sh);
        std::vector<float> depth(sw*sh,1.f),wall(sw*sh,.18f),native(w*h);
        const bool empty=kind==0;
        for(UINT y=0;y<sh;++y)for(UINT x=0;x<sw;++x) {
            const UINT i=y*sw+x;
            if(empty || (kind==1 && i%53!=0) || (kind==2 && (x/17+y/21)%5))continue;
            // Multiple source depths compete, with transparent fragments,
            // additive colour, tiny effects at edges and one occluded band.
            const float metres=kind==5?2.f:.15f+.033f*float((x/8+3*y/16)%256);
            depth[i]=1.f-.1f/metres;
            colours[i]=(i%7==0?0u:0x81000000u)|((i*24571u)&0xffffffu);
            if(i%41==0)colours[i]=0;
            if(x>sw/2 && x<sw*3/4)wall[i]=.01f;
            if(i%31==0)wall[i]=0;
            if(i%71==0)depth[i]=0;
        }
        for(UINT y=0;y<h;++y)for(UINT x=0;x<w;++x)
            native[y*w+x]=(x%29<6 || y%97<14) ? .08f/1.4f : x<w/2 ? .08f/8 : 0;
        auto z=f.input(DXGI_FORMAT_R32_FLOAT,native.data(),w,h);
        f.frame.info.width=sw;f.frame.info.height=sh;
        f.frame.effectColor=f.input(DXGI_FORMAT_R8G8B8A8_UNORM,colours.data(),sw,sh);
        f.frame.effectDepth=f.input(DXGI_FORMAT_R32_FLOAT,depth.data(),sw,sh);
        f.frame.depth=f.input(DXGI_FORMAT_R32_FLOAT,wall.data(),sw,sh);
        f.frame.effectSlope=1;f.frame.effectOffset=-.1f;
        const auto format=kind%2?DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:DXGI_FORMAT_R8G8B8A8_UNORM;
        for(bool separated:{false,true})for(float sign:{-1.f,1.f}) {
            f.frame.separated=separated;
            auto e=pose(.032f*sign);
            if(kind!=0 && kind!=5) {
                e.left=-1.18f+.14f*sign;e.right=1.11f+.14f*sign;
                e.position[0]+=.17f;e.position[1]=.25f;e.position[2]=-.09f;
                e.orientation[0]=std::sin(.045f);e.orientation[3]=std::cos(.045f);
            }
            result.compare(f,w,h,format,z.Get(),e,kind,sign,empty);
        }
    }
    result.show();
}
