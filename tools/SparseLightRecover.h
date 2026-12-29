#pragma once
#ifndef GW2VR_TEST_SPARSE_LIGHT
#error "LightingCost only"
#endif

// Frozen-eye experiment. All geometry inputs, source history, lamps,
// exposure, sky, lens and half estimates are pinned to one measured scene.
// Neither pose transport nor a source change is simulated. The two normal
// lighting shaders and full recovery are the same in both arms.
namespace sparse_light::recover {

struct Image {
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11UnorderedAccessView> write;

    template<class Harness>
    void make(Harness& h,UINT w,UINT rows,DXGI_FORMAT base,DXGI_FORMAT read,bool writable=false,
              const void* bytes=nullptr) {
        tex=h.texture(w,rows,base,UINT(D3D11_BIND_SHADER_RESOURCE)|(writable?UINT(D3D11_BIND_UNORDERED_ACCESS):0u),bytes);
        view=h.srv(tex.Get(),read);
        if(writable)check(h.device->CreateUnorderedAccessView(tex.Get(),nullptr,&write),"Recovered tile field");
    }
    template<class Harness>
    void rgba(Harness& h,UINT w,UINT rows,const void* bytes=nullptr) {
        make(h,w,rows,DXGI_FORMAT_R8G8B8A8_TYPELESS,DXGI_FORMAT_R8G8B8A8_UINT,false,bytes);
    }
    void copy(ID3D11DeviceContext* ctx,ID3D11Resource* from) {
        ctx->CopyResource(tex.Get(),from);
    }
};

// These are fixture uploads, as in the earlier pilot. Only the material
// and optional directions are sampled after full dense recovery.
struct Upload {
    Image color,normal;
    ComPtr<ID3D11ShaderResourceView> direction;
    ComPtr<ID3D11Texture2D> z;
    template<class Harness>
    Upload(Harness& h,UINT w,UINT height,const Pixels& p) {
        color.rgba(h,w,height,p.c.data());
        z=h.texture(w,height,DXGI_FORMAT_R32_TYPELESS,D3D11_BIND_SHADER_RESOURCE,p.z.data());
        if(!p.n.empty()) {
            normal.rgba(h,w,height,p.n.data());
            direction=h.srv(normal.tex.Get(),DXGI_FORMAT_R8G8B8A8_UNORM);
        }
    }
    void reset(ID3D11DeviceContext* ctx,Target& eye) const {
        ctx->CopyResource(eye.color.Get(),color.tex.Get());
        ctx->CopyResource(eye.z.Get(),z.Get());
    }
};

struct Capture {
    Image rgb,owner,rest;
    template<class Harness>
    void init(Harness& h,UINT w,UINT height,bool keepMark) {
        rgb.rgba(h,w,height);
        owner.make(h,w,height,DXGI_FORMAT_R32_UINT,DXGI_FORMAT_R32_UINT);
        if(keepMark)rest.make(h,w,height,DXGI_FORMAT_R16_TYPELESS,DXGI_FORMAT_R16_UINT);
    }
};

// Record the actual source footprint of each destination tile. A 32-bit
// mask encodes up to eight columns by four rows of aligned source bins.
// Candidate source tiles and tap rectangles use the same power of two
// boundaries. Collisions add work and can never hide a dependency.
struct Trace {
    Image parent,scratch;
    ComPtr<ID3D11PixelShader> program;
    UINT shiftX,shiftY;
    static UINT logBin(UINT extent,UINT bins) {
        UINT shift=5;
        while((bins<<shift)<extent)++shift;
        return shift;
    }
    template<class Harness>
    Trace(Harness& cost,UINT w,UINT h):shiftX(logBin(w,8)),shiftY(logBin(h,4)) {
        for(auto* t:{&parent,&scratch})t->make(cost,(w+15)/16,(h+15)/16,DXGI_FORMAT_R32_UINT,DXGI_FORMAT_R32_UINT,true);
    }
    UINT bit(UINT x,UINT y) const {return 1u<<((x>>shiftX)+8*(y>>shiftY));}
    std::string definitions() const {
        return "#define SPARSE_TAPS 1\n#define TAP_X "+std::to_string(shiftX)+"\n#define TAP_Y "+
               std::to_string(shiftY)+"\n";
    }
    void init(ID3D11Device* device,bool opaque) {
        std::string text=definitions()+LitStereo::sparseShaderSource();
        auto insert=[&](const char* anchor,const char* extra) {
            const auto i=text.find(anchor);
            require(i!=std::string::npos && text.find(anchor,i+1)==std::string::npos,
                    "Unexpected join shader source, review dependency proof");
            text.insert(i,extra);
        };
        insert("float3 joinMeasured(int2 at,","RWTexture2D<uint> tapBits:register(u4);\n");
        // Early depth is safe here: the second pass reads a private
        // completion mark with writes disabled, or no depth is bound.
        insert("LightWhole ps(float4 p:SV_Position)","[earlydepthstencil]\n");
        require(text.find("streak=round(streak*min(1,12/max(length(streak),1e-6))/3)/targetSize;")!=std::string::npos,
                "A new streak filter requires new tap bounds");
        insert("float4 gap=abs(nativeDepth.GatherRed(skyLinear,eye)-expected);",R"hlsl(
        // Include even the depth gathers that reject a material tap.
        // max streak magnitude per axis = round(12/3) = 4 pixels.
        // Seven covers the streak, adjacent gather/linear texels and
        // rounding. Eight plus seven remains within one 16-pixel ring.
        float2 tapPixel=eye*targetSize;
        [branch] if(any(abs(tapPixel-(at+.5))>8)) {
            uint2 dst=uint2(at)/16;
            uint2 lo=uint2(max(0,tapPixel-7));
            uint2 hi=min(uint2(tapPixel+7),uint2(targetSize)-1u);
            [branch] if(any(lo/16+1u<dst) || any(hi/16>dst+1u)) {
                // 15 pixels fit across at most two bins per axis.
                uint columns=(1u<<(lo.x>>TAP_X)) | (1u<<(hi.x>>TAP_X));
                uint bins=(columns<<((lo.y>>TAP_Y)*8u)) | (columns<<((hi.y>>TAP_Y)*8u));
                InterlockedOr(tapBits[dst],bins);
            }
        }
        )hlsl");
        const D3D_SHADER_MACRO before[]={{"BEFORE_REFRACTION","1"},{nullptr,nullptr}};
        ComPtr<ID3DBlob> code,error;
        if(FAILED(vr::cache::exact(text.data(),text.size(),"Measured joins",opaque?before:nullptr,nullptr,"ps","ps_5_0",
                             D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error)))
            throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"Tap shader");
        check(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&program),"Join trace PS");
    }
    void clear(ID3D11DeviceContext* ctx,bool record) {
        constexpr UINT zero[4]{};
        ctx->ClearUnorderedAccessViewUint((record?parent:scratch).write.Get(),zero);
    }
    void bind(ID3D11DeviceContext* ctx,bool record) {
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL,nullptr,nullptr,
                                                      4,1,(record?parent:scratch).write.GetAddressOf(),nullptr);
        ctx->PSSetShader(program.Get(),nullptr,0);
    }
    static void unbind(ID3D11DeviceContext* ctx) {
        ID3D11UnorderedAccessView* empty=nullptr;
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL,nullptr,nullptr,
                                                      4,1,&empty,nullptr);
    }
};

