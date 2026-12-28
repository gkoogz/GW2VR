// Check the display operation on a static scene sliding by whole pixels.
// The input is a moving crop of a completed capture, with a matching
// reference. Report changes on the exact same *source* pixels between
// consecutive crops. This exercises sub-sample alignment, not animation.
void opticalMotion(Fixture& f,const std::string& id,EyeBloom& optics,
                   ID3D11SamplerState* filter,unsigned w,unsigned h,
                   const std::vector<uint32_t>& before,const std::vector<uint32_t>& after,
                   const std::vector<uint32_t>& world) {
    expect(w>=512 && h>=384 && w<=4096 && h<=4096,"Choose a full-size photo");
    constexpr auto code=DXGI_FORMAT_R8G8B8A8_UNORM,linear=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    constexpr int margin=16,taps=33;
    const unsigned width=w-2*margin,height=h-2*margin;
    auto* ctx=f.ctx.Get();
    struct Layer {
        ComPtr<ID3D11Texture2D> full,part;
        ComPtr<ID3D11ShaderResourceView> view;
    };
    Layer planes[4];
    for(unsigned i=0;i<4;i++) {
        const auto mode=i==3?linear:code;
        auto& p=planes[i];
        const auto& pixels=i==0?before:i==2?world:after;
        p.full=f.texture(w,h,mode,D3D11_BIND_SHADER_RESOURCE,pixels.data());
        p.part=f.texture(width,height,mode,D3D11_BIND_SHADER_RESOURCE);
        check(f.device->CreateShaderResourceView(p.part.Get(),nullptr,&p.view),"Optical shift");
    }
    const float zero[28]{};
    auto curve=f.input(DXGI_FORMAT_R32G32B32A32_FLOAT,zero,7,1);
    auto gain=f.texture(1,1,DXGI_FORMAT_R32G32B32A32_FLOAT,0);
    Eye eye{};
    eye.up=1;eye.down=-1;eye.left=-(float(width)/height);eye.right=-eye.left;
    auto image=f.texture(width,height,linear,D3D11_BIND_RENDER_TARGET);
    auto stage=f.texture(width,height,linear,0);
    ComPtr<ID3D11RenderTargetView> display;
    check(f.device->CreateRenderTargetView(image.Get(),nullptr,&display),"Optical shift result");
    double total=0;
    std::array<uint64_t,256> differences{};
    uint64_t hits=0;
    float low=1,high=0,worst=0,last=0;
    Image prior;
    int px=0,py=0;
    for(int i=0;i<taps;++i) {
        const float a=float(i)*6.28318530718f/(taps-1);
        const int dx=margin+int(std::round(std::sin(a)*margin)),dy=margin+int(std::round(std::cos(a)*margin));
        const D3D11_BOX region{UINT(dx),UINT(dy),0,width+dx,height+dy,1};
        for(const auto& p:planes) ctx->CopySubresourceRegion(p.part.Get(),0,0,0,0,p.full.Get(),0,&region);
        ComPtr<ID3D11ShaderResourceView> signal;
        expect(optics.measure(f.device.Get(),ctx,filter,width,height,planes[0].view.Get(),planes[1].view.Get(),
                            planes[2].view.Get(),signal)!=nullptr,"Optical shift fit");
        f.lit.resolveWorld(ctx,display.Get(),width,height,planes[3].view.Get(),width,height,
                           curve.Get(),signal.Get(),eye,Lens{eye.right,1});
        ComPtr<ID3D11Resource> one;
        signal->GetResource(&one);
        ctx->CopyResource(gain.Get(),one.Get());
        Image current=f.readback(image.Get(),stage.Get(),width,height);
        D3D11_MAPPED_SUBRESOURCE read{};
        check(ctx->Map(gain.Get(),0,D3D11_MAP_READ,0,&read),"Read optical shift");
        const float q=static_cast<float*>(read.pData)[0];
        ctx->Unmap(gain.Get(),0);
        expect(q>=0 && q<=.36f,"Non-finite or invalid optical response");
        low=std::min(low,q);high=std::max(high,q);
        if(i) {
            worst=std::max(worst,std::abs(last-q));
            // Discard a border, including ten spread cells, so a real
            // light leaving the crop cannot masquerade as shimmer.
            const int edge=2*margin+std::max(24,int(std::ceil(10.f*height/180.f)));
            for(int y=edge;y<int(h)-edge;y+=3) for(int x=edge;x<int(w)-edge;x+=3) {
                const int g=(current.at(x-dx,y-dy)>>8)&255;
                const int old=(prior.at(x-px,y-py)>>8)&255;
                const int step=std::abs(g-old);
                ++differences[step];++hits;total+=step;
            }
        }
        prior=std::move(current);px=dx;py=dy;last=q;
    }
    expect(hits>0,"Empty optical shift");
    uint64_t large=0;
    for(int i=5;i<256;i++)large+=differences[i];
    auto quantile=[&](double p) {
        uint64_t seen=0;
        for(int i=0;i<256;i++) if((seen+=differences[i])>=p*double(hits)) return i;
        return 255;
    };
    std::printf("Shift %s gain %.3f..%.3f largest step %.3f. At %.0f registered sites mean %.4f, "
                "p99 %d, p99.9 %d, peak %d, above four %.5f%%.\n",id.c_str(),255*low,255*high,255*worst,
                double(hits),total/double(hits),quantile(.99),quantile(.999),quantile(1.),100.*large/double(hits));
    std::fflush(stdout);
}

