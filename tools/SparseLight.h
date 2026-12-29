#pragma once
#ifndef GW2VR_TEST_SPARSE_LIGHT
#error "Standalone LightingCost experiment only"
#endif

// Included inside LightingCost's private namespace. This probes one recorded
// eye at a fixed camera with the ordinary dense recovery and lighting programs.
// --sparse uses the analytic footprint, --sparse-auto uses only input bytes
// to detect change in compute shaders. No second scene or image dump.
// GW2VR_SPARSE_GUARD and GW2VR_SPARSE_HALO default to 64 and 32 pixels
// (rounded up to whole tiles in auto). GW2VR_SPARSE_STRESS=1 adds the
// automatic scattered, distant, fast, full-eye and normal-only probes.
// Memory columns report logical resource sizes, excluding driver padding,
// shared lighting state, source fixtures and validation readback.
// The inner rectangle is allowed to replace cached pixels. Lighting draws a
// wider guard for taps into recovered neighbours. joinMeasured can reach
// outside any fixed local guard, so a mismatch anywhere fails the experiment.
namespace sparse_light {
struct Box {
    UINT l{},t{},r{},b{};
    UINT area() const {return (r-l)*(b-t);}
    bool contains(UINT x,UINT y) const {return l<=x && x<r && t<=y && y<b;}
    Box expand(UINT d,UINT w,UINT h) const {
        return {l>d?l-d:0,t>d?t-d:0,std::min(w,r+d),std::min(h,b+d)};
    }
};
struct Regions {
    Box box[4]{};
    void add(Box a) {
        // Avoid overdraw where two guard bands overlap. Degenerate rectangles
        // produce no triangles in the existing 64-rectangle cover shader.
        for(unsigned i=0;i<4;) {
            auto& b=box[i];
            if(!b.area() || a.l>=b.r || a.r<=b.l || a.t>=b.b || a.b<=b.t) {++i;continue;}
            a={std::min(a.l,b.l),std::min(a.t,b.t),std::max(a.r,b.r),std::max(a.b,b.b)};
            b={};i=0;
        }
        for(auto& b:box) if(!b.area()) {b=a;return;}
        throw std::runtime_error("Too many disjoint edits");
    }
    Regions expand(UINT d,UINT w,UINT h) const {
        Regions out;
        for(auto b:box) if(b.area()) out.add(b.expand(d,w,h));
        return out;
    }
    bool contains(UINT x,UINT y) const {
        for(auto b:box) if(b.contains(x,y)) return true;
        return false;
    }
    UINT area() const {
        UINT sum=0;
        for(auto b:box) sum+=b.area();
        return sum;
    }
    LensBands cover(UINT w,UINT h) const {
        LensBands bands{};
        for(unsigned i=0;i<4;++i) {
            const auto b=box[i];
            bands.rows[i]={float(b.l)/w,float(b.t)/h,float(b.r)/w,float(b.b)/h};
        }
        bands.fraction=float(area())/(w*h);
        require(bands.active(),"Damage covers the entire eye, reduce guard or halo");
        return bands;
    }
};
static_assert(sizeof(Regions)==4*16);

struct Pixels {
    std::vector<uint32_t> c,z,n;
};
// Render two poses of a small moving figure into the recorded native buffers.
// The fixture itself remains intact behind it, including occluding handrails.
// Hot spots add a depth-only patch and a separate material-only patch. The
// bounds come from the geometry, not from comparison with the finished eye.
inline Regions occluder(Pixels& dst,UINT w,UINT h,unsigned phase) {
    const int unit=int(std::min(w,h)/100);
    const int cx=int(w/2)+(phase==5?34:phase?3:-3)*unit,cy=int(h/2);
    const Box body{UINT(cx-8*unit),UINT(cy-16*unit),UINT(cx+8*unit),UINT(cy+16*unit)};
    Regions region;
    region.add(body);
    for(UINT y=body.t;y<body.b;++y) for(UINT x=body.l;x<body.r;++x) {
        const float u=float(int(x)-cx)/unit,v=float(int(y)-cy)/unit;
        const float a=std::abs(u);
        const bool head=u*u+(v+12)*(v+12)<8;
        const bool torso=v>=-10 && v<4 && a<3.5f-.05f*v;
        const bool arms=v>=-9 && v<2 && std::abs(a-4.4f-(v+9)*(phase?.24f:.06f))<.9f;
        const bool legs=v>=4 && v<16 && std::abs(a-1.65f-(v-4)*(phase?.05f:.12f))<1.3f;
        if(!(head || torso || arms || legs))continue;
        const size_t i=size_t(y)*w+x;
        float behind{};
        std::memcpy(&behind,&dst.z[i],4);
        const float d=.08f/(1.6f+.002f*u*u+.003f*v);
        if(!(d>behind)) continue;
        std::memcpy(&dst.z[i],&d,4);
        dst.c[i]=head?0xff80b8dau:legs?0xff492726u:((int(u+8)+int(v+16))&1)?0xff924b2au:0xffb76b36u;
        if(!dst.n.empty()) dst.n[i]=0xff008080u;
    }
    if(phase==2) for(unsigned k=0;k<2;++k) {
        const UINT px=k?w*4/5:w/5,py=k?h/4:h*3/4;
        const Box patch{px,py,px+UINT(unit),py+UINT(unit)};
        region.add(patch);
        for(UINT y=patch.t;y<patch.b;++y)for(UINT x=patch.l;x<patch.r;++x) {
            const size_t i=size_t(y)*w+x;
            if(k)dst.c[i]^=0x00ff7f80u;
            else {
                const float d=.08f/.9f;
                std::memcpy(&dst.z[i],&d,4);
            }
        }
    }
    return region;
}

// Additional automatic-mode probes. Distant edits share a strip but
// leave its centre untouched. Scatter single-pixel changes over many
// tiles. Force every pixel to change in the final bandwidth control.
inline void stress(Pixels& now,UINT w,UINT h,unsigned phase) {
    if(phase==3) {
        for(UINT y:{0u,h/2,h-1}) for(UINT x:{0u,15u,w-1})
            now.c[size_t(y)*w+x]^=0x005a2441u;
    } else if(phase==4) {
        for(UINT j=0;j<13;++j)for(UINT i=0;i<17;++i) {
            const UINT x=(i*w+w/2)/17,y=(j*h+h/2)/13;
            now.c[size_t(y)*w+x]^=0x00b49537u;
        }
    } else if(phase==6) {
        for(auto& c:now.c) c^=0x003f7f1fu;
    } else if(phase==7) {
        // Normal-only changes can be real yet have no effect where
        // the lighting program takes the directly observed colour.
        for(UINT y=h/3;y<h/3+16;++y)for(UINT x=w/3;x<w/3+16;++x)
            now.n[size_t(y)*w+x]^=0x00ffff00u;
    }
}

// Cache raw bytes, not filtered sRGB values. Both colour and the original
// D32_FLOAT visibility are selected per pixel into a new output attachment.
// The shader runs on the whole eye, including all untouched pixels.
struct Resolve {
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11DepthStencilState> always;
    ComPtr<ID3D11Buffer> cb;
    explicit Resolve(ID3D11Device* device,bool automatic) {
        static constexpr char shader[]=R"hlsl(
cbuffer Edits:register(b0) {uint4 regions[4];}
Texture2D<uint4> oldRGB:register(t0);
Texture2D<float> oldZ:register(t1);
Texture2D<uint4> newRGB:register(t2);
Texture2D<float> newZ:register(t3);
#ifdef GPU_MASK
Texture2D<uint> changedTiles:register(t4);
#endif
float4 vs(uint id:SV_VertexID):SV_POSITION {
    return float4(float2((id<<1)&2,id&2)*float2(2,-2)+float2(-1,1),0,1);
}
struct Out {uint4 color:SV_Target;float z:SV_Depth;};
Out ps(float4 p:SV_POSITION) {
    uint2 at=uint2(p.xy);
#ifdef GPU_MASK
    bool dirty=(changedTiles.Load(int3(at/16,0))&1u)!=0;
#else
    bool dirty=false;
    [unroll] for(uint i=0;i<4;++i)
        dirty=dirty || (all(at>=regions[i].xy) && all(at<regions[i].zw));
#endif
    Out o;
    [branch] if(dirty) {o.color=newRGB.Load(int3(at,0));o.z=newZ.Load(int3(at,0));}
    else {o.color=oldRGB.Load(int3(at,0));o.z=oldZ.Load(int3(at,0));}
    return o;
}
)hlsl";
        auto compile=[&](const char* entry,const char* model) {
            ComPtr<ID3DBlob> code,error;
            const D3D_SHADER_MACRO mode[]={{"GPU_MASK","1"},{nullptr,nullptr}};
            const auto hr=D3DCompile(shader,sizeof(shader)-1,"SparseLight",automatic?mode:nullptr,nullptr,entry,model,
                                     D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error);
            if(FAILED(hr))throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"Sparse shader");
            return code;
        };
        auto v=compile("vs","vs_5_0"),p=compile("ps","ps_5_0");
        check(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs),"Sparse VS");
        check(device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps),"Sparse PS");
        D3D11_DEPTH_STENCIL_DESC state{};
        state.DepthEnable=TRUE;state.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;state.DepthFunc=D3D11_COMPARISON_ALWAYS;
        check(device->CreateDepthStencilState(&state,&always),"Sparse Z state");
        if(automatic) return;
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=sizeof(Regions);d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        check(device->CreateBuffer(&d,nullptr,&cb),"Sparse bounds");
    }
    void apply(ID3D11DeviceContext* ctx,UINT w,UINT h,const Regions& edits,ID3D11ShaderResourceView** srvs,
               ID3D11RenderTargetView* out,ID3D11DepthStencilView* z) const {
        if(cb)ctx->UpdateSubresource(cb.Get(),0,nullptr,&edits,0,0);
        const D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
        ctx->RSSetState(nullptr);ctx->RSSetViewports(1,&vp);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        ctx->OMSetDepthStencilState(always.Get(),0);
        ctx->OMSetRenderTargets(1,&out,z);
        ctx->IASetInputLayout(nullptr);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs.Get(),nullptr,0);ctx->GSSetShader(nullptr,nullptr,0);
        ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->PSSetConstantBuffers(0,1,cb.GetAddressOf());
        ctx->PSSetShaderResources(0,5,srvs);
        ctx->Draw(3,0);
        ID3D11ShaderResourceView* empty[5]{};
        ID3D11Buffer* blank=nullptr;
        ctx->PSSetShaderResources(0,5,empty);
        ctx->PSSetConstantBuffers(0,1,&blank);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->OMSetDepthStencilState(nullptr,0);
    }
};

