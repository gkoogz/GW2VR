// Offline fixture only. Original and paired shaders are synthetic. No game
// shader is rewritten. This measures a homogeneous opaque run, including
// stream-output refreshes, two independent depth buffers and slice copies.
#include <d3d11_3.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include "ProjectionRows.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
using namespace vr;
using Microsoft::WRL::ComPtr;
using Matrix=std::array<float,16>;
using Clock=std::chrono::steady_clock;
using Buffer=ComPtr<ID3D11Buffer>;
using Texture=ComPtr<ID3D11Texture2D>;
using Blob=ComPtr<ID3DBlob>;
using Shader=ComPtr<ID3D11VertexShader>;
using Query=ComPtr<ID3D11Query>;
void expect(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}
void check(HRESULT hr,const char* why) {
    if(FAILED(hr)) {
        std::fprintf(stderr,"%s (0x%08lX)\n",why,static_cast<unsigned long>(hr));
        throw std::runtime_error(why);
    }
}
constexpr Matrix identity{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
struct Vertex {float x,y,z,red,green,blue,alpha,u,v;};
struct Output {float point[4],colour[4],uv[4];};
static_assert(sizeof(Vertex)==36 && sizeof(Output)==48);
constexpr UINT guard=7;
constexpr UINT sentinel=0x7fc0f00d;
constexpr char hlsl[]=R"(
cbuffer Rows : register(b0) {
    float4 camera[4];
    float4 objectRows[3];
    float4 pigment;
    float4 rightRows[4];
};
struct Input {float3 p:POSITION;float4 colour:COLOR0;float2 uv:TEXCOORD0;};
struct Stored {float4 p:POSITION;float4 colour:COLOR0;float4 uv:TEXCOORD0;};
struct Raster {
    float4 p:SV_Position;
    float4 colour:COLOR0;
    float4 uv:TEXCOORD0;
#ifdef BOTH
    uint view:SV_RenderTargetArrayIndex;
#endif
};
Raster project(Stored s,uint eye) {
    Raster r;
    r.colour=s.colour;
    r.uv=s.uv;
    r.p=float4(dot(s.p,camera[0]),dot(s.p,camera[1]),dot(s.p,camera[2]),dot(s.p,camera[3]));
#ifdef BOTH
    if(eye)r.p=float4(dot(s.p,rightRows[0]),dot(s.p,rightRows[1]),dot(s.p,rightRows[2]),dot(s.p,rightRows[3]));
    r.view=eye;
#endif
    return r;
}
Stored deform(Input v) {
    Stored s;
    float4 p=float4(v.p,1);
    s.p=float4(dot(p,objectRows[0]),dot(p,objectRows[1]),dot(p,objectRows[2]),1);
    s.colour=v.colour*pigment;
    s.uv=float4(v.uv,v.p.xy);
    return s;
}
Raster original(Input v) {return project(deform(v),0);}
Raster bad(Input v) {
    Stored s=deform(v);
    s.colour.x+=camera[0].x;
    return project(s,0);
}
Raster rawPair(Input v,uint eye:SV_InstanceID) {return project(deform(v),eye);}
Raster saved(Stored s) {return project(s,0);}
Raster savedPair(Stored s,uint eye:SV_InstanceID) {return project(s,eye);}
Texture2D<float4> pattern:register(t0);
SamplerState bilinear:register(s0);
float4 pixel(Raster r):SV_Target {
    float4 a=pattern.Sample(bilinear,r.uv.xy);
    clip(a.a-.27);
    return float4(a.rgb*r.colour.rgb+.065*r.uv.zwx,1);
}
)";
Blob compile(const char* entry,bool pair=false,bool pixel=false) {
    const D3D_SHADER_MACRO both[]={{"BOTH","1"},{nullptr,nullptr}};
    Blob code,errors;
    const HRESULT hr=D3DCompile(hlsl,sizeof(hlsl)-1,nullptr,pair?both:nullptr,nullptr,entry,
        pixel?"ps_5_0":"vs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3|D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&errors);
    if(FAILED(hr) && errors) std::fputs(static_cast<const char*>(errors->GetBufferPointer()),stderr);
    check(hr,"compile fixture shader");
    return code;
}

struct Device {
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext1> ctx;
    Shader source,paired,stored,stereo;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11GeometryShader> capture,verify;
    ComPtr<ID3D11InputLayout> input,output;
    ComPtr<ID3D11DepthStencilState> depth;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11SamplerState> sampler;
    std::array<ComPtr<ID3D11ShaderResourceView>,4> images;
    ProjectionRows rows;
    bool open(bool warp) {
        ComPtr<ID3D11DeviceContext> base;
        D3D_FEATURE_LEVEL level{};
        if(FAILED(D3D11CreateDevice(nullptr,warp?D3D_DRIVER_TYPE_WARP:D3D_DRIVER_TYPE_HARDWARE,
            nullptr,0,nullptr,0,D3D11_SDK_VERSION,&gpu,&level,&base)) ||
            level<D3D_FEATURE_LEVEL_11_0 || FAILED(base.As(&ctx))) return false;
        D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
        D3D11_FEATURE_DATA_D3D11_OPTIONS3 options3{};
        return SUCCEEDED(gpu->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS,&options,sizeof(options))) &&
            options.ConstantBufferOffsetting &&
            SUCCEEDED(gpu->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS3,&options3,sizeof(options3))) &&
            options3.VPAndRTArrayIndexFromAnyShaderFeedingRasterizer;
    }
    Buffer buffer(UINT bind,UINT bytes,const void* data=nullptr,bool dynamic=false) const {
        D3D11_BUFFER_DESC d{};
        d.BindFlags=bind;d.ByteWidth=bytes;
        if(!bind) {d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;}
        else if(dynamic) {d.Usage=D3D11_USAGE_DYNAMIC;d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;}
        else if(data && !(bind&D3D11_BIND_STREAM_OUTPUT))d.Usage=D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA seed{data,0,0};
        Buffer result;
        check(gpu->CreateBuffer(&d,data?&seed:nullptr,&result),"create buffer");
        return result;
    }
    std::vector<UINT> read(ID3D11Buffer* src) const {
        D3D11_BUFFER_DESC d{};
        src->GetDesc(&d);
        auto copy=buffer(0,d.ByteWidth);
        ctx->CopyResource(copy.Get(),src);
        std::vector<UINT> data(d.ByteWidth/4);
        D3D11_MAPPED_SUBRESOURCE m{};
        check(ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&m),"map checked stream");
        std::memcpy(data.data(),m.pData,d.ByteWidth);
        ctx->Unmap(copy.Get(),0);
        return data;
    }
    Query query(D3D11_QUERY type) const {
        D3D11_QUERY_DESC desc{type,0};
        Query q;
        check(gpu->CreateQuery(&desc,&q),"create query");
        return q;
    }
    template<class T> T get(const Query& q) const {
        T data{};
        HRESULT hr;
        const auto until=GetTickCount64()+10000;
        while((hr=ctx->GetData(q.Get(),&data,sizeof(data),0))==S_FALSE) {
            expect(GetTickCount64()<until,"GPU query timeout");SwitchToThread();
        }
        check(hr,"read GPU query");
        return data;
    }
    void init() {
        auto make=[&](const char* entry,Shader& shader,bool pair) {
            auto vs=compile(entry,pair);
            check(gpu->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,&shader),"create VS");
            return vs;
        };
        const auto mono=make("original",source,false);
        const auto single=make("saved",stored,false);
        const auto dual=make("savedPair",stereo,true);
        make("rawPair",paired,true);
        rows=ProjectionRows::inspect(mono->GetBufferPointer(),mono->GetBufferSize());
        if(!rows || rows.first || rows.count!=8) {
            Blob listing;
            if(SUCCEEDED(D3DDisassemble(mono->GetBufferPointer(),mono->GetBufferSize(),
                D3D_DISASM_PRINT_HEX_LITERALS,nullptr,&listing)))
                std::fputs(static_cast<const char*>(listing->GetBufferPointer()),stderr);
            throw std::runtime_error("ProjectionRows rejected the fixture");
        }
        auto bad=compile("bad");
        expect(!ProjectionRows::inspect(bad->GetBufferPointer(),bad->GetBufferSize()),
               "projection doubling as a colour input was accepted");
        const auto pixel=compile("pixel",false,true);
        check(gpu->CreatePixelShader(pixel->GetBufferPointer(),pixel->GetBufferSize(),nullptr,&ps),"create PS");
        D3D11_INPUT_ELEMENT_DESC fields[]{
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,28,D3D11_INPUT_PER_VERTEX_DATA,0}};
        check(gpu->CreateInputLayout(fields,3,mono->GetBufferPointer(),mono->GetBufferSize(),&input),"input layout");
        fields[0].Format=fields[2].Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        fields[1].AlignedByteOffset=16;fields[2].AlignedByteOffset=32;
        check(gpu->CreateInputLayout(fields,3,single->GetBufferPointer(),single->GetBufferSize(),&output),"output layout");
        const D3D11_SO_DECLARATION_ENTRY entries[]{
            {0,"SV_Position",0,0,4,0},{0,"COLOR",0,0,4,0},{0,"TEXCOORD",0,0,4,0}};
        const UINT stride=sizeof(Output);
        auto stream=[&](const Blob& code,ComPtr<ID3D11GeometryShader>& gs) {
            check(gpu->CreateGeometryShaderWithStreamOutput(code->GetBufferPointer(),code->GetBufferSize(),
                entries,3,&stride,1,D3D11_SO_NO_RASTERIZED_STREAM,nullptr,&gs),"create stream declarations");
        };
        stream(mono,capture);stream(dual,verify);
        D3D11_DEPTH_STENCIL_DESC z{};
        z.DepthEnable=TRUE;z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;z.DepthFunc=D3D11_COMPARISON_GREATER;
        check(gpu->CreateDepthStencilState(&z,&depth),"reverse depth");
        D3D11_RASTERIZER_DESC r{};
        r.FillMode=D3D11_FILL_SOLID;r.CullMode=D3D11_CULL_NONE;r.ScissorEnable=r.DepthClipEnable=TRUE;
        check(gpu->CreateRasterizerState(&r,&raster),"viewport guard");
        D3D11_SAMPLER_DESC s{};
        s.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_WRAP;
        s.ComparisonFunc=D3D11_COMPARISON_NEVER;s.MaxLOD=D3D11_FLOAT32_MAX;
        check(gpu->CreateSamplerState(&s,&sampler),"texture sampling");
        for(UINT k=0;k<images.size();++k) {
            std::array<UINT,64*64> pixels;
            for(UINT i=0;i<pixels.size();++i)
                pixels[i]=((i*7717u+29371u*k)&0x00ffffffu)|(((i/4+i/256+k)%5)?0xff000000u:0u);
            D3D11_TEXTURE2D_DESC image{};
            image.Width=image.Height=64;image.MipLevels=image.ArraySize=image.SampleDesc.Count=1;
            image.Format=DXGI_FORMAT_R8G8B8A8_UNORM;image.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            image.Usage=D3D11_USAGE_IMMUTABLE;
            D3D11_SUBRESOURCE_DATA seed{pixels.data(),64*4,0};
            Texture t;
            check(gpu->CreateTexture2D(&image,&seed,&t),"pattern texture");
            check(gpu->CreateShaderResourceView(t.Get(),nullptr,&images[k]),"pattern SRV");
        }
    }
};