// Compare real pre-HUD photographs without rerunning geometry or writing
// derivatives. Replay the pre-display colour through the optical resolve
// at the original FOV. Model a constant grade only for each matched bin
// in the measurement below. The shaders never see the comparison score.
void measureOptics(Fixture& f,const std::string& id,bool motion=false) {
    expect(!id.empty() && id.size()<=2 && id.find_first_not_of("0123456789")==std::string::npos,"Bad photo number");
    std::string prefix=(id.size()==1?"0":"")+id+"-0-";
    unsigned w=0,h=0;
    const auto ppm=[&](const char* channel) {
        std::ifstream file(prefix+channel+".ppm",std::ios::binary);
        std::string magic;
        unsigned x=0,y=0,range=0;
        file>>magic>>x>>y>>range;
        expect(file && file.get()=='\n' && magic=="P6" && range==255 && x>=96 && y>=64 &&
               x<=8192 && y<=8192 && (!w || (x==w && y==h)),"Optical comparison needs matched 8-bit PPM images");
        w=x;h=y;
        std::vector<unsigned char> bytes(size_t(w)*h*3);
        expect(bool(file.read(reinterpret_cast<char*>(bytes.data()),bytes.size())),"Truncated photo");
        std::vector<uint32_t> pixels(size_t(w)*h);
        for(size_t i=0;i<pixels.size();++i)
            pixels[i]=0xff000000u|bytes[3*i]|(bytes[3*i+1]<<8)|(bytes[3*i+2]<<16);
        return pixels;
    };
    const auto before=ppm("before"),after=ppm("after"),world=ppm("world");
    constexpr auto code=DXGI_FORMAT_R8G8B8A8_UNORM,linear=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    EyeBloom optics;
    optics.init(f.device.Get());
    D3D11_SAMPLER_DESC desc{};
    desc.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    desc.AddressU=desc.AddressV=desc.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    desc.MaxLOD=D3D11_FLOAT32_MAX;
    desc.ComparisonFunc=D3D11_COMPARISON_ALWAYS;
    ComPtr<ID3D11SamplerState> filter;
    check(f.device->CreateSamplerState(&desc,&filter),"Create optics filter");
    if(motion) return opticalMotion(f,id,optics,filter.Get(),w,h,before,after,world);
    ComPtr<ID3D11ShaderResourceView> signal;
    auto* ctx=f.ctx.Get();
    expect(optics.measure(f.device.Get(),ctx,filter.Get(),w,h,f.input(code,before.data(),w,h).Get(),
                          f.input(code,after.data(),w,h).Get(),f.input(code,world.data(),w,h).Get(),signal)!=nullptr,
           "Missing optical measurement");
    const float identity[28]{};
    auto image=f.texture(w,h,linear,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> display;
    check(f.device->CreateRenderTargetView(image.Get(),nullptr,&display),"Resolve test picture");
    Eye e{};e.right=float(w)/h;e.left=-e.right;e.up=1;e.down=-1;
    f.lit.resolveWorld(ctx,display.Get(),w,h,f.input(linear,after.data(),w,h).Get(),w,h,
                       f.input(DXGI_FORMAT_R32G32B32A32_FLOAT,identity,7,1).Get(),signal.Get(),e,Lens{e.right,1});
    auto result=f.readback(image.Get(),f.texture(w,h,linear,0).Get(),w,h);
    ComPtr<ID3D11Resource> src;
    signal->GetResource(&src);
    auto stage=f.texture(1,1,DXGI_FORMAT_R32G32B32A32_FLOAT,0);
    ctx->CopyResource(stage.Get(),src.Get());
    D3D11_MAPPED_SUBRESOURCE data{};
    check(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&data),"Read optical response");
    float coeff[4]{};
    std::memcpy(coeff,data.pData,sizeof coeff);
    ctx->Unmap(stage.Get(),0);
    struct Moments {double count{},sum{},sq{},lift{},tail{};};
    std::vector<Moments> byColour(32768);
    unsigned nextToEdge=0,changed=0;
    const auto gcode=[](unsigned rgba){return int((rgba>>8)&255);};
    for(unsigned y=1;y+1<h;++y)for(unsigned x=1;x+1<w;++x) {
        const auto i=size_t(w)*y+x;
        const int c=gcode(after[i]),estimated=gcode(result.rgb.at(i)),ref=gcode(world[i]);
        if(estimated!=c) ++changed;
        if(after[i]!=before[i] || std::max({c,ref,estimated})>245)continue;
        if(std::max({std::abs(gcode(after[i+w])-c),std::abs(gcode(after[i-w])-c),
                     std::abs(gcode(after[i+1])-c),std::abs(gcode(after[i-1])-c)})>12) {++nextToEdge;continue;}
        auto& m=byColour[((after[i]>>3)&31)|((after[i]>>6)&992)|((after[i]>>9)&31744)];
        const int err=ref-c,rest=ref-estimated;
        ++m.count;m.sum+=err;m.sq+=err*err;m.lift+=rest;m.tail+=rest*rest;
    }
    double total=0,first=0,last=0;
    for(const auto& m:byColour)if(m.count>=16) {
        total+=m.count;first+=m.sq-m.sum*m.sum/m.count;last+=m.tail-m.lift*m.lift/m.count;
    }
    expect(total>0,"No supported colour pairs");
    if(coeff[0]==0)expect(changed==0,"No detected bloom but clean surface changed");
    std::printf("%s gain %.4f fit %.4f signal %.4f changed %u exclude %u tested %.0f before %.4f after %.4f\n",
                id.c_str(),255*coeff[0],coeff[1],coeff[2],changed,nextToEdge,total,
                std::sqrt(std::max(0.,first)/total),std::sqrt(std::max(0.,last)/total));
    std::fflush(stdout);
}