struct Target {
    ComPtr<ID3D11Texture2D> color,z;
    ComPtr<ID3D11RenderTargetView> rt;
    ComPtr<ID3D11DepthStencilView> depth;
    ComPtr<ID3D11ShaderResourceView> raw,readZ;
    template<class Harness>
    Target(Harness& h,UINT w,UINT rows,DXGI_FORMAT render) {
        const UINT read=D3D11_BIND_SHADER_RESOURCE;
        color=h.texture(w,rows,DXGI_FORMAT_R8G8B8A8_TYPELESS,read|(render?UINT(D3D11_BIND_RENDER_TARGET):0u));
        z=h.texture(w,rows,DXGI_FORMAT_R32_TYPELESS,read|(render?UINT(D3D11_BIND_DEPTH_STENCIL):0u));
        raw=h.srv(color.Get(),DXGI_FORMAT_R8G8B8A8_UINT);
        readZ=h.srv(z.Get(),DXGI_FORMAT_R32_FLOAT);
        if(!render) return;
        D3D11_RENDER_TARGET_VIEW_DESC r{};
        r.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;r.Format=render;
        check(h.device->CreateRenderTargetView(color.Get(),&r,&rt),"Sparse target");
        D3D11_DEPTH_STENCIL_VIEW_DESC d{};
        d.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;d.Format=DXGI_FORMAT_D32_FLOAT;
        check(h.device->CreateDepthStencilView(z.Get(),&d,&depth),"Sparse depth");
    }
};