struct Frame {std::vector<UINT> rgba,z;};
struct Targets {
    const Device& d;
    const UINT w,h;
    Texture colour,depth;
    std::array<Texture,2> colours,depths;
    std::array<ComPtr<ID3D11RenderTargetView>,3> rt;
    std::array<ComPtr<ID3D11DepthStencilView>,3> ds;

    Targets(const Device& device,UINT width,UINT height):d(device),w(width),h(height) {
        auto texture=[&](Texture& dst,UINT n,bool z) {
            D3D11_TEXTURE2D_DESC t{};
            t.Width=w;t.Height=h;t.MipLevels=t.SampleDesc.Count=1;t.ArraySize=n;
            t.Format=z?DXGI_FORMAT_R32_TYPELESS:DXGI_FORMAT_R8G8B8A8_UNORM;
            t.BindFlags=D3D11_BIND_SHADER_RESOURCE|(z?D3D11_BIND_DEPTH_STENCIL:D3D11_BIND_RENDER_TARGET);
            check(d.gpu->CreateTexture2D(&t,nullptr,&dst),"image pair");
        };
        texture(colour,2,false);texture(depth,2,true);
        for(UINT i=0;i<3;++i) {
            const UINT first=i==2?0:i,n=i==2?2:1;
            if(i<2) {texture(colours[i],1,false);texture(depths[i],1,true);}
            D3D11_RENDER_TARGET_VIEW_DESC r{};
            r.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
            r.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
            r.Texture2DArray={0,first,n};
            check(d.gpu->CreateRenderTargetView(colour.Get(),&r,&rt[i]),"array RTV");
            D3D11_DEPTH_STENCIL_VIEW_DESC s{};
            s.Format=DXGI_FORMAT_D32_FLOAT;s.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
            s.Texture2DArray={0,first,n};
            check(d.gpu->CreateDepthStencilView(depth.Get(),&s,&ds[i]),"array DSV");
        }
    }
    void clear(bool guards) const {
        constexpr float black[4]{};
        d.ctx->ClearRenderTargetView(rt[2].Get(),black);
        d.ctx->ClearDepthStencilView(ds[2].Get(),D3D11_CLEAR_DEPTH,0,0);
        const D3D11_VIEWPORT port{0,0,float(w),float(h),0,1};
        const LONG g=guards?guard:0;
        const D3D11_RECT scissor{g,g,LONG(w)-g,LONG(h)-g};
        d.ctx->RSSetViewports(1,&port);
        d.ctx->RSSetScissorRects(1,&scissor);
    }
    void copySlices() const {
        for(UINT i=0;i<2;++i) {
            d.ctx->CopySubresourceRegion(colours[i].Get(),0,0,0,0,colour.Get(),i,nullptr);
            d.ctx->CopySubresourceRegion(depths[i].Get(),0,0,0,0,depth.Get(),i,nullptr);
        }
    }
    Frame read(bool copies=false) const {
        Frame out;
        auto fetch=[&](const Texture& src,std::vector<UINT>& words) {
            D3D11_TEXTURE2D_DESC t{};
            src->GetDesc(&t);
            t.BindFlags=0;t.Usage=D3D11_USAGE_STAGING;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            Texture staging;
            check(d.gpu->CreateTexture2D(&t,nullptr,&staging),"staging");
            d.ctx->CopyResource(staging.Get(),src.Get());
            for(UINT i=0;i<t.ArraySize;++i) {
                const auto start=words.size();
                words.resize(start+w*h);
                D3D11_MAPPED_SUBRESOURCE m{};
                check(d.ctx->Map(staging.Get(),i,D3D11_MAP_READ,0,&m),"read array slice");
                for(UINT y=0;y<h;++y)
                    std::memcpy(words.data()+start+w*y,static_cast<const char*>(m.pData)+m.RowPitch*y,4*w);
                d.ctx->Unmap(staging.Get(),i);
            }
        };
        if(copies)for(UINT i=0;i<2;++i) {fetch(colours[i],out.rgba);fetch(depths[i],out.z);}
        else {fetch(colour,out.rgba);fetch(depth,out.z);}
        return out;
    }
    void inspect(const Frame& out) const {
        for(const auto* words:{&out.rgba,&out.z}) {
            expect(words->size()==2*w*h && !std::equal(words->begin(),words->begin()+w*h,words->begin()+w*h),
                   "missing stereo disparity");
            for(UINT eye=0;eye<2;++eye) {
                UINT nonzero=0;
                for(UINT y=0;y<h;++y)for(UINT x=0;x<w;++x)if((*words)[(eye*h+y)*w+x]) {
                    expect(x>=guard && y>=guard && x<w-guard && y<h-guard,"viewport guard overwritten");
                    ++nonzero;
                }
                expect(nonzero>w*h/3,"too little raster coverage");
            }
        }
    }
};

