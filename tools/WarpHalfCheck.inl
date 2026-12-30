    // Included inside the test-only copy of Cost. All reads are in memory.
    ComPtr<ID3D11PixelShader> programs[2][2];
    std::string ids[2][2],translator;
    unsigned fixedProgram[2]{};
    void preparePrograms() {
        if(programs[1][1])return;
        translator=vr::cache::compilerFile();
        require(translator.size()==64,"Unknown shader compiler");
        const D3D_SHADER_MACRO options[]={{"BEFORE_REFRACTION","1"},{"LIGHT_HALF","1"},{nullptr,nullptr}};
        for(unsigned source=0;source<2;++source)for(unsigned opaque=0;opaque<2;++opaque) {
            const char* text=LitStereo::gateSource(source!=0);
            ComPtr<ID3DBlob> code,errors;
            const HRESULT hr=vr::cache::exact(text,std::strlen(text),"LitStereo",options+(opaque?0:1),
                nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors);
            if(FAILED(hr))throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"Compile half shader");
            const auto* ptr=static_cast<const char*>(code->GetBufferPointer());
            const auto bytes=code->GetBufferSize();
            ids[source][opaque]=vr::cache::fingerprint(std::string(ptr,bytes));
            require(ids[source][opaque].size()==64,"Missing program identity");
            auto fixed=vr::baked::lighting(opaque?"opaqueHalfPS":"halfPS","ps_5_0");
            if(fixed && bytes==fixed->GetBufferSize() && !std::memcmp(ptr,fixed->GetBufferPointer(),bytes))
                fixedProgram[opaque]|=1u<<source;
            if(source)require(ids[0][opaque]!=ids[1][opaque],"No bytecode change for this variant");
            check(device->CreatePixelShader(ptr,bytes,nullptr,programs[source][opaque].GetAddressOf()),
                  "WARP half shader");
        }
        require(fixedProgram[0] && fixedProgram[0]==fixedProgram[1],"Fixed table lacks consistent B or S halves");
    }

    template<class T>
    std::vector<T> pull(ID3D11View* view,DXGI_FORMAT format,UINT width,UINT height) {
        require(view!=nullptr,"Required attachment absent");
        ComPtr<ID3D11Resource> resource;
        view->GetResource(&resource);
        ComPtr<ID3D11Texture2D> tex,copy;
        check(resource.As(&tex),"Not a texture");
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        require(d.Width==width && d.Height==height && d.Format==format &&
                d.ArraySize==1 && d.SampleDesc.Count==1 && d.MipLevels==1,"Unexpected attachment layout");
        if(format==DXGI_FORMAT_D16_UNORM)d.Format=DXGI_FORMAT_R16_TYPELESS;
        d.BindFlags=d.MiscFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(device->CreateTexture2D(&d,nullptr,&copy),"Gate readback");
        std::vector<T> result(size_t(width)*height);
        ctx->CopyResource(copy.Get(),tex.Get());
        finish();
        D3D11_MAPPED_SUBRESOURCE m{};
        check(ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&m),"Gate map");
        const auto bytes=sizeof(T)*width;
        if(m.RowPitch<bytes) {ctx->Unmap(copy.Get(),0);throw std::runtime_error("Short readback");}
        for(UINT y=0;y<height;++y)
            std::memcpy(result.data()+size_t(y)*width,static_cast<const uint8_t*>(m.pData)+size_t(y)*m.RowPitch,bytes);
        ctx->Unmap(copy.Get(),0);
        return result;
    }

    struct Capture {
        LitStereo::Gate state;
        std::vector<uint32_t> first,finalColor,z,owners,halfZ;
        std::vector<uint16_t> done;
        std::vector<uint64_t> light;
    };
    template<class T>
    static void same(const std::vector<T>& a,const std::vector<T>& b,const char* label) {
        require(a.size()==b.size(),"Unequal observation size");
        if(a!=b) {
            unsigned long long n=0;
            for(size_t k=0;k<a.size();++k)n+=a[k]!=b[k];
            if(label)std::fprintf(stderr,"%s changed %llu of %llu samples\n",label,n,static_cast<unsigned long long>(a.size()));
            throw std::runtime_error("WARP mismatch");
        }
    }

    // A conservative interior subset, independently projected from the
    // recovered depth. Stay well inside both source texels and tolerances.
    template<class Info>
    static bool interior(const Info& info,const Eye& eye,UINT w,UINT h,UINT x,UINT y,float d,
                         const std::vector<float>& src) {
        const auto* q=eye.orientation;
        const double u=eye.left+(eye.right-eye.left)*((x+.5)/w);
        const double v=eye.up+(eye.down-eye.up)*((y+.5)/h);
        const double i=-q[1]-q[2]*v+q[3]*u;
        const double j=q[2]*u+q[0]+q[3]*v;
        const double k=q[0]*v-q[1]*u-q[3];
        const double scale=.08/d;
        const double X=eye.position[0]+scale*(u+2*(q[1]*k-q[2]*j));
        const double Y=eye.position[1]+scale*(v+2*(q[2]*i-q[0]*k));
        const double z=-eye.position[2]-scale*(-1+2*(q[0]*j-q[1]*i));
        if(!(z>.10 && z<.99*info.zFar))return false;
        const double a=.5+.5*X/(info.lens.tanX*z),b=.5-.5*Y/(info.lens.tanY*z);
        if(!(a>.06 && a<.94 && b>.06 && b<.94))return false;
        const double p=a*info.width,r=b*info.height;
        if(std::abs(p-std::round(p))<.20 || std::abs(r-std::round(r))<.20)return false;
        const double depth=src[size_t(r)*info.width+size_t(p)];
        return depth>0 && depth<1 && std::abs(depth*info.zFar-z)<.4*std::max(.015,.01*z);
    }

    void run(unsigned id,const std::string& suite) {
        constexpr bool compare=true,allSky=false;
        constexpr unsigned world=0,display=0;
        ComPtr<ID3D11Texture2D> nativeThen;
        // PINNED_INPUTS
        require(!skyCheck && !cover && w<=3036 && h<=3036,"Unexpected coverage or extent");
        require(general && !general->useGeneralLighting && !interval,"Unexpected comparison mode");
        require(switches::halfEstimates.on() && !switches::lightMemory.on() && switches::surfaceGuide.on(),
                "Unexpected gate switches");
        preparePrograms();
        candidate.gateSet(programs[0][0].Get(),programs[0][1].Get());
        general->gateSet(programs[1][0].Get(),programs[1][1].Get());
        const bool natural=incident?candidate.replayInputs.glass():std::filesystem::exists(prefix+"refracted-depth.f32");
        const auto sourceZ=pull<float>(scene.depth.Get(),DXGI_FORMAT_R32_FLOAT,s.width,s.height);
        const auto first=texture(w,h,rgb,D3D11_BIND_RENDER_TARGET);
        const UINT cols=(w+1)/2,rows=(h+1)/2;
        unsigned step=0;
        uint64_t exercised=0,confirmed=0,residual=0;
        auto advance=[&](uint64_t elapsed) {
            ++s.sequence;s.capturedMs+=elapsed;
            ctx->ClearState();measure(candidate);
            ctx->ClearState();measure(*general);
        };
        auto compareEye=[&](unsigned side,bool make,bool guide,bool flipped=false,bool bypass=false,bool sparse=false) {
            const bool opaque=flipped?!natural:natural;
            std::fprintf(stderr,"pose %u step %u side %u\n",id,step,side);
            const auto layer=opaque?LitStereo::Layer::OpaqueBeforeRefraction:LitStereo::Layer::Combined;
            Capture results[2];
            if(bypass)require(LiveSwitch::set("half-estimates",false),"Missing switch");
            for(unsigned order=0;order<2;++order) {
                const unsigned arm=order^(step&1);
                auto& light=arm?*general:candidate;
                auto& r=results[arm];
                ctx->ClearState();
                ctx->CopyResource(rt.Get(),native.Get());ctx->CopyResource(z.Get(),nz.Get());
                light.gateFirst=first.Get();
                light.gatePoison=(sparse && arm)?.75f:.25f;
                light.gate={};
                light.selectCover(side,nullptr);
                require(light.draw(ctx.Get(),target.Get(),w,h,eye,scene,in.Get(),!sparse,false,!sparse,false,true,
                    sparse?nullptr:depthTarget.Get(),!sparse,side,layer,{},{},directions.Get()),"WARP draw");
                light.gateFirst=nullptr;
                ctx->ClearState();finish();
                r.state=light.gate;
                const auto& g=r.state;
                constexpr UINT mask=1u|4u|8u|16u|256u|512u|1024u|4096u|8192u;
                const UINT expected=16u|256u|512u|8192u|(sparse?0u:1u|4u|1024u)|(opaque?4096u:0u);
                require((g.flags&mask)==expected && g.first && g.before==opaque && g.active==!bypass &&
                        g.built==make && g.guided==guide && g.read==!bypass &&
                        light.denseActive()==!sparse,"Required route missing");
                r.first=image(first.Get());
                r.finalColor=image(rt.Get());
                r.z=image(z.Get());
                r.done=pull<uint16_t>(light.gateDone(),DXGI_FORMAT_D16_UNORM,w,h);
                if(!sparse)r.owners=pull<uint32_t>(light.gateOwners(),DXGI_FORMAT_R32_UINT,w,h);
                if(!bypass) {
                    r.light=pull<uint64_t>(light.gateLight(side),DXGI_FORMAT_R16G16B16A16_FLOAT,cols,rows);
                    r.halfZ=pull<uint32_t>(light.gateDepth(side),DXGI_FORMAT_R32_FLOAT,cols,rows);
                    uint32_t poison=0;
                    std::memcpy(&poison,&light.gatePoison,4);
                    for(size_t j=0;j<r.light.size();++j) {
                        const auto a=uint16_t(r.light[j]>>48);
                        require(!a || (a>=0x800 && a<=0x631f),"Invalid half-grid guide key");
                        if(!a) {
                            require(!r.light[j] && r.halfZ[j]==poison,"Unexpected discarded grid output");
                            r.halfZ[j]=0; // no depth identity on invalid cells
                        } else {
                            const size_t ix=2*(j/cols)*w+2*(j%cols);
                            require(r.halfZ[j]==r.z[ix] && r.z[ix] && r.z[ix]<=0x3f800000u,
                                    "Wrong half depth or grid address");
                            for(unsigned ch=0;ch<3;++ch)
                                require(((r.light[j]>>(16*ch))&0x7c00)!=0x7c00,"Nonfinite half payload");
                        }
                    }
                }
            }
            if(bypass)require(LiveSwitch::set("half-estimates",true),"Missing switch");
            const auto& a=results[0];const auto& b=results[1];
            require(a.state.flags==b.state.flags,"Different dispatch constants");
            same(a.light,b.light,"half RGBA16F");
            if(!step) {
                // No resource changes. A one-bit CPU mutation must trip the same comparator.
                bool caught=false;
                results[1].light.at(0)^=1;
                try {same(a.light,b.light,nullptr);} catch(const std::runtime_error&) {caught=true;}
                results[1].light.at(0)^=1;
                require(caught,"Broken comparison control");
            }
            same(a.halfZ,b.halfZ,"valid half depth");
            same(a.done,b.done,"D16");
            same(a.owners,b.owners,"recovery owner");
            same(a.first,b.first,"first RGBA");
            same(a.finalColor,b.finalColor,"final RGBA");
            same(a.z,b.z,"final D32");
            size_t valid=0,matched=0,clear=0,recovered=0,pending=0,repaired=0;
            for(size_t j=0;j<a.done.size();++j) {
                require(a.done[j]==0 || a.done[j]==65535,"Unexpected completion code");
                pending+=!a.done[j];repaired+=a.first[j]!=a.finalColor[j];
                require(!a.done[j] || a.first[j]==a.finalColor[j],"Residual overwrote a completed point");
            }
            for(size_t j=0;j<a.light.size();++j) {
                const UINT x=2*UINT(j%cols),y=2*UINT(j/cols);
                const size_t ix=size_t(y)*w+x;
                const bool present=(a.light[j]>>48)!=0;
                valid+=present;
                float d=0;std::memcpy(&d,&a.z[ix],4);
                const bool owner=!a.owners.empty() && a.owners[ix];
                if(!(d>0 && d<=1)) {++clear;require(!present,"Clear depth produced an estimate");}
                else if(owner) {++recovered;require(!present,"Owner produced an estimate");}
                else if(interior(s,eye,w,h,x,y,d,sourceZ)) {
                    ++matched;require(!present,"Interior source match produced an estimate");
                }
            }
            if(make && !flipped){exercised+=valid;confirmed+=matched;residual+=repaired;}
            std::printf("{\"pose\":%u,\"step\":%u,\"side\":%u,\"width\":%u,\"height\":%u,"
                        "\"flags\":%u,\"built\":%u,\"guide\":%u,\"read\":%u,\"before\":%u,"
                        "\"valid\":%zu,\"matchedSubset\":%zu,\"clear\":%zu,\"recovered\":%zu,"
                        "\"pending\":%zu,\"residualChanges\":%zu,\"B\":\"%s\",\"S\":\"%s\","
                        "\"firstHash\":\"%016llx\",\"colorHash\":\"%016llx\",\"depthHash\":\"%016llx\","
                        "\"translator\":\"%s\",\"fixedHalf\":\"%c\"}\n",
                        id,step,side,w,h,a.state.flags,unsigned(make),unsigned(guide),unsigned(!bypass),
                        unsigned(opaque),valid,matched,clear,recovered,pending,repaired,
                        ids[0][opaque].c_str(),ids[1][opaque].c_str(),pixelHash(a.first),
                        pixelHash(a.finalColor),pixelHash(a.z),translator.c_str(),fixedProgram[0]==1?'B':'S');
            std::fflush(stdout);++step;
        };
        if(suite=="smoke" || suite=="matrix") {
            advance(0);
            compareEye(0,true,false);
            compareEye(1,true,false);
            compareEye(0,false,false); // same-capture reuse
            advance(32);compareEye(0,true,true);
            compareEye(0,true,false,true); // change only the layer on the same source
            advance(181);compareEye(0,true,false,true,false,true); // no recovery or soft sky
            compareEye(1,false,false,false,true); // full-pixel fallback
        } else {
            // BenchReplay's two warmups, then the same count and order.
            const unsigned n=suite=="endpoints8"?8u:24u;
            for(unsigned i=0;i<n+2;++i) {
                advance(0);compareEye(0,true,false);compareEye(1,true,false);
            }
        }
        require(exercised && confirmed && residual,"No payload, robust match or residual change in the natural view");
    }
};
} // namespace

int main(int argc,char** argv) try {
    require(argc>=3 && argc<=4,"Use the guarded Python entry point");
    const std::string suite=argv[1];
    require(suite=="smoke" || suite=="matrix" || suite=="endpoints8" || suite=="endpoints24","Unknown suite");
    const bool incident=std::getenv("GW2VR_COST_INCIDENT")!=nullptr;
    std::unique_ptr<Cost> app;
    for(int i=2;i<argc;++i) {
        const unsigned pose=std::stoul(argv[i]);
        require(pose<100,"Invalid pose");
        if(!app || incident)app=std::make_unique<Cost>();
        app->run(pose,suite);
    }
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