struct Probe final : LitStereo::SparseProbe {
    // The D16 control copies frozen parent data before each sibling.
    // The tap trial also times both complete parents and retains the
    // transient recovery attachments at the point where they are live.
    Capture seed,checkChild,cache;
    std::unique_ptr<Trace> trace;
    Image raw,z,normals,litParent,counts,tiles;
    ComPtr<ID3D11ShaderResourceView> workZ;
    ComPtr<ID3D11RenderTargetView> writeRaw;
    ComPtr<ID3D11ComputeShader> compare,spread;
    ComPtr<ID3D11VertexShader> tileVS,fullVS;
    ComPtr<ID3D11PixelShader> restore;
    enum class Mode { Parent, Full, Sparse, Validate, Mark } mode{};
    UINT w,h,nx,ny,path{},draws{};
    std::array<unsigned char,576> b0{};
    bool shadeTiles{},marking{},done{},useNormals{},twoPass{};
    const Upload* source{};
    Target* target{};
    ID3D11Query *recoveryEnd{},*detectionEnd{};

    template<class Harness>
    Probe(Harness& cost,Target& work,UINT width,UINT height,bool precise) :
        w(width),h(height),nx((w+15)/16),ny((h+15)/16) {
        auto* device=cost.device.Get();
        if(precise)trace=std::make_unique<Trace>(cost,w,h);
        seed.init(cost,w,h,!precise);
        checkChild.init(cost,w,h,false);
        raw.rgba(cost,w,h);
        z.make(cost,w,h,DXGI_FORMAT_R32_TYPELESS,DXGI_FORMAT_R32_UINT);
        litParent.rgba(cost,w,h);
        counts.make(cost,nx,ny+1,DXGI_FORMAT_R32_UINT,DXGI_FORMAT_R32_UINT,true);
        tiles.make(cost,nx,ny,DXGI_FORMAT_R32_UINT,DXGI_FORMAT_R32_UINT,true);
        workZ=cost.srv(work.z.Get(),DXGI_FORMAT_R32_UINT);
        D3D11_RENDER_TARGET_VIEW_DESC r{};
        r.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;r.Format=DXGI_FORMAT_R8G8B8A8_UINT;
        check(device->CreateRenderTargetView(work.color.Get(),&r,&writeRaw),"Recovered raw eye");
        static constexpr char shader[]=R"hlsl(
Texture2D<uint4> oldRGB:register(t0),newRGB:register(t1);
Texture2D<uint> oldZ:register(t2),newZ:register(t3);
Texture2D<uint4> oldFill:register(t4),newFill:register(t5);
Texture2D<uint> oldOwner:register(t6),newOwner:register(t7);
Texture2D<uint4> oldDirection:register(t8),newDirection:register(t9);
Texture2D<uint> oldMark:register(t10);
Texture2D<uint> flags:register(t11);
RWTexture2D<uint> result:register(u0);

groupshared uint differences,broad,remote;
[numthreads(16,16,1)]
void classify(uint3 p:SV_DispatchThreadID,uint3 g:SV_GroupID,uint lane:SV_GroupIndex) {
    if(!lane) {differences=0;broad=0;remote=0;}
    GroupMemoryBarrierWithGroupSync();
    uint w,h;oldRGB.GetDimensions(w,h);
    if(p.x<w && p.y<h) {
        int3 at=int3(p.xy,0);
        uint d=oldZ.Load(at);
        bool owner=oldOwner.Load(at)!=0;
        // Neighbor reads in lightEye address t10.rgb and recovered t2.
        // Other input changes affect only the pixel itself. Compare all
        // four bytes of the existing blend/discard destination.
        bool wide=d!=newZ.Load(at) || any(oldRGB.Load(at).rgb!=newRGB.Load(at).rgb);
        bool local=any(oldFill.Load(at)!=newFill.Load(at)) || owner!=(newOwner.Load(at)!=0)
                || any(oldDirection.Load(at).rgb!=newDirection.Load(at).rgb);
        if(wide || local) InterlockedAdd(differences,1);
        if(wide) InterlockedOr(broad,1);
#ifndef SPARSE_TAPS
        // LIGHT_FIRST never calls joinMeasured. The second pass runs
        // only where the leading program failed to write one. The join
        // further requires carry (positive depth, no recovery owner).
        // A null t10 reads zero, conservatively including one-pass lanes.
        if(d!=0 && !owner && oldMark.Load(at)==0) InterlockedAdd(remote,1);
#endif
    }
    GroupMemoryBarrierWithGroupSync();
    if(!lane) {
        result[g.xy]=(differences?1u:0u) | (broad<<1) | (remote?4u:0u) | (differences<<8) | (remote<<17);
#ifdef SPARSE_TAPS
        if(broad) InterlockedOr(result[uint2(0,(h+15)/16)],1u<<(((g.x*16)>>TAP_X)+8u*((g.y*16)>>TAP_Y)));
#else
        if(broad) InterlockedOr(result[uint2(0,(h+15)/16)],1);
#endif
    }
}
[numthreads(8,8,1)]
void expand(uint3 p:SV_DispatchThreadID) {
    uint w,h;flags.GetDimensions(w,h);h--;
    if(p.x>=w || p.y>=h)return;
    uint here=flags.Load(int3(p.xy,0));
    uint keep=here&1u;
    // fineTexture limits both vectors to length 6, |a|+|b| <= 2
    // for every coefficient pair. Linear taps and gather add one
    // texel. One whole 16-pixel tile in every direction suffices.
    [unroll] for(int y=-1;y<=1;++y) [unroll] for(int x=-1;x<=1;++x) {
        int2 at=int2(p.xy)+int2(x,y);
        if(all(at>=0) && all(at<int2(w,h)))keep|=(flags.Load(int3(at,0))>>1)&1u;
    }
    // Unbounded joins re-evaluate with complete current material and
    // recovered depth even if the previous remote test found no match.
#ifdef SPARSE_TAPS
    if((oldMark.Load(int3(p.xy,0)) & flags.Load(int3(0,h,0)))!=0)keep|=2u;
#else
    if((here&4u) && flags.Load(int3(0,h,0)))keep|=2u;
#endif
    result[p.xy]=keep;
}
float4 tileVS(uint id:SV_VertexID):SV_Position {
    uint w,h;flags.GetDimensions(w,h);
    uint n=id/6;
    uint2 tile=uint2(n%w,n/w);
    if(!flags.Load(int3(tile,0))) return float4(-1,1,0,1);
    uint tri=id%6,j=tri%3;
    uint2 corner=uint2(j&1,j>>1);
    if(tri>=3)corner=1-corner;
    oldRGB.GetDimensions(w,h);
    float2 uv=float2(min((tile+corner)*16,uint2(w,h)))/float2(w,h);
    return float4(uv*float2(2,-2)+float2(-1,1),0,1);
}
float4 fullVS(uint id:SV_VertexID):SV_Position {
    return float4(float2((id<<1)&2,id&2)*float2(2,-2)+float2(-1,1),0,1);
}
uint4 restorePS(float4 p:SV_Position):SV_Target {
    uint2 at=uint2(p.xy);
    if(flags.Load(int3(at/16,0)))discard;
    return oldRGB.Load(int3(at,0));
}
)hlsl";
        const std::string text=(trace?trace->definitions():std::string{})+shader;
        auto compile=[&](const char* entry,const char* profile) {
            ComPtr<ID3DBlob> code,error;
            if(FAILED(D3DCompile(text.data(),text.size(),"PostRecovery",nullptr,nullptr,entry,profile,
                                 D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error)))
                throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"Post recovery shader");
            return code;
        };
        auto cs=[&](const char* name,ComPtr<ID3D11ComputeShader>& to) {
            auto code=compile(name,"cs_5_0");
            check(device->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&to),"Mask compute");
        };
        auto vs=[&](const char* name,ComPtr<ID3D11VertexShader>& to) {
            auto code=compile(name,"vs_5_0");
            check(device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&to),"Tile vertex");
        };
        cs("classify",compare);cs("expand",spread);
        vs("tileVS",tileVS);vs("fullVS",fullVS);
        auto ps=compile("restorePS","ps_5_0");
        check(device->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&restore),"Raw restore");
    }

    template<class Harness>
    void allocate(Harness& cost) {
        cache.init(cost,w,h,twoPass && !trace);
        if(useNormals)normals.rgba(cost,w,h);
        if(trace)trace->init(cost.device.Get(),(path&1u)!=0);
    }
    UINT cacheBytes() const {return w*h*(20u+4u*UINT(useNormals))+(trace?nx*ny*4:w*h*2u*UINT(twoPass));}
    UINT scratchBytes() const {return nx*(2*ny+1)*4+(trace?nx*ny*4:0u);}
    void retain(ID3D11DeviceContext* ctx,const Upload& parent,const Target& eye) {
        raw.copy(ctx,parent.color.tex.Get());
        z.copy(ctx,eye.z.Get());
        litParent.copy(ctx,eye.color.Get());
        if(!trace) {
            cache.rgb.copy(ctx,seed.rgb.tex.Get());
            cache.owner.copy(ctx,seed.owner.tex.Get());
            if(twoPass)cache.rest.copy(ctx,seed.rest.tex.Get());
        }
        if(useNormals)normals.copy(ctx,parent.normal.tex.Get());
    }

    void begin(Mode choice,Target& eye,const Upload& input,ID3D11Query* before=nullptr,ID3D11Query* after=nullptr) {
        mode=choice;target=&eye;source=&input;recoveryEnd=before;detectionEnd=after;
        shadeTiles=false;marking=false;done=false;draws=0;
    }
    void recovered(ID3D11DeviceContext* ctx,ID3D11ShaderResourceView* owners,bool lamps,
                   const void* data,UINT bytes) override {
        if(recoveryEnd)ctx->End(recoveryEnd);
        require(owners && bytes==b0.size(),"Expected dense recovery and current LitStereo constants");
        const bool use=lamps && bool(source->normal.tex);
        if(mode==Mode::Parent) {
            useNormals=use;
            std::memcpy(b0.data(),data,bytes);
        } else require(useNormals==use && !std::memcmp(b0.data(),data,bytes),
                       "Refuse different lighting constants, pose or directions");
        if(mode==Mode::Parent || mode==Mode::Validate || mode==Mode::Mark) {
            auto& dst=mode==Mode::Parent?seed:mode==Mode::Mark?cache:checkChild;
            ComPtr<ID3D11Resource> from;owners->GetResource(&from);
            dst.owner.copy(ctx,from.Get());
            dst.rgb.copy(ctx,target->color.Get());
        }
        marking=trace && (mode==Mode::Mark || mode==Mode::Validate || mode==Mode::Sparse);
        if(marking)trace->clear(ctx,mode==Mode::Mark);
        if(mode==Mode::Sparse) {
            ID3D11ShaderResourceView* inputs[]{
                raw.view.Get(),source->color.view.Get(),z.view.Get(),workZ.Get(),
                cache.rgb.view.Get(),target->raw.Get(),cache.owner.view.Get(),owners,
                normals.view.Get(),useNormals?source->normal.view.Get():nullptr,cache.rest.view.Get()};
            constexpr UINT clear[4]{};
            ctx->ClearUnorderedAccessViewUint(counts.write.Get(),clear);
            ctx->CSSetShaderResources(0,11,inputs);
            ctx->CSSetUnorderedAccessViews(0,1,counts.write.GetAddressOf(),nullptr);
            ctx->CSSetShader(compare.Get(),nullptr,0);
            ctx->Dispatch(nx,ny,1);
            ID3D11ShaderResourceView* empty[12]{};
            ID3D11UnorderedAccessView* blank=nullptr;
            ctx->CSSetUnorderedAccessViews(0,1,&blank,nullptr);
            ctx->CSSetShaderResources(0,11,empty);
            if(trace)ctx->CSSetShaderResources(10,1,trace->parent.view.GetAddressOf());
            ctx->CSSetShaderResources(11,1,counts.view.GetAddressOf());
            ctx->CSSetUnorderedAccessViews(0,1,tiles.write.GetAddressOf(),nullptr);
            ctx->CSSetShader(spread.Get(),nullptr,0);
            ctx->Dispatch((nx+7)/8,(ny+7)/8,1);
            ctx->CSSetUnorderedAccessViews(0,1,&blank,nullptr);
            ctx->CSSetShaderResources(10,2,empty);
            ctx->CSSetShader(nullptr,nullptr,0);
            shadeTiles=true;
        }
        if(detectionEnd)ctx->End(detectionEnd);
    }

    // Recovery goes through before shadeTiles is armed. A refreshed
    // half estimate or any other unexpected pass invalidates the trial.
    bool shade(ID3D11DeviceContext* ctx) noexcept override {
        if(!shadeTiles && !marking)return false;
        ++draws;
        const bool instrument=marking && draws==(twoPass?2u:1u);
        if(instrument)trace->bind(ctx,mode==Mode::Mark);
        if(shadeTiles) {
            ctx->VSSetShader(tileVS.Get(),nullptr,0);
            ctx->VSSetShaderResources(0,1,raw.view.GetAddressOf());
            ctx->VSSetShaderResources(11,1,tiles.view.GetAddressOf());
            ctx->Draw(6*nx*ny,0);
            ID3D11ShaderResourceView* none=nullptr;
            ctx->VSSetShaderResources(0,1,&none);
            ctx->VSSetShaderResources(11,1,&none);
        } else ctx->Draw(3,0);
        if(instrument)Trace::unbind(ctx);
        return true;
    }
    void lit(ID3D11DeviceContext* ctx,ID3D11DepthStencilView* first,UINT current,bool valid) override {
        require(valid,"Need measured lighting, fixed estimates, no tagged pose, memory or scenery");
        if(mode==Mode::Parent) {
            path=current;twoPass=first!=nullptr;
            if(first && !trace) {
                ComPtr<ID3D11Resource> from;first->GetResource(&from);
                seed.rest.copy(ctx,from.Get());
            }
        } else require(path==current && twoPass==(first!=nullptr),"Recovered lighting changed path");
        if(shadeTiles || marking)require(draws==(twoPass?2u:1u),"Unexpected covered lighting draw count");
        shadeTiles=false;marking=false;done=true;
    }
    void resolve(ID3D11DeviceContext* ctx) {
        // Discard selected tiles. Their colour, alpha, blend destination
        // and the entire child D32 attachment are already final.
        const D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
        ctx->RSSetState(nullptr);ctx->RSSetViewports(1,&viewport);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->OMSetRenderTargets(1,writeRaw.GetAddressOf(),nullptr);
        ctx->VSSetShader(fullVS.Get(),nullptr,0);
        ctx->PSSetShader(restore.Get(),nullptr,0);
        ctx->PSSetShaderResources(0,1,litParent.view.GetAddressOf());
        ctx->PSSetShaderResources(11,1,tiles.view.GetAddressOf());
        ctx->Draw(3,0);
        ID3D11ShaderResourceView* none=nullptr;
        ctx->PSSetShaderResources(0,1,&none);ctx->PSSetShaderResources(11,1,&none);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    }
    struct Check {
        std::vector<UINT> mask;
        UINT changed{},dirty{},remote{},localArea{},remoteArea{},totalArea{},remoteTiles{},changedBins{},missed{};
    };
    // Verification only. This readback and the additional full reference
    // run occur after the timing loop, never as input to a sparse draw.
    template<class Harness>
    std::vector<uint16_t> readMarks(Harness& cost) const {
        std::vector<uint16_t> v(size_t(w)*h);
        if(!twoPass)return v;
        D3D11_TEXTURE2D_DESC d{};
        seed.rest.tex->GetDesc(&d);
        d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.Usage=D3D11_USAGE_STAGING;
        ComPtr<ID3D11Texture2D> staging;
        check(cost.device->CreateTexture2D(&d,nullptr,&staging),"Marker staging");
        cost.ctx->CopyResource(staging.Get(),seed.rest.tex.Get());
        cost.finish();
        D3D11_MAPPED_SUBRESOURCE map{};
        check(cost.ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map),"First pass depth readback");
        for(UINT y=0;y<h;++y)std::memcpy(v.data()+size_t(y)*w,
            static_cast<const unsigned char*>(map.pData)+size_t(y)*map.RowPitch,w*2);
        cost.ctx->Unmap(staging.Get(),0);
        return v;
    }
    template<class Harness>
    Check verify(Harness& cost,const Pixels& old,const Pixels& now,const std::vector<uint32_t>& oldZ,
                 const std::vector<uint32_t>& newZ) const {
        const auto mark=trace?std::vector<uint16_t>{}:readMarks(cost);
        const auto tapA=trace?cost.image(trace->parent.tex.Get()):std::vector<uint32_t>{};
        const auto tapB=trace?cost.image(trace->scratch.tex.Get()):std::vector<uint32_t>{};
        const auto fillA=cost.image(seed.rgb.tex.Get()),fillB=cost.image(checkChild.rgb.tex.Get());
        const auto ownA=cost.image(seed.owner.tex.Get()),ownB=cost.image(checkChild.owner.tex.Get());
        const auto observed=cost.image(counts.tex.Get());
        Check out{cost.image(tiles.tex.Get())};
        std::vector<UINT> ref(size_t(nx)*(ny+1)),expected(size_t(nx)*ny);
        for(UINT y=0;y<h;++y)for(UINT x=0;x<w;++x) {
            const UINT i=y*w+x;
            if(!trace)require(!mark[i] || mark[i]==65535u,"Expected binary first-pass marks");
            const bool wide=oldZ[i]!=newZ[i] || ((old.c[i]^now.c[i])&0xffffffu);
            const bool local=fillA[i]!=fillB[i] || bool(ownA[i])!=bool(ownB[i]) ||
                             (useNormals && ((old.n[i]^now.n[i])&0xffffffu));
            UINT& t=ref[(y/16)*nx+x/16];
            if(wide || local) {++out.changed;t|=1;t+=1u<<8;}
            if(wide) {t|=2;ref[nx*ny]|=trace?trace->bit(x,y):1u;}
            if(!trace && !mark[i] && oldZ[i] && !ownA[i]) {++out.remote;t|=4;t+=1u<<17;}
        }
        require(ref==observed,"Post-recovery classification differs from attachment bytes");
        for(UINT mask=ref[nx*ny];mask;mask&=mask-1)++out.changedBins;
        for(UINT y=0;y<ny;++y)for(UINT x=0;x<nx;++x) {
            const UINT i=y*nx+x;
            if(ref[i]&1u) {++out.dirty;expected[i]|=1;}
            if(ref[i]&2u)for(UINT j=y?y-1:0;j<=std::min(y+1,ny-1);++j)
                for(UINT k=x?x-1:0;k<=std::min(x+1,nx-1);++k)expected[j*nx+k]|=1;
            if(trace) {
                if(tapA[i]&ref[nx*ny])expected[i]|=2;
            } else if((ref[i]&4u) && ref[nx*ny])expected[i]|=2;
        }
        require(expected==out.mask,"Post-recovery local and distant tile union failed");
        for(UINT y=0;y<ny;++y)for(UINT x=0;x<nx;++x) {
            const UINT n=std::min(16u,w-16*x)*std::min(16u,h-16*y);
            const UINT i=y*nx+x,reason=out.mask[i];
            if(trace) {
                if(tapA[i]) {++out.remoteTiles;out.remote+=n;}
                // A different attempted tap pattern on a supposedly
                // reusable tile is a failed proof even on matching RGB.
                if(!reason && tapA[i]!=tapB[i])++out.missed;
            }
            if(reason&1u)out.localArea+=n;
            if(reason==2u)out.remoteArea+=n;
            if(reason)out.totalArea+=n;
        }
        return out;
    }
};