struct Slot {Matrix camera,object,right,pad;};
static_assert(sizeof(Slot)==256);
struct InputKey {
    Matrix object;
    UINT mesh;
    bool matches(const InputKey& old) const noexcept {
        return mesh==old.mesh && !std::memcmp(&object,&old.object,sizeof(object));
    }
};
// Only the fixture's known rigid VS with its fully-written output layout
// is supported. A projection proof alone doesn't exclude vertex textures,
// instance fetches, per-view deformation or a mutable vertex source.
struct Run {
    bool immutable=true,vertexTexture=false,animation=false,extraInstances=false;
    UINT instances=1;
    bool allows(const ProjectionRows& rows,const Matrix& matrix,const ClipSource& c,
                UINT maxIndex,UINT available) const {
        return immutable && !vertexTexture && !animation && !extraInstances && instances==1 &&
               maxIndex<available && rows && ProjectionPage::pointProjection(matrix,c);
    }
};
enum class Path {original,pair,pairCopy,resident,residentPair,extract};
struct Scene {
    const Device& d;
    const UINT draws,points,indices;
    Buffer vb,ib,so,constants,cameraOnly;
    const ClipSource source=ClipSource::perspective({1,1},1,.08f,100);
    const Matrix origin{1,0,0,0, 0,1,0,0, 0,0,source.zScale,source.zBias, 0,0,1,0};
    ProjectionPage page;
    std::array<Eye,2> eyes{};
    std::array<Matrix,2> lens{};
    std::vector<Slot> slots;
    std::vector<InputKey> input,cache;
    std::vector<UINT> dirty;
    // The fixture owns a single immutable VB, layout and program. "mesh"
    // names an exact immutable subrange. Replacing any backing object
    // requires discarding all entries, even with matching slot numbers.
    void invalidate(UINT step=1) {
        for(UINT i=0;i<draws;i+=step)cache[i].mesh=draws;
    }
    Scene(const Device& device,UINT nx,UINT ny,UINT n):d(device),draws(nx*ny),
        points((n+1)*(n+1)),indices(n*n*6),slots(draws),input(draws),cache(draws) {
        std::vector<Vertex> v;
        v.reserve(draws*points);
        for(UINT i=0;i<draws;++i) {
            const float z=1.2f+float(i*173%37)*.072f;
            const float x=(float(i%nx)+.5f)*2.2f/float(nx)-1.1f;
            const float y=(float(i/nx)+.5f)*2.2f/float(ny)-1.1f;
            input[i]={{1.39f*z/nx,0,0,x*z, 0,1.39f*z/ny,0,y*z, 0,0,.065f,z,
                       .95f,.85f,.77f,1},i};
            for(UINT b=0;b<=n;++b)for(UINT a=0;a<=n;++a) {
                const float s=float(a)/n,t=float(b)/n;
                v.push_back({2*s-1,2*t-1,std::sin(7*s+float(i))*std::cos(5*t),
                             .4f+.6f*s,.3f+.7f*t,.6f+.3f*s*t,1,s+.08f*float(i%5),t});
            }
        }
        std::vector<UINT> ix;
        for(UINT b=0;b<n;++b)for(UINT a=0;a<n;++a) {
            const UINT j=b*(n+1)+a;
            ix.insert(ix.end(),{j,j+1,j+n+1,j+1,j+n+2,j+n+1});
        }
        expect(ix.size()==indices &&
               Run{}.allows(d.rows,origin,source,*std::max_element(ix.begin(),ix.end()),points),
               "ineligible fixture run");
        vb=d.buffer(D3D11_BIND_VERTEX_BUFFER,UINT(v.size()*sizeof(Vertex)),v.data());
        ib=d.buffer(D3D11_BIND_INDEX_BUFFER,indices*4,ix.data());
        const UINT size=offset(draws)-UINT(sizeof(Output));
        std::vector<UINT> poison(size/4,sentinel);
        so=d.buffer(D3D11_BIND_VERTEX_BUFFER|D3D11_BIND_STREAM_OUTPUT,size,poison.data());
        constants=d.buffer(D3D11_BIND_CONSTANT_BUFFER,UINT(draws*sizeof(Slot)),nullptr,true);
        cameraOnly=d.buffer(D3D11_BIND_CONSTANT_BUFFER,sizeof(Slot),nullptr,true);
        dirty.reserve(draws);invalidate();repack();pose(0);
    }
    UINT offset(UINT i) const {return UINT(((points+2)*i+1)*sizeof(Output));}
    void repack() {
        page.reset(true);
        std::vector<uint8_t> bytes(128);
        for(UINT i=0;i<draws;++i) {
            std::memcpy(bytes.data(),origin.data(),64);
            std::memcpy(bytes.data()+64,input[i].object.data(),64);
            auto r=page.add(d.rows,bytes,source,16*i);
            expect(r.first==i*16 && r.count==16 && page.unchanged(r,bytes.data(),bytes.size()),"projection page");
        }
        page.reserve(d.gpu.Get());
    }
    void pose(float yaw) {
        for(UINT i=0;i<2;++i) {
            auto& eye=eyes[i];
            const float sign=i==0?-1.f:1.f;
            eye.position[0]=sign*.032f;
            eye.position[1]=yaw*.1f;
            eye.orientation[1]=std::sin(yaw*.5f);
            eye.orientation[3]=std::cos(yaw*.5f);
            eye.left=-1.04f+sign*.075f;eye.right=1.04f+sign*.075f;
            float t[16];
            expect(eyePointMatrix(source,eye,t),"fixture pose");
            lens[i]=ProjectionPage::compose(origin,t);
        }
    }
    void upload(const Buffer& dst,const Slot* data,UINT count) const {
        D3D11_MAPPED_SUBRESOURCE m{};
        check(d.ctx->Map(dst.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&m),"map constants");
        std::memcpy(m.pData,data,sizeof(Slot)*count);
        d.ctx->Unmap(dst.Get(),0);
    }
    void setVB(UINT i,bool cached) const {
        const UINT stride=cached?sizeof(Output):sizeof(Vertex);
        const UINT start=cached?offset(i):input[i].mesh*points*stride;
        d.ctx->IASetVertexBuffers(0,1,(cached?so:vb).GetAddressOf(),&stride,&start);
    }
    void setCB(ID3D11Buffer* cb,UINT i) const {
        const UINT start=16*i,count=16;
        d.ctx->VSSetConstantBuffers1(0,1,&cb,&start,&count);
    }
    void beginStream(bool dual) const {
        ID3D11Buffer* none=nullptr;
        const UINT zero=0;
        d.ctx->IASetVertexBuffers(0,1,&none,&zero,&zero);
        d.ctx->OMSetRenderTargets(0,nullptr,nullptr);
        d.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
        d.ctx->IASetInputLayout((dual?d.output:d.input).Get());
        d.ctx->VSSetShader((dual?d.stereo:d.source).Get(),nullptr,0);
        d.ctx->GSSetShader((dual?d.verify:d.capture).Get(),nullptr,0);
        d.ctx->PSSetShader(nullptr,nullptr,0);
    }
    void endStream() const {
        d.ctx->SOSetTargets(0,nullptr,nullptr);
        d.ctx->GSSetShader(nullptr,nullptr,0);
    }
    UINT refresh(bool audit=false) {
        dirty.clear();
        for(UINT i=0;i<draws;++i)if(!input[i].matches(cache[i])) {
            slots[dirty.size()]={identity,input[i].object,{},{}};
            dirty.push_back(i);
        }
        const UINT count=UINT(dirty.size());
        if(!count)return 0;
        Query q;
        if(audit) {q=d.query(D3D11_QUERY_SO_STATISTICS);d.ctx->Begin(q.Get());}
        beginStream(false);
        upload(constants,slots.data(),count);
        for(UINT j=0;j<count;++j) {
            const UINT i=dirty[j],start=offset(i);
            setCB(constants.Get(),j);setVB(i,false);
            d.ctx->SOSetTargets(1,so.GetAddressOf(),&start);
            d.ctx->Draw(points,0);
            cache[i]=input[i];
        }
        endStream();
        if(audit) {
            d.ctx->End(q.Get());
            auto stats=d.get<D3D11_QUERY_DATA_SO_STATISTICS>(q);
            expect(stats.NumPrimitivesWritten==UINT64(points)*count &&
                stats.NumPrimitivesWritten==stats.PrimitivesStorageNeeded,"incomplete SO refresh");
            auto words=d.read(so.Get());
            for(UINT i=0;i<draws;++i) {
                const UINT from=offset(i)/4,to=from+points*12;
                for(UINT j=from-12;j<to+12;++j) {
                    if(j<from || j>=to)expect(words[j]==sentinel,"SO guard overwritten");
                    else expect((words[j]&0x7f800000)!=0x7f800000,"unwritten/nonfinite SO word");
                }
                for(UINT j=from+3;j<to;j+=12)expect(words[j]==0x3f800000,"non-point SO position");
            }
        }
        return count;
    }