// Device-only detection. Each count is the exact number of unequal
// RGBA8/D32/normal pixels in a 16x16 tile. Two separable box dilations give
// a commit mask and a wider shade mask. The 64-row lens draw may overdraw
// between distant edits, but no such pixel is committed on that basis.
struct Detector {
    static constexpr UINT tile=16,rows=64;
    struct Grid {
        ComPtr<ID3D11Texture2D> image;
        ComPtr<ID3D11ShaderResourceView> read;
        ComPtr<ID3D11UnorderedAccessView> write;
    } counts,across,tiles,rects;
    ComPtr<ID3D11Texture2D> before[3];
    ComPtr<ID3D11ShaderResourceView> raw[3],currentZ;
    ComPtr<ID3D11ComputeShader> compare,xPass,yPass,pack;
    ComPtr<ID3D11Buffer> params;
    UINT width,height,nx,ny,radius,extent;
    bool normals;
    LensBands active{};
    static constexpr UINT divide(UINT n) {return (n+tile-1)/tile;}
    template<class Harness>
    Detector(Harness& h,Target& work,UINT w,UINT height_,UINT guard,UINT halo,bool haveNormals):
        width(w),height(height_),nx(divide(w)),ny(divide(height_)),
        radius(divide(guard)),extent(radius+divide(halo)),normals(haveNormals) {
        static_assert(rows==LensBands::count);
        auto* device=h.device.Get();
        auto grid=[&](Grid& g,UINT x,UINT y,DXGI_FORMAT format) {
            g.image=h.texture(x,y,format,D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS);
            g.read=h.srv(g.image.Get(),format);
            check(device->CreateUnorderedAccessView(g.image.Get(),nullptr,&g.write),"Sparse mask output");
        };
        for(auto* g:{&counts,&across,&tiles}) grid(*g,nx,ny,DXGI_FORMAT_R32_UINT);
        grid(rects,rows,1,DXGI_FORMAT_R32G32B32A32_FLOAT);
        for(unsigned i=0;i<(normals?3u:2u);++i) {
            const auto type=i==1?DXGI_FORMAT_R32_TYPELESS:DXGI_FORMAT_R8G8B8A8_TYPELESS;
            before[i]=h.texture(width,height,type,D3D11_BIND_SHADER_RESOURCE);
            raw[i]=h.srv(before[i].Get(),i==1?DXGI_FORMAT_R32_UINT:DXGI_FORMAT_R8G8B8A8_UINT);
        }
        currentZ=h.srv(work.z.Get(),DXGI_FORMAT_R32_UINT);
        const UINT values[]{width,height,nx,ny,radius,extent,UINT(normals),0};
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=sizeof values;b.Usage=D3D11_USAGE_IMMUTABLE;b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SUBRESOURCE_DATA initial{values};
        check(device->CreateBuffer(&b,&initial,&params),"Mask dimensions");
        // selectCover's CPU argument just selects the lens code path. Its
        // static contents are never read by the GPU-bounds vertex program.
        active.fraction=.5f;
        active.rows[0]={0,0,.5f,1};
        static constexpr char shader[]=R"hlsl(
cbuffer Shape:register(b0) {
    uint2 imageSize, gridSize;
    uint commitRadius, shadeRadius, useNormals, spare;
}
Texture2D<uint4> oldColor:register(t0);
Texture2D<uint> oldDepth:register(t1);
Texture2D<uint4> oldNormal:register(t2);
Texture2D<uint4> newColor:register(t3);
Texture2D<uint> newDepth:register(t4);
Texture2D<uint4> newNormal:register(t5);
Texture2D<uint> inputMask:register(t6);
RWTexture2D<uint> result:register(u0);
RWTexture2D<float4> bands:register(u1);
groupshared uint hits;
[numthreads(16,16,1)]
void detect(uint3 p:SV_DispatchThreadID,uint3 g:SV_GroupID,uint lane:SV_GroupIndex) {
    if(!lane) hits=0;
    GroupMemoryBarrierWithGroupSync();
    if(all(p.xy<imageSize)) {
        int3 q=int3(p.xy,0);
        bool differs=any(oldColor.Load(q)!=newColor.Load(q)) || oldDepth.Load(q)!=newDepth.Load(q);
        if(useNormals) differs=differs || any(oldNormal.Load(q)!=newNormal.Load(q));
        if(differs) InterlockedAdd(hits,1);
    }
    GroupMemoryBarrierWithGroupSync();
    if(!lane) result[g.xy]=hits;
}
uint spread(uint2 at,int2 axis,bool first) {
    uint bits=0;
    int radius=int(shadeRadius);
    [loop] for(int i=-radius;i<=radius;++i) {
        int2 p=int2(at)+axis*i;
        if(any(p<0) || any(p>=int2(gridSize))) continue;
        uint occupied=inputMask.Load(int3(p,0));
        if(first) occupied=occupied?3u:0u;
        bits|=occupied&(abs(i)<=int(commitRadius)?3u:2u);
        if(bits==3u) break;
    }
    return bits;
}
[numthreads(8,8,1)]
void expandX(uint3 p:SV_DispatchThreadID) {
    if(all(p.xy<gridSize)) result[p.xy]=spread(p.xy,int2(1,0),true);
}
[numthreads(8,8,1)]
void expandY(uint3 p:SV_DispatchThreadID) {
    if(all(p.xy<gridSize)) result[p.xy]=spread(p.xy,int2(0,1),false);
}
groupshared uint lowX,highX;
[numthreads(64,1,1)]
void compact(uint3 g:SV_GroupID,uint lane:SV_GroupIndex) {
    if(!lane) {lowX=gridSize.x;highX=0;}
    GroupMemoryBarrierWithGroupSync();
    uint y0=g.x*gridSize.y/64,y1=(g.x+1)*gridSize.y/64;
    uint lo=gridSize.x,hi=0;
    for(uint y=y0;y<y1;++y)
        for(uint x=lane;x<gridSize.x;x+=64)
            if((inputMask.Load(int3(x,y,0))&2u)!=0) {lo=min(lo,x);hi=max(hi,x+1);}
    if(hi) {InterlockedMin(lowX,lo);InterlockedMax(highX,hi);}
    GroupMemoryBarrierWithGroupSync();
    if(!lane) {
        uint4 edges=uint4(lowX,y0,highX,y1)*16;
        bands[uint2(g.x,0)]=highX>lowX ? float4(min(edges,imageSize.xyxy))/float4(imageSize.xyxy) : 0;
    }
}
)hlsl";
        auto compile=[&](const char* entry,ComPtr<ID3D11ComputeShader>& cs) {
            ComPtr<ID3DBlob> code,error;
            if(FAILED(D3DCompile(shader,sizeof(shader)-1,"SparseMask",nullptr,nullptr,entry,"cs_5_0",
                                 D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error)))
                throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"Sparse mask CS");
            check(device->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&cs),"Sparse mask CS");
        };
        compile("detect",compare);compile("expandX",xPass);compile("expandY",yPass);compile("compact",pack);
    }
    UINT cacheBytes() const {return width*height*(normals?12u:8u);}
    UINT scratchBytes() const {return nx*ny*12+rows*16+32;}
    void retain(ID3D11DeviceContext* ctx,ID3D11Texture2D* c,ID3D11Texture2D* z,ID3D11Texture2D* n) {
        ctx->CopyResource(before[0].Get(),c);ctx->CopyResource(before[1].Get(),z);
        if(normals)ctx->CopyResource(before[2].Get(),n);
    }
    void derive(ID3D11DeviceContext* ctx,Target& child,ID3D11ShaderResourceView* direction) {
        ID3D11ShaderResourceView* inputs[]{raw[0].Get(),raw[1].Get(),raw[2].Get(),
                                          child.raw.Get(),currentZ.Get(),direction};
        ID3D11ShaderResourceView* empty[7]{};
        ID3D11UnorderedAccessView* blank=nullptr;
        ID3D11Buffer* none=nullptr;
        ctx->CSSetConstantBuffers(0,1,params.GetAddressOf());
        ctx->CSSetShaderResources(0,6,inputs);
        ctx->CSSetUnorderedAccessViews(0,1,counts.write.GetAddressOf(),nullptr);
        ctx->CSSetShader(compare.Get(),nullptr,0);
        ctx->Dispatch(nx,ny,1);
        ctx->CSSetUnorderedAccessViews(0,1,&blank,nullptr);
        ctx->CSSetShaderResources(0,6,empty);
        auto pass=[&](Grid& from,Grid& to,ID3D11ComputeShader* cs,bool last=false) {
            ctx->CSSetShaderResources(6,1,from.read.GetAddressOf());
            ctx->CSSetUnorderedAccessViews(last?1:0,1,to.write.GetAddressOf(),nullptr);
            ctx->CSSetShader(cs,nullptr,0);
            ctx->Dispatch(last?rows:(nx+7)/8,last?1:(ny+7)/8,1);
            ctx->CSSetUnorderedAccessViews(last?1:0,1,&blank,nullptr);
            ctx->CSSetShaderResources(6,1,empty);
        };
        pass(counts,across,xPass.Get());pass(across,tiles,yPass.Get());pass(tiles,rects,pack.Get(),true);
        ctx->CSSetConstantBuffers(0,1,&none);
        ctx->CSSetShader(nullptr,nullptr,0);
        ctx->VSSetShaderResources(8,1,rects.read.GetAddressOf());
    }
    struct Check {
        std::vector<UINT> mask;
        UINT occupied{},commit{},shade{},covered{};
    };
    // Readback only after both arms have completed. Independently verify
    // every count, every accepted tile and every output rectangle.
    template<class Harness>
    Check verify(Harness& h,const Pixels& a,const Pixels& b) const {
        auto rawCounts=h.image(counts.image.Get()),bands=h.image(rects.image.Get());
        Check result{h.image(tiles.image.Get())};
        std::vector<UINT> expected(size_t(nx)*ny),flags(expected.size());
        for(UINT y=0;y<height;++y)for(UINT x=0;x<width;++x) {
            const size_t i=size_t(y)*width+x;
            expected[(y/tile)*nx+x/tile]+=a.c[i]!=b.c[i] || a.z[i]!=b.z[i] || (normals && a.n[i]!=b.n[i]);
        }
        require(rawCounts==expected,"GPU change counts differ from raw input bytes");
        for(UINT y=0;y<ny;++y)for(UINT x=0;x<nx;++x) if(expected[y*nx+x]) {
            ++result.occupied;
            for(UINT j=y>extent?y-extent:0;j<=std::min(ny-1,y+extent);++j)
                for(UINT i=x>extent?x-extent:0;i<=std::min(nx-1,x+extent);++i) {
                    const bool close=i+radius>=x && i<=x+radius && j+radius>=y && j<=y+radius;
                    flags[j*nx+i]|=close?3u:2u;
                }
        }
        require(result.mask==flags,"GPU dilation differs from tile oracle");
        for(UINT band=0;band<rows;++band) {
            UINT left=nx,right=0;
            const UINT top=band*ny/rows,bottom=(band+1)*ny/rows;
            for(UINT y=top;y<bottom;++y)for(UINT x=0;x<nx;++x) {
                const UINT n=std::min(tile,width-x*tile)*std::min(tile,height-y*tile);
                const auto m=flags[y*nx+x];
                if(m&1)result.commit+=n;
                if(m&2) {left=std::min(left,x);right=std::max(right,x+1);result.shade+=n;}
            }
            const Box bandBox=right?Box{left*tile,top*tile,std::min(width,right*tile),std::min(height,bottom*tile)}:Box{};
            result.covered+=bandBox.area();
            float f[4];
            std::memcpy(f,bands.data()+4*band,sizeof f);
            require(std::abs(f[0]*width-bandBox.l)<.01f && std::abs(f[1]*height-bandBox.t)<.01f &&
                    std::abs(f[2]*width-bandBox.r)<.01f && std::abs(f[3]*height-bandBox.b)<.01f,
                    "GPU cover misses or adds an unexpected strip");
        }
        return result;
    }
};
inline void header(bool automatic) {
    std::fputs("pose,w,h,case,clock,samples,guard,halo,changed_px,commit_px,shaded_px,cache_bytes,scratch_bytes,"
              "full_ms,cache_ms,partial_ms,resolve_ms,sparse_total_ms,speedup,full_issue_ms,sparse_issue_ms,"
              "stale_rgba,stale_z,bad_rgba,bad_z,bad_inside,bad_outside",stdout);
    std::puts(automatic?",detect_ms,changed_tiles,requested_px,strip_extra_px":"");
}

