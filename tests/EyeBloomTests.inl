// An independent optical reference. The wall stays put. Bright slats pass
// in front of it in the desktop view and project elsewhere in each eye.
// The reference integrates the continuous PSF at full resolution. It does
// not use the renderer's reduced image, filter taps or calibration.
void eyeBloom(Fixture& f) {
    constexpr auto unorm=DXGI_FORMAT_R8G8B8A8_UNORM,srgb=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    constexpr int period=38,bar=10,bg=38,lit=200;
    auto grey=[](int c) {return 0xff000000u+0x010101u*std::min(c,255);};
    auto code=[](int x,int start) {return ((x+period-start)%period)<bar?lit:bg;};
    auto gain=[&](int x,int start) {
        const double spread=H/180.*1.57;
        auto cdf=[=](double x) {return .5*(1.+std::erf(x/(spread*std::sqrt(2.))));};
        double share=0;
        for(int i=-1;i<int(W)/period+2;++i) {
            const double lo=i*period+start-(x+.5);
            share+=cdf(lo+bar)-cdf(lo);
        }
        return std::clamp(4.25*(bg*bg+(lit*lit-bg*bg)*share)/65025.-.077,0.,1.);
    };
    const auto saved=f.frame;
    std::vector<float> z(W*H);
    std::vector<uint32_t> pre(W*H),world(W*H);
    const auto readResponse=[&] {
        f.frame.depth=f.input(DXGI_FORMAT_R32_FLOAT,z.data());
        f.frame.world=f.input(unorm,world.data());
        f.frame.opaqueColor=f.frame.surfaceColor=f.input(unorm,pre.data());
        expect(f.lit.separate(f.ctx.Get(),f.frame) && f.frame.displayBloom,"Missing optical response");
        ComPtr<ID3D11Resource> source;
        f.frame.displayBloom->GetResource(&source);
        auto cell=f.texture(1,1,DXGI_FORMAT_R32G32B32A32_FLOAT,0);
        f.ctx->CopyResource(cell.Get(),source.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(f.ctx->Map(cell.Get(),0,D3D11_MAP_READ,0,&mapped),"Read bloom coefficient");
        std::array<float,4> values{};std::memcpy(values.data(),mapped.pData,sizeof values);
        f.ctx->Unmap(cell.Get(),0);
        return values;
    };
    const auto measure=[&](int shift,float range,bool grade=false) {
        f.frame=saved;
        for(int x=0;x<int(W);++x) {
            const auto value=code(x,shift);
            const auto light=std::lround(range*gain(x,shift));
            for(int y=0;y<int(H);++y) {
                unsigned i=y*W+x;
                pre[i]=grey(value);
                world[i]=grey(grade?int(.78*value+17):value+light);
                z[i]=value==lit?.02f:.72f;
            }
        }
        const auto values=readResponse();
        std::printf("Optical response %.2f / %.2f, fit %.3f, signal %.3f.\n",255*values[0],range,values[1],values[2]);
        expect(std::abs(255*values[0]-range)<(range>0?6.f:.01f),"Incorrect optical response");
        ComPtr<ID3D11Resource> source;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        f.frame.world->GetResource(&source);
        auto read=f.texture(W,H,unorm,0);
        f.ctx->CopyResource(read.Get(),source.Get());
        check(f.ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&mapped),"Read illuminated wall");
        auto pixels=reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(mapped.pData)+(H/2)*mapped.RowPitch);
        int peak=0,sites=0;
        for(int x=period;x<int(W)-period;++x) if(code(x,shift)==bg && gain(x,shift)>.25) {
            peak=std::max(peak,std::abs(int(pixels[x]&255)-bg));++sites;
        }
        f.ctx->Unmap(read.Get(),0);
        if(range>0) {
            std::printf("%d wall points freed of the source glow, worst residual %d.\n",sites,peak);
            expect(sites>30 && peak<=7,"A lit edge left a bright mark on the wall");
        }
        return f.frame;
    };
    auto display=[&](const Sample& sample,int shift,UINT outW) {
        for(int y=0;y<int(H);++y)for(int x=0;x<int(W);++x)
            pre[y*W+x]=grey(code(x,shift));
        auto scene=f.input(srgb,pre.data());
        auto output=f.texture(outW,H,srgb,D3D11_BIND_RENDER_TARGET);
        auto read=f.texture(outW,H,srgb,0);
        ComPtr<ID3D11RenderTargetView> rt;
        check(f.device->CreateRenderTargetView(output.Get(),nullptr,&rt),"Optical destination");
        f.lit.resolveWorld(f.ctx.Get(),rt.Get(),outW,H,scene.Get(),W,H,sample.displayCurve.Get(),
                           sample.displayBloom.Get(),pose(),sample.info.lens);
        for(UINT slot:{51u,52u}) {
            ComPtr<ID3D11ShaderResourceView> cs,ps;
            f.ctx->CSGetShaderResources(slot,1,&cs);
            f.ctx->PSGetShaderResources(slot,1,&ps);
            expect(!cs && !ps,"An optical texture remained bound");
        }
        return f.readback(output.Get(),read.Get(),outW,H);
    };
    // A grille close to a multiple of the metering grid used to alias
    // all its bright gaps together. Move it by a pixel at a time. Its
    // phase must not change the brightness or erase the measured glow.
    const auto movingGrille=[&] {
        float lo=255,hi=0;
        constexpr double periodY=double(H)/16,span=periodY*.28;
        constexpr double scale=H/180.*1.57;
        const auto cdf=[=](double u) {return .5*(1.+std::erf(u/(scale*std::sqrt(2.))));};
        for(int pos=0;pos<19;++pos) {
            const auto bright=[=](int row) {return std::fmod(row+.5-pos+4*periodY,periodY)<span;};
            for(int y=0;y<int(H);++y) {
                double fraction=0;
                for(int t=-16;t<=16;++t) if(bright(y+t))
                    fraction+=cdf(t+.5)-cdf(t-.5);
                const double e=(bg*bg+(lit*lit-bg*bg)*fraction)/65025.;
                const bool foreground=bright(y);
                const int value=foreground?lit:bg;
                const int glow=int(std::lround(48*std::clamp(4.25*e-.077,0.,1.)));
                for(int x=0;x<int(W);++x) {
                    pre[y*W+x]=grey(value);
                    world[y*W+x]=grey(value+glow);
                    z[y*W+x]=foreground?.02f:.72f;
                }
            }
            f.frame=saved;
            float value=255*readResponse()[0];
            expect(std::isfinite(value),"Invalid grille response");
            lo=std::min(lo,value);hi=std::max(hi,value);
        }
        std::printf("Moving optical grille, effective gain %.3f to %.3f over 19 stops.\n",lo,hi);
        expect(lo>=42 && hi<=54 && hi-lo<=2,"A moving grille made the entire scene pulse");
    };
    movingGrille();
    const auto a=measure(0,48);
    const auto b=measure(14,31);
    const auto dark=measure(0,0);
    measure(0,0,true);
    for(UINT w:{W,2*W})for(int which:{1,0,2}) {
        const auto& picture=which==0?a:which==1?b:dark;
        const int range=which==0?48:which==1?31:0;
        for(int offset:{8,20}) {
            const auto resolved=display(picture,offset,w);
            int peak=0,seen=0;
            for(int x=period;x<int(W)-period;++x) {
                if(code(x,offset)!=bg || code(x+1,offset)!=bg || code(x-1,offset)!=bg)continue;
                int left=resolved.at(x*(w/W))&255,right=resolved.at(x*(w/W)+(w/W)-1)&255;
                peak=std::max(peak,std::abs((left+right+1)/2-(bg+int(std::lround(range*gain(x,offset))))));
                seen+=left>bg+5;
            }
            std::printf("Width %u eye shift %d, %d highlights, peak %d.\n",w,offset,seen,peak);
            expect(range?seen>10 && peak<=7:!seen && peak<=1,"The optical response was not local to the current eye and packet");
        }
    }
    f.frame=saved;
    std::puts("PASS: bloom follows bright material in each eye, without crossing packets, scale or the game lens.");
}