    // Unrasterized comparison of every output lane, including interpolants
    // and vertices outside the clip region. Match instance order in memory.
    std::vector<UINT> transformed(bool dual) {
        const UINT span=UINT(points*sizeof(Output)),size=draws*2*span;
        std::vector<UINT> poison(size/4,sentinel);
        auto out=d.buffer(D3D11_BIND_STREAM_OUTPUT,size,poison.data());
        beginStream(dual);
        for(UINT eye=0;eye<(dual?1u:2u);++eye) {
            auto* cb=prepare(eye,dual,dual);
            for(UINT i=0;i<draws;++i) {
                const UINT start=(2*i+eye)*span;
                if(cb)setCB(cb,i);
                setVB(i,dual);
                d.ctx->SOSetTargets(1,out.GetAddressOf(),&start);
                if(dual)d.ctx->DrawInstanced(points,2,0,0);
                else d.ctx->Draw(points,0);
            }
        }
        endStream();
        auto words=d.read(out.Get());
        expect(std::find(words.begin(),words.end(),sentinel)==words.end(),"unwritten VS output");
        return words;
    }
    ID3D11Buffer* prepare(UINT eye,bool dual,bool cached) {
        if(cached) {
            Slot one{lens[eye],{},lens[1],{}};
            upload(cameraOnly,&one,1);
            d.ctx->VSSetConstantBuffers(0,1,cameraOnly.GetAddressOf());
            return nullptr;
        }
        if(!dual) {
            auto* cb=page.upload(d.ctx.Get(),eyes[eye]);
            expect(cb!=nullptr,"projection upload");
            return cb;
        }
        for(UINT i=0;i<draws;++i)slots[i]={lens[0],input[i].object,lens[1],{}};
        upload(constants,slots.data(),draws);
        return constants.Get();
    }
    void render(const Targets& target,Path path,bool guards=false) {
        const bool dual=path!=Path::original && path!=Path::resident;
        const bool cached=path==Path::resident || path==Path::residentPair || path==Path::extract;
        auto* c=d.ctx.Get();
        target.clear(guards);
        c->RSSetState(d.raster.Get());
        c->OMSetDepthStencilState(d.depth.Get(),0);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->IASetInputLayout((cached?d.output:d.input).Get());
        c->IASetIndexBuffer(ib.Get(),DXGI_FORMAT_R32_UINT,0);
        c->VSSetShader((cached?(dual?d.stereo:d.stored):(dual?d.paired:d.source)).Get(),nullptr,0);
        c->PSSetShader(d.ps.Get(),nullptr,0);
        c->PSSetSamplers(0,1,d.sampler.GetAddressOf());
        for(UINT eye=0;eye<(dual?1u:2u);++eye) {
            const UINT view=dual?2:eye;
            c->OMSetRenderTargets(1,target.rt[view].GetAddressOf(),target.ds[view].Get());
            auto* cb=prepare(eye,dual,cached);
            for(UINT i=0;i<draws;++i) {
                if(cb)setCB(cb,i);
                setVB(i,cached);
                if(i%4==0)c->PSSetShaderResources(0,1,d.images[i/4%4].GetAddressOf());
                if(dual)c->DrawIndexedInstanced(indices,2,0,0,0);
                else c->DrawIndexed(indices,0,0);
            }
        }
        c->OMSetRenderTargets(0,nullptr,nullptr);
        if(path==Path::extract || path==Path::pairCopy)target.copySlices();
    }
};