inline void header(bool precise) {
    std::fputs("pose,w,h,case,clock,samples,guard,halo,changed_px,commit_px,shaded_px,cache_bytes,scratch_bytes,"
              "full_ms,cache_ms,partial_ms,resolve_ms,sparse_total_ms,speedup,full_issue_ms,sparse_issue_ms,"
              "stale_rgba,stale_z,bad_rgba,bad_z,bad_inside,bad_outside,detect_ms,changed_tiles,post_changed_px,"
              "local_px,",stdout);
    std::fputs(precise?"remote_possible_tile_px":"remote_candidates_px",stdout);
    std::fputs(",remote_added_px,full_recover_ms,full_light_ms,recover_ms,light_ms,two_pass,normals,path",stdout);
    std::puts(precise?",remote_tiles,changed_bins,unmarked_trace_diff,stock_parent_ms,marked_parent_ms,"
                      "sparse_child_ms,stock_both_ms,marked_both_ms,both_speedup,stock_parent_issue_ms,"
                      "marked_parent_issue_ms,parent_bad_rgba,parent_bad_z,shader_bad_rgba,shader_bad_z":"");
}

template<class Harness>
bool run(Harness& cost,unsigned id,unsigned count,UINT w,UINT h,const Sample& scene,const Eye& eye,
         LitStereo::Layer layer,const Pixels& base,bool worstCases,bool precise) {
    const UINT pixels=w*h;
    require(w>=256 && h>=256 && base.c.size()==pixels && base.z.size()==pixels &&
            (base.n.empty() || base.n.size()==pixels),"Expected original frozen eye attachments");
    auto* ctx=cost.ctx.Get();
    auto& light=cost.candidate;
    const bool gpu=bool(cost.interval);
    constexpr auto srgb=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    Target parent(cost,w,h,srgb),full(cost,w,h,srgb),work(cost,w,h,srgb);
    Probe probe(cost,work,w,h,precise);
    std::unique_ptr<Target> marked;
    if(precise)marked=std::make_unique<Target>(cost,w,h,srgb);
    ComPtr<ID3D11Query> end;
    if(gpu) {
        D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP};
        check(cost.device->CreateQuery(&q,&end),"Resolve timestamp");
    }
    auto draw=[&](Target& to,const Upload& input,Probe* hooks) {
        light.selectCover(0,nullptr);
        light.sparseProbe=hooks;
        struct Reset {LitStereo& l;~Reset(){l.sparseProbe=nullptr;}} reset{light};
        require(light.draw(ctx,to.rt.Get(),w,h,eye,scene,to.readZ.Get(),true,false,true,false,true,
                           to.depth.Get(),true,0,layer,{},{},input.direction.Get()) && light.denseActive() &&
                (!hooks || hooks->done),"Dense recovered draw was not completed");
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    };
    Pixels old=base;
    occluder(old,w,h,0);
    Upload first(cost,w,h,old);
    // Fill both the measured-light history and the immutable half estimates
    // before recording the ordinary parent. No invalidation is allowed.
    first.reset(ctx,parent);
    draw(parent,first,nullptr);
    first.reset(ctx,parent);
    probe.begin(Probe::Mode::Parent,parent,first);
    draw(parent,first,&probe);
    probe.allocate(cost);
    std::vector<uint32_t> parentColor,parentZ;
    bool passed=true;
    const unsigned cases=worstCases?(base.n.empty()?7u:8u):3u;
    for(unsigned phase=0;phase<cases;++phase) {
        Pixels now=base;
        occluder(now,w,h,phase<3 || phase==5?phase:0);
        stress(now,w,h,phase);
        Upload child(cost,w,h,now);
        struct Timing {double total{},cache{},recover{},detect{},light{},resolve{},issue{},parent{},parentIssue{};} t[2]{};
        for(unsigned sample=0;sample<count+2;++sample)for(unsigned arm=0;arm<2;++arm) {
            const unsigned sparse=arm^(sample&1u);
            auto& a=t[sparse];
            if(precise) {
                // Re-run a full parent for each arm. Charge the variant
                // shader and the two transient snapshots inside recovery.
                auto& reference=sparse?*marked:parent;
                first.reset(ctx,reference);
                cost.finish();
                const auto start=Clock::now();
                if(gpu) {ctx->Begin(cost.interval.Get());ctx->End(cost.stamp[0].Get());}
                probe.begin(sparse?Probe::Mode::Mark:Probe::Mode::Full,reference,first);
                draw(reference,first,&probe);
                if(gpu) {ctx->End(end.Get());ctx->End(cost.interval.Get());}
                const auto issued=Clock::now();
                cost.finish();
                if(sample>=2) {
                    a.parentIssue+=std::chrono::duration<double,std::milli>(issued-start).count();
                    if(gpu) {
                        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq{};
                        UINT64 firstTime{},lastTime{};
                        require(ctx->GetData(cost.interval.Get(),&freq,sizeof freq,0)==S_OK && !freq.Disjoint &&
                                freq.Frequency && ctx->GetData(cost.stamp[0].Get(),&firstTime,sizeof firstTime,0)==S_OK &&
                                ctx->GetData(end.Get(),&lastTime,sizeof lastTime,0)==S_OK && lastTime>=firstTime,
                                "Invalid parent interval");
                        a.parent+=1000.*double(lastTime-firstTime)/double(freq.Frequency);
                    } else a.parent+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
                }
            }
            auto& to=sparse?work:full;
            child.reset(ctx,to); // both arms start after complete geometry
            cost.finish();
            const auto start=Clock::now();
            if(gpu) {ctx->Begin(cost.interval.Get());ctx->End(cost.stamp[0].Get());}
            if(sparse)probe.retain(ctx,first,precise?*marked:parent);
            if(gpu)ctx->End(cost.stamp[1].Get());
            probe.begin(sparse?Probe::Mode::Sparse:Probe::Mode::Full,to,child,
                        cost.stamp[2].Get(),cost.stamp[3].Get());
            draw(to,child,&probe);
            if(gpu)ctx->End(cost.stamp[4].Get());
            if(sparse)probe.resolve(ctx);
            if(gpu) {ctx->End(end.Get());ctx->End(cost.interval.Get());}
            const auto issued=Clock::now();
            cost.finish();
            if(sample<2)continue;
            a.issue+=std::chrono::duration<double,std::milli>(issued-start).count();
            if(gpu) {
                D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq{};
                require(ctx->GetData(cost.interval.Get(),&freq,sizeof freq,0)==S_OK && !freq.Disjoint &&
                        freq.Frequency,"Invalid recovered timing interval");
                UINT64 stamps[6]{};
                for(unsigned j=0;j<6;++j) {
                    auto* q=j<5?cost.stamp[j].Get():end.Get();
                    require(ctx->GetData(q,&stamps[j],sizeof(UINT64),0)==S_OK && (!j || stamps[j]>=stamps[j-1]),
                            "Missing recovered timestamp");
                }
                const double ms=1000./double(freq.Frequency);
                a.cache+=ms*(stamps[1]-stamps[0]);
                a.recover+=ms*(stamps[2]-stamps[1]);
                a.detect+=ms*(stamps[3]-stamps[2]);
                a.light+=ms*(stamps[4]-stamps[3]);
                a.resolve+=ms*(stamps[5]-stamps[4]);
                a.total+=ms*(stamps[5]-stamps[0]);
            } else a.total+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        }
        // Only the checks read back. Repeat the unmodified dense arm to
        // capture intermediate state and reject a drifting reference.
        const auto fullColor=cost.image(full.color.Get()),fullZ=cost.image(full.z.Get());
        const auto result=cost.image(work.color.Get()),resultZ=cost.image(work.z.Get());
        if(precise || parentColor.empty()) {
            parentColor=cost.image(parent.color.Get());parentZ=cost.image(parent.z.Get());
        }
        UINT pColor=0,pZ=0,sColor=0,sZ=0;
        auto differences=[](const auto& left,const auto& right) {
            require(left.size()==right.size(),"Mismatched reference dimensions");
            UINT changed=0;
            for(size_t i=0;i<left.size();++i)changed+=left[i]!=right[i];
            return changed;
        };
        if(precise) {
            pColor=differences(parentColor,cost.image(marked->color.Get()));
            pZ=differences(parentZ,cost.image(marked->z.Get()));
        }
        child.reset(ctx,full);
        probe.begin(Probe::Mode::Validate,full,child);
        draw(full,child,&probe);
        sColor=differences(fullColor,cost.image(full.color.Get()));
        sZ=differences(fullZ,cost.image(full.z.Get()));
        require(precise || (!sColor && !sZ),"Unstable full reference");
        const auto m=probe.verify(cost,old,now,parentZ,fullZ);
        UINT changed=0,stale=0,staleZ=0,bad=0,badZ=0,inside=0,outside=0;
        for(UINT i=0;i<pixels;++i) {
            changed+=old.c[i]!=now.c[i] || old.z[i]!=now.z[i] || (!old.n.empty() && old.n[i]!=now.n[i]);
            stale+=parentColor[i]!=fullColor[i];staleZ+=parentZ[i]!=fullZ[i];
            const bool c=result[i]!=fullColor[i],z=resultZ[i]!=fullZ[i];
            if(!c && !z)continue;
            if(!bad && !badZ)
                std::fprintf(stderr,"Pose %u phase %u first mismatch (%u,%u) dense/recovered RGBA %08x/%08x Z %08x/%08x\n",
                    id,phase,i%w,i/w,fullColor[i],result[i],fullZ[i],resultZ[i]);
            bad+=c;badZ+=z;
            if(m.mask[((i/w)/16)*probe.nx+(i%w)/16])++inside;else ++outside;
        }
        const auto& a=t[0];const auto& b=t[1];
        // Never credit a noisy parent speedup to the child. Include
        // actual combined timings separately for the end-to-end ratio.
        const double charged=b.total+std::max(0.,b.parent-a.parent);
        auto ms=[&](double n){return gpu?n/count:-1.;};
        constexpr const char* names[]{"unchanged","crossing","crossing_edits","distant","scatter","fast","full","normals"};
        const char* name=names[phase];
        std::printf("%u,%u,%u,%s,%s,%u,16,0,%u,%u,%u,%u,%u,%.5f,%.5f,%.5f,%.5f,%.5f,%.4f,%.5f,%.5f,"
                    "%u,%u,%u,%u,%u,%u,%.5f,%u,%u,%u,%u,%u,%.5f,%.5f,%.5f,%.5f,%u,%u,%u",
                    id,w,h,name,gpu?"gpu":"wall",count,changed,m.totalArea,m.totalArea,probe.cacheBytes(),probe.scratchBytes(),
                    a.total/count,ms(b.cache),ms(b.recover+b.light),ms(b.resolve),charged/count,
                    charged>0?a.total/charged:0.,a.issue/count,b.issue/count,stale,staleZ,bad,badZ,inside,outside,
                    ms(b.detect),m.dirty,m.changed,m.localArea,m.remote,m.remoteArea,
                    ms(a.recover),ms(a.light),ms(b.recover),ms(b.light),UINT(probe.twoPass),UINT(probe.useNormals),probe.path);
        if(precise) {
            const auto stock=a.parent+a.total,trial=b.parent+b.total;
            std::printf(",%u,%u,%u,%.5f,%.5f,%.5f,%.5f,%.5f,%.4f,%.5f,%.5f,%u,%u,%u,%u",
                        m.remoteTiles,m.changedBins,m.missed,a.parent/count,b.parent/count,b.total/count,
                        stock/count,trial/count,trial>0?stock/trial:0.,a.parentIssue/count,b.parentIssue/count,
                        pColor,pZ,sColor,sZ);
            if(m.missed || pColor || pZ || sColor || sZ)
                std::fprintf(stderr,"Pose %u case %s tap trace or instrumented parent/child disagreed with stock\n",id,name);
        }
        std::putchar('\n');
        const bool moving=phase==1 || phase==2 || phase==5;
        const bool control=phase?changed && (!moving || stale || staleZ):!changed && !stale && !staleZ && !m.totalArea;
        if(!control)std::fprintf(stderr,"Pose %u case %s failed unchanged or stale-parent control\n",id,name);
        passed&=control && !bad && !badZ && !m.missed && !pColor && !pZ && !sColor && !sZ;
    }
    return passed;
}
} // namespace sparse_light::recover