template<class Harness>
bool run(Harness& cost,unsigned id,unsigned count,UINT w,UINT h,const Sample& scene,const Eye& eye,
         LitStereo::Layer layer,ID3D11Texture2D* baseColor,ID3D11Texture2D* baseDepth,
         ID3D11ShaderResourceView* normals,unsigned guard,unsigned halo,Pixels* fixture,bool worstCases) {
    require(w>=256 && h>=256 && guard<=256 && halo<=256,"Invalid size or sparse guard");
    const UINT pixels=w*h;
    constexpr auto srgb=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    auto* ctx=cost.ctx.Get();
    auto& light=cost.candidate;
    const bool gpu=bool(cost.interval);
    const bool automatic=fixture!=nullptr;
    require(!worstCases || automatic,"GW2VR_SPARSE_STRESS requires --sparse-auto");
    Resolve resolve(cost.device.Get(),automatic);
    // Parent and work model the ordinary attachments. Charge the cache,
    // extra resolve surface and (in automatic mode) all detector resources.
    Target parent(cost,w,h,srgb),work(cost,w,h,srgb),cache(cost,w,h,DXGI_FORMAT_UNKNOWN),
           output(cost,w,h,DXGI_FORMAT_R8G8B8A8_UINT);
    Pixels base=automatic?std::move(*fixture):Pixels{cost.image(baseColor),cost.image(baseDepth),{}};
    if(normals && !automatic) {
        ComPtr<ID3D11Resource> r;
        ComPtr<ID3D11Texture2D> t;
        normals->GetResource(&r);check(r.As(&t),"Sparse eye normals");
        base.n=cost.image(t.Get());
    }
    require(base.c.size()>=pixels && base.z.size()>=pixels && (!normals || base.n.size()>=pixels),
            "Missing native input bytes");
    std::unique_ptr<Detector> detector;
    if(automatic)detector=std::make_unique<Detector>(cost,work,w,h,guard,halo,normals!=nullptr);
    auto draw=[&](Target& to,const LensBands* mask,ID3D11ShaderResourceView* direction) {
        const float fraction=light.selectCover(0,mask);
        require(!mask || fraction==mask->fraction,"Cropped lighting unavailable");
        require(light.draw(ctx,to.rt.Get(),w,h,eye,scene,to.readZ.Get(),true,false,true,false,true,
                           to.depth.Get(),true,0,layer,{},{},direction) && light.denseActive(),"Sparse draw");
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    };
    struct Directions {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> rgb,raw;
    };
    auto direction=[&](const Pixels& p) {
        Directions n;
        if(p.n.empty())return n;
        n.texture=cost.texture(w,h,DXGI_FORMAT_R8G8B8A8_TYPELESS,D3D11_BIND_SHADER_RESOURCE,p.n.data());
        n.rgb=cost.srv(n.texture.Get(),DXGI_FORMAT_R8G8B8A8_UNORM);
        if(automatic)n.raw=cost.srv(n.texture.Get(),DXGI_FORMAT_R8G8B8A8_UINT);
        return n;
    };
    Pixels old=base;
    const Regions original=occluder(old,w,h,0);
    auto oldDirection=direction(old);
    auto oldNative=cost.texture(w,h,srgb,D3D11_BIND_SHADER_RESOURCE,old.c.data());
    auto oldZ=cost.texture(w,h,DXGI_FORMAT_R32_TYPELESS,D3D11_BIND_SHADER_RESOURCE,old.z.data());
    // Establish the very same light estimates for all succeeding draws.
    // No source, clock, view, sky or illumination advance between arms.
    for(int i=0;i<2;++i) {
        ctx->CopyResource(parent.color.Get(),oldNative.Get());
        ctx->CopyResource(parent.z.Get(),oldZ.Get());
        draw(parent,nullptr,oldDirection.rgb.Get());
    }
    std::vector<uint32_t> oldColor,oldDepth;
    bool passed=true;
    const unsigned cases=worstCases?(normals?8u:7u):3u;
    for(unsigned phase=0;phase<cases;++phase) {
        Pixels now=base;
        Regions damage=occluder(now,w,h,phase<3 || phase==5?phase:0);
        if(automatic)stress(now,w,h,phase);
        else damage.add(original.box[0]);
        const Regions commit=automatic?Regions{}:damage.expand(guard,w,h);
        const Regions crop=automatic?Regions{}:commit.expand(halo,w,h);
        const auto cover=automatic?detector->active:crop.cover(w,h);
        auto current=direction(now);
        auto native=cost.texture(w,h,srgb,D3D11_BIND_SHADER_RESOURCE,now.c.data());
        auto nativeZ=cost.texture(w,h,DXGI_FORMAT_R32_TYPELESS,D3D11_BIND_SHADER_RESOURCE,now.z.data());
        ID3D11ShaderResourceView* views[]{cache.raw.Get(),cache.readZ.Get(),work.raw.Get(),work.readZ.Get(),
                                         automatic?detector->tiles.read.Get():nullptr};
        struct Timing {double total{},cache{},detect{},draw{},resolve{},issue{};} times[2]{};
        std::vector<uint32_t> fullColor,fullDepth;
        for(unsigned sample=0;sample<count+2;++sample) for(unsigned arm=0;arm<2;++arm) {
            const unsigned sparse=arm^(sample&1u);
            // Both arms begin with identical complete native inputs. Fixture
            // upload, warm-up, reference acquisition and readback are excluded.
            ctx->CopyResource(work.color.Get(),native.Get());
            ctx->CopyResource(work.z.Get(),nativeZ.Get());
            cost.finish();
            const auto start=Clock::now();
            auto mark=[&](unsigned i){if(gpu)ctx->End(cost.stamp[i].Get());};
            if(gpu)ctx->Begin(cost.interval.Get());
            mark(0);
            if(sparse) {
                // Charge capture of an independent parent afresh per sibling.
                ctx->CopyResource(cache.color.Get(),parent.color.Get());
                ctx->CopyResource(cache.z.Get(),parent.z.Get());
                if(automatic)detector->retain(ctx,oldNative.Get(),oldZ.Get(),oldDirection.texture.Get());
            }
            mark(1);
            if(sparse && automatic)detector->derive(ctx,work,current.raw.Get());
            mark(2);
            draw(work,sparse?&cover:nullptr,current.rgb.Get());
            if(sparse && automatic) {
                ID3D11ShaderResourceView* blank=nullptr;
                ctx->VSSetShaderResources(8,1,&blank);
            }
            mark(3);
            if(sparse)resolve.apply(ctx,w,h,commit,views,output.rt.Get(),output.depth.Get());
            mark(4);
            if(gpu)ctx->End(cost.interval.Get());
            const auto issued=Clock::now();
            cost.finish();
            if(sample<2)continue;
            auto& t=times[sparse];
            t.issue+=std::chrono::duration<double,std::milli>(issued-start).count();
            if(gpu) {
                D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq{};
                require(ctx->GetData(cost.interval.Get(),&freq,sizeof freq,0)==S_OK && !freq.Disjoint &&
                        freq.Frequency,"Invalid sparse timing interval");
                UINT64 stamps[5]{};
                for(unsigned j=0;j<5;++j)
                    require(ctx->GetData(cost.stamp[j].Get(),&stamps[j],sizeof(UINT64),0)==S_OK &&
                            (!j || stamps[j]>=stamps[j-1]),"Missing sparse timestamp");
                const double ms=1000./double(freq.Frequency);
                t.cache+=ms*(stamps[1]-stamps[0]);
                t.detect+=ms*(stamps[2]-stamps[1]);
                t.draw+=ms*(stamps[3]-stamps[2]);
                t.resolve+=ms*(stamps[4]-stamps[3]);
                t.total+=ms*(stamps[4]-stamps[0]);
            } else t.total+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            if(!sparse && sample==count+1) {
                fullColor=cost.image(work.color.Get());
                fullDepth=cost.image(work.z.Get());
            }
        }
        const auto actual=cost.image(output.color.Get()),actualDepth=cost.image(output.z.Get());
        if(oldColor.empty()) {
            oldColor=cost.image(parent.color.Get());oldDepth=cost.image(parent.z.Get());
        }
        Detector::Check mask;
        if(automatic)mask=detector->verify(cost,old,now);
        UINT changed=0,stale=0,staleZ=0,bad=0,badZ=0,inside=0,outside=0;
        for(UINT i=0;i<pixels;++i) {
            if(old.c[i]!=now.c[i] || old.z[i]!=now.z[i] || (!old.n.empty() && old.n[i]!=now.n[i])) {
                if(!automatic)require(damage.contains(i%w,i/w),"Edit outside explicit rectangle");
                ++changed;
            }
            stale+=oldColor[i]!=fullColor[i];staleZ+=oldDepth[i]!=fullDepth[i];
            const bool c=actual[i]!=fullColor[i],z=actualDepth[i]!=fullDepth[i];
            if(c || z) {
                if(!bad && !badZ)
                    std::fprintf(stderr,"Pose %u case %u first mismatch (%u,%u) full/sparse RGBA %08x/%08x Z %08x/%08x\n",
                                 id,phase,i%w,i/w,fullColor[i],actual[i],fullDepth[i],actualDepth[i]);
                bad+=c;badZ+=z;
                const bool used=automatic?(mask.mask[((i/w)/Detector::tile)*detector->nx+(i%w)/Detector::tile]&1u)!=0
                                         :commit.contains(i%w,i/w);
                if(used) ++inside;else ++outside;
            }
        }
        const auto& a=times[0];const auto& b=times[1];
        constexpr const char* names[]{"unchanged","crossing","crossing_edits","distant","scatter","fast","full","normals"};
        const char* name=names[phase];
        std::printf("%u,%u,%u,%s,%s,%u,%u,%u,%u,%u,%u,%u,%u,%.5f,%.5f,%.5f,%.5f,%.5f,%.4f,%.5f,%.5f,%u,%u,%u,%u,%u,%u",
                    id,w,h,name,gpu?"gpu":"wall",count,guard,halo,changed,automatic?mask.commit:commit.area(),
                    automatic?mask.covered:crop.area(),pixels*8+(automatic?detector->cacheBytes():0),
                    pixels*8+UINT(sizeof cover.rows)+(automatic?detector->scratchBytes():UINT(sizeof(Regions))),
                    a.total/count,gpu?b.cache/count:-1.,gpu?b.draw/count:-1.,gpu?b.resolve/count:-1.,b.total/count,
                    b.total>0?a.total/b.total:0.,a.issue/count,b.issue/count,stale,staleZ,bad,badZ,inside,outside);
        if(automatic)std::printf(",%.5f,%u,%u,%u",gpu?b.detect/count:-1.,mask.occupied,mask.shade,mask.covered-mask.shade);
        std::putchar('\n');
        // A point edit may be invisible in a given capture. The occluder
        // cases must expose a difference if we deliberately reuse the parent.
        const bool moving=phase==1 || phase==2 || phase==5;
        const bool control=phase?changed && (!moving || stale || staleZ):!changed && !stale && !staleZ;
        if(!control)std::fprintf(stderr,"Pose %u case %s failed unchanged or stale-parent control\n",id,name);
        passed&=control && !bad && !badZ;
    }
    return passed;
}
} // namespace sparse_light