UINT unequal(const std::vector<UINT>& a,const std::vector<UINT>& b) {
    expect(a.size()==b.size(),"length mismatch");
    UINT mismatch=0;
    for(size_t i=0;i<a.size();++i)mismatch+=a[i]!=b[i];
    return mismatch;
}
void verify(Scene& s,const Targets& targets,const char* name,UINT changed,bool stale) {
    s.render(targets,Path::original,true);
    const auto reference=targets.read();
    targets.inspect(reference);
    auto expected=s.transformed(false);
    if(stale) {
        s.render(targets,Path::residentPair,true);
        auto old=targets.read();
        const UINT v=unequal(expected,s.transformed(true)),c=unequal(reference.rgba,old.rgba),z=unequal(reference.z,old.z);
        std::printf("stale %s mismatched vs32=%u rgba=%u depth=%u\n",name,v,c,z);
        expect(v && c && z,"negative control missed stale geometry");
    }
    expect(s.refresh(true)==changed && s.refresh(true)==0,"incorrect refresh count");
    const UINT v=unequal(expected,s.transformed(true));
    if(v)std::fprintf(stderr,"%s post-VS mismatch %u/%zu\n",name,v,expected.size());
    expect(!v,"cached paired post-VS mismatch");
    for(Path path:{Path::pair,Path::pairCopy,Path::resident,Path::residentPair,Path::extract}) {
        s.render(targets,path,true);
        auto candidate=targets.read(path==Path::extract || path==Path::pairCopy);
        const UINT c=unequal(reference.rgba,candidate.rgba),z=unequal(reference.z,candidate.z);
        if(c||z)std::fprintf(stderr,"%s path %u rgba=%u depth=%u\n",name,unsigned(path),c,z);
        expect(!c && !z,"reference mismatch");
    }
    std::printf("exact %s refreshed=%u vs32=%zu pixels=%zu RGBA8+D32 guards intact\n",
                name,changed,expected.size(),reference.rgba.size());
}

void correctness(const Device& d) {
    Scene s(d,8,6,6);
    Targets target(d,323,239);
    auto allowed=[&](Run r){return r.allows(d.rows,s.origin,s.source,s.points-1,s.points);};
    Matrix shaped=s.origin;shaped[8]=.001f;
    expect(allowed({}) && !allowed({false}) && !allowed({true,true}) && !allowed({true,false,true}) &&
           !allowed({true,false,false,true}) && !allowed({true,false,false,false,2}) &&
           !Run{}.allows(d.rows,s.origin,s.source,s.points,s.points) &&
           !Run{}.allows({},s.origin,s.source,0,s.points) &&
           !Run{}.allows(d.rows,shaped,s.source,0,s.points),"ineligible case accepted");
    verify(s,target,"cold",s.draws,false);
    s.pose(.126f);
    verify(s,target,"turn",0,false);
    s.input[19].object[3]+=.44f;
    s.input[19].object[12]=.2f;
    s.repack();
    verify(s,target,"transform+tint",1,true);
    std::swap(s.input[21].mesh,s.input[22].mesh);
    verify(s,target,"mesh",2,true);
    s.invalidate();
    verify(s,target,"discard",s.draws,false);
}

struct Timing {
    const char* label;
    Path path;
    UINT invalidateEvery;
    std::vector<double> gpu{},cpu{};
};
double median(std::vector<double> values) {
    std::sort(values.begin(),values.end());
    return values[values.size()/2];
}
void benchmark(const Device& d,const Targets& target,UINT nx,UINT ny,UINT subdivisions) {
    Scene s(d,nx,ny,subdivisions);
    std::printf("\n%ux%u per eye, %u draws/eye, %u source vertices, %u indices, %u SO bytes\n",
                target.w,target.h,s.draws,s.draws*s.points,s.draws*s.indices,s.offset(s.draws)-UINT(sizeof(Output)));
    verify(s,target,"full-size",s.draws,false);
    std::array<Timing,9> t{{
        {"direct, two eyes",Path::original,0},
        {"direct, paired",Path::pair,0},
        {"direct, paired + copies",Path::pairCopy,0},
        {"resident, two eyes",Path::resident,0},
        {"resident, two eyes + 5% refill",Path::resident,20},
        {"resident, paired",Path::residentPair,0},
        {"resident, paired + copies",Path::extract,0},
        {"resident, 5% refill + copies",Path::extract,20},
        {"resident, 100% refill + copies",Path::extract,1}
    }};
    auto disjoint=d.query(D3D11_QUERY_TIMESTAMP_DISJOINT);
    auto before=d.query(D3D11_QUERY_TIMESTAMP),after=d.query(D3D11_QUERY_TIMESTAMP);
    // Keep workload and frame identical across paths. Force misses without
    // changing coverage. No staging, image reads or query waits in CPU times.
    for(int round=-3;round<21;++round) {
        s.pose(float(round)*.003f);
        for(size_t k=0;k<t.size();++k) {
            auto& sample=t[(k+size_t(round+3))%t.size()];
            if(sample.invalidateEvery)s.invalidate(sample.invalidateEvery);
            d.ctx->Begin(disjoint.Get());
            d.ctx->End(before.Get());
            const auto start=Clock::now();
            if(sample.path==Path::resident || sample.path==Path::residentPair || sample.path==Path::extract)
                s.refresh();
            s.render(target,sample.path);
            const auto end=Clock::now();
            d.ctx->End(after.Get());
            d.ctx->End(disjoint.Get());
            const auto info=d.get<D3D11_QUERY_DATA_TIMESTAMP_DISJOINT>(disjoint);
            const auto t0=d.get<UINT64>(before),t1=d.get<UINT64>(after);
            if(round<0 || info.Disjoint)continue;
            expect(t1>=t0 && info.Frequency,"timestamp order");
            sample.gpu.push_back(1000.*double(t1-t0)/double(info.Frequency));
            sample.cpu.push_back(std::chrono::duration<double,std::milli>(end-start).count());
        }
    }
    std::puts("medians per pair in ms (submit excludes wait, GPU timestamp span may include starvation)");
    for(const auto& sample:t) {
        expect(sample.gpu.size()>=14,"too many disjoint timestamps");
        std::printf("%-32s n=%zu CPU=%.3f GPU=%.3f baseline/GPU=%.3fx\n",
            sample.label,sample.gpu.size(),median(sample.cpu),median(sample.gpu),
            median(t.front().gpu)/median(sample.gpu));
    }
}
} // namespace

int main(int argc,char** argv) try {
    const bool warp=argc==2 && std::string_view(argv[1])=="--warp";
    expect(argc==1 || warp,"usage: VertexResidenceTests [--warp]");
    Device d;
    if(!d.open(warp)) {
        std::printf("SKIP %s requires FL11, D3D11.1 constant offsets and VPRT\n",warp?"WARP":"hardware");
        return 77;
    }
    d.init();
    correctness(d);
    if(!warp) {
        Targets targets(d,1821,1821);
        benchmark(d,targets,20,18,16);
        benchmark(d,targets,32,27,12);
        benchmark(d,targets,32,27,24);
    }
    d.ctx->ClearState();
    check(d.gpu->GetDeviceRemovedReason(),"device removed");
    std::printf("PASS %s, synthetic fixture only\n",warp?"WARP":"hardware");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"VertexResidenceTests: %s\n",e.what());
    return 1;
}
