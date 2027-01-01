#include "PanelMap.h"
#include "ComputeBindings.h"
#include "PanelLocator.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <d3dcompiler.h>
#include <wrl/client.h>
#ifndef GW2VR_PANEL_FIXTURE
#include "CaptureStorage.h"
#endif

namespace vr::paneltest {
using Microsoft::WRL::ComPtr;
namespace {
// No color or full-resolution coverage can reach CPU staging. One byte
// counts positive votes out of 255 samples on a 16x16 block. Packing is
// exact even for a completely solid window (lane 255 never votes).
constexpr char reduce[]=R"(
Texture2D<float4> world:register(t0), done:register(t1), front:register(t2),
                   desk:register(t3), ink:register(t4);
RWTexture2D<uint4> output:register(u0);
SamplerState linearRead:register(s0);
cbuffer Parameters:register(b0){uint2 size;uint flags;uint pad;}
groupshared uint4 sum[256];
bool diff(float3 a,float3 b){return any(abs(a-b)>3./255.);}
uint pack(bool a,bool b,bool c,bool d){return uint(a)+(uint(b)<<8)+(uint(c)<<16)+(uint(d)<<24);}
[numthreads(16,16,1)]
void main(uint3 id:SV_DispatchThreadID,uint idx:SV_GroupIndex,uint3 box:SV_GroupID){
    uint4 votes=0;
    if(idx<255 && all(id.xy<size)){
        uint2 p=id.xy;
        float3 w=world.SampleLevel(linearRead,(p+.5)/size,0).rgb;
        float3 f=done.Load(int3(p,0)).rgb;
        float3 a=(flags&4)?front.Load(int3(p,0)).rgb:f;
        float3 d=desk.Load(int3(p,0)).rgb;
        float4 b=ink.Load(int3(p,0));
        float4 u=ink.Load(int3(p+uint2(0,size.y),0));
        float4 l=(flags&8)?ink.Load(int3(p+uint2(0,2*size.y),0)):0;
        float3 pred=lerp(w,0,l.a)+l.rgb;
        pred=pred*(1-b.a)+b.rgb;
        pred=pred*(1-u.a)+u.rgb;
        float3 dr=abs(f-done.Load(int3(min(p+uint2(1,0),size-1),0)).rgb);
        float3 db=abs(f-done.Load(int3(min(p+uint2(0,1),size-1),0)).rgb);
        bool ui=diff(d,w),some=b.a+u.a>.02;
        votes.x=pack(ui,diff(f,w),diff(f,d),diff(f,a));
        votes.y=pack(b.a>.01,u.a>.01,l.a>.01,ui&&!some);
        votes.z=pack(ui&&b.a>.8,ui&&u.a>.8,ui&&any(abs(d-pred)>.07),ui&&any(abs(f-pred)>.07));
        votes.w=pack(ui&&any(dr>.10),ui&&any(db>.10),ui&&all(f>.60),ui&&all(f<.18));
    }
    sum[idx]=votes;
    [unroll] for(uint n=128;n;n>>=1){
        GroupMemoryBarrierWithGroupSync();
        if(idx<n)sum[idx]+=sum[idx+n];
    }
    GroupMemoryBarrierWithGroupSync();
    if(!idx)output[box.xy]=sum[0];
})";
using Image=ID3D11Texture2D;
using View=ID3D11ShaderResourceView;
using Context=ID3D11DeviceContext1;
using Device=ID3D11Device;
constexpr unsigned step=512,limit=4096;
struct Record {
    Header header{};
    Block rows[144][256]{};
    Rect shapes[limit]{};
};
struct Pass {
    ComPtr<Device> device;
    ComPtr<Context> ctx;
    ComPtr<ID3D11ComputeShader> program;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Buffer> constants,geometry;
    ComPtr<Image> votes,read,desk;
    ComPtr<View> surface,world,finished,pane,atlas;
    ComPtr<ID3D11UnorderedAccessView> output;
    unsigned width{},height{},count{};
    bool waiting{},late{},prepared{};
    struct Candidate {
        panels::Box port,clip;
        unsigned stride,texW,texH,phase;
    } sprites[limit]{};
    Record result;
    void detach() {world.Reset();finished.Reset();pane.Reset();atlas.Reset();prepared=false;}
    bool setup(ID3D11DeviceContext* c){
        if(!c || FAILED(c->QueryInterface(IID_PPV_ARGS(&ctx))))return false;
        ctx->GetDevice(&device);
        ComPtr<ID3DBlob> shader,errors;
        if(FAILED(D3DCompile(reduce,sizeof(reduce)-1,"PanelMap",nullptr,nullptr,"main","cs_5_0",
              D3DCOMPILE_OPTIMIZATION_LEVEL2,0,&shader,&errors)) || FAILED(device->CreateComputeShader(
              shader->GetBufferPointer(),shader->GetBufferSize(),nullptr,&program)))return false;
        D3D11_SAMPLER_DESC ss{};ss.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        ss.AddressU=ss.AddressV=ss.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        D3D11_BUFFER_DESC buffer{};buffer.ByteWidth=16;buffer.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(FAILED(device->CreateSamplerState(&ss,&sampler)) ||
           FAILED(device->CreateBuffer(&buffer,nullptr,&constants)))return false;
        buffer={};buffer.Usage=D3D11_USAGE_STAGING;buffer.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        buffer.ByteWidth=step*limit;
        return SUCCEEDED(device->CreateBuffer(&buffer,nullptr,&geometry));
    }
    void sprite(ID3D11DeviceContext* c){
        if(count>=limit){++result.header.overflow;return;}
        ComPtr<ID3D11Buffer> vb,vs;
        UINT stride{},start{};
        c->IAGetVertexBuffers(0,1,&vb,&stride,&start);
        if(!vb || (stride!=56 && stride!=80))return;
        c->VSGetConstantBuffers(0,1,&vs);
        if(!vs)return;
        D3D11_BUFFER_DESC desc{};vs->GetDesc(&desc);
        if(desc.ByteWidth<96 || desc.ByteWidth>step || !(desc.BindFlags&D3D11_BIND_CONSTANT_BUFFER))return;
        D3D11_VIEWPORT vp{};UINT n=1;c->RSGetViewports(&n,&vp);
        if(n!=1 || !(vp.Width>=8 && vp.Width<=8192 && vp.Height>=8 && vp.Height<=8192))return;
        Candidate a{};
        a.port={vp.TopLeftX,vp.TopLeftY,vp.TopLeftX+vp.Width,vp.TopLeftY+vp.Height};
        a.stride=stride;a.phase=late;
        a.clip=a.port;
        ComPtr<ID3D11RasterizerState> rs;c->RSGetState(&rs);
        if(rs){
            D3D11_RASTERIZER_DESC r{};rs->GetDesc(&r);
            if(r.ScissorEnable){
                D3D11_RECT clip{};n=1;c->RSGetScissorRects(&n,&clip);
                if(!n)return;
                a.clip={float(clip.left),float(clip.top),float(clip.right),float(clip.bottom)};
            }
        }
        ComPtr<View> view;c->PSGetShaderResources(0,1,&view);
        if(view){
            ComPtr<ID3D11Resource> resource;view->GetResource(&resource);
            ComPtr<Image> texture;
            if(SUCCEEDED(resource.As(&texture))){
                D3D11_TEXTURE2D_DESC tex{};texture->GetDesc(&tex);
                a.texW=tex.Width;a.texH=tex.Height;
            }
        }
        c->CopySubresourceRegion(geometry.Get(),0,count*step,0,0,vs.Get(),0,nullptr);
        sprites[count++]=a;
    }
    bool eligible(Image* target,View* src,View* end,View* fixed,unsigned w,unsigned h,unsigned flags){
        detach();
        if(!(flags&64) || !target || !src || !end || !w || !h || w>4096 || h>2304 ||
           ((flags&4) && !fixed))return false;
        if(FAILED(device->CreateShaderResourceView(target,nullptr,&atlas)))return false;
        world=src;finished=end;pane=fixed;
        auto& info=result.header;
        info.w=w;info.h=h;info.flags=flags&255;info.nx=(w+15)/16;info.ny=(h+15)/16;
        D3D11_TEXTURE2D_DESC d{};
        ComPtr<ID3D11Resource> resource;src->GetResource(&resource);
        ComPtr<Image> color;if(FAILED(resource.As(&color)))return false;
        color->GetDesc(&d);info.sourceW=d.Width;info.sourceH=d.Height;
        prepared=true;return true;
    }
    bool issue(Image* back){
        if(!back || !prepared || waiting)return false;
        auto& info=result.header;
        D3D11_TEXTURE2D_DESC d{};back->GetDesc(&d);
        if(d.Width!=info.w || d.Height!=info.h || d.ArraySize!=1 || d.MipLevels!=1 || d.SampleDesc.Count!=1)return false;
        const auto format=d.Format;
        if(format==DXGI_FORMAT_R8G8B8A8_TYPELESS || format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        if(format==DXGI_FORMAT_B8G8R8A8_TYPELESS || format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        if(d.Format!=DXGI_FORMAT_R8G8B8A8_UNORM && d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM)return false;
        if(!desk){
            width=d.Width;height=d.Height;
            d.Usage=D3D11_USAGE_DEFAULT;d.MiscFlags=d.CPUAccessFlags=0;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            if(FAILED(device->CreateTexture2D(&d,nullptr,&desk)) ||
               FAILED(device->CreateShaderResourceView(desk.Get(),nullptr,&surface)))return false;
            d.Width=info.nx;d.Height=info.ny;d.Format=DXGI_FORMAT_R32G32B32A32_UINT;d.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
            if(FAILED(device->CreateTexture2D(&d,nullptr,&votes)) ||
               FAILED(device->CreateUnorderedAccessView(votes.Get(),nullptr,&output)))return false;
            d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(FAILED(device->CreateTexture2D(&d,nullptr,&read)))return false;
        }
        D3D11_TEXTURE2D_DESC copy{};desk->GetDesc(&copy);
        if(copy.Format!=d.Format && d.Format!=DXGI_FORMAT_R32G32B32A32_UINT)return false;
        if(info.w!=width || info.h!=height || !output || !surface || !read)return false;
        auto c=ctx.Get();
        c->CopyResource(desk.Get(),back);
        UINT cb[]{width,height,info.flags,0};
        c->UpdateSubresource(constants.Get(),0,nullptr,cb,0,0);
        {
            ComputeBindings restore(c);
            View* inputs[]{world.Get(),finished.Get(),pane.Get(),surface.Get(),atlas.Get()};
            c->CSSetShader(program.Get(),nullptr,0);
            c->CSSetShaderResources(0,5,inputs);
            c->CSSetUnorderedAccessViews(0,1,output.GetAddressOf(),nullptr);
            c->CSSetSamplers(0,1,sampler.GetAddressOf());
            c->CSSetConstantBuffers(0,1,constants.GetAddressOf());
            c->Dispatch(info.nx,info.ny,1);
        }
        c->CopyResource(read.Get(),votes.Get());
        waiting=true;return true;
    }
    HRESULT collect(){
        if(!waiting || !read || !geometry)return E_FAIL;
        const auto c=ctx.Get();
        auto& info=result.header;
        D3D11_MAPPED_SUBRESOURCE data{};
        const HRESULT collected=c->Map(read.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&data);
        if(FAILED(collected))return collected;
        for(unsigned y=0;y<info.ny;y++)
            std::memcpy(result.rows[y],static_cast<const char*>(data.pData)+size_t(data.RowPitch)*y,info.nx*sizeof(Block));
        c->Unmap(read.Get(),0);
        if(count){
            const HRESULT shapes=c->Map(geometry.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&data);
            if(FAILED(shapes))return shapes;
            for(unsigned i=0;i<count;i++){
                panels::Draw d{};d.read=true;
                std::memcpy(d.vs,static_cast<const char*>(data.pData)+step*i,sizeof(d.vs));
                const auto& a=sprites[i];
                panels::Box at{};
                if(!panels::landing(d,a.port,at) || !(at.width()>=8 && at.height()>=8 &&
                    at.l>=-8192 && at.t>=-8192 && at.r<=16384 && at.b<=16384)){
                    ++info.other;continue;
                }
                const auto coord=[](float v){
                    return uint16_t(std::clamp(std::round(v)+8192.f,0.f,65535.f));
                };
                result.shapes[info.rects++]={{coord(at.l),coord(at.t),coord(at.r),coord(at.b),
                    coord(a.clip.l),coord(a.clip.t),coord(a.clip.r),coord(a.clip.b),uint16_t(a.texW),
                    uint16_t(a.texH),uint16_t(a.stride),uint16_t(a.phase)}};
                ++(a.phase?info.late:info.early);
            }
            c->Unmap(geometry.Get(),0);
        }
        waiting=false;count=0;
        return S_OK;
    }
};
} // namespace
#ifndef GW2VR_PANEL_FIXTURE
namespace {
struct Capture {
    FILE* sink{};
    bool owned{};
    std::atomic<DWORD> thread{};
    uint64_t generation{},started{},last{};
    unsigned saved{};
    bool collecting{};
    Pass pass;
    bool put(const void* bytes,size_t n) noexcept{
        return !n || (audit::storage::reserve(n) && std::fwrite(bytes,1,n,sink)==n);
    }
    bool dump() noexcept {
        const auto& record=pass.result;
        const auto& h=record.header;
        if(!sink || !put(&h,sizeof(h)))return false;
        for(unsigned y=0;y<h.ny;y++)
            if(!put(record.rows[y],sizeof(Block)*h.nx))return false;
        return put(record.shapes,sizeof(Rect)*h.rects) && !std::fflush(sink);
    }
};
Capture cap;
}
void start() noexcept {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if(cap.sink || !GW2VR_CAPTURE_ROOT[0] ||
        !GetFileAttributesExA(GW2VR_AUDIT_DIR "panel.once",GetFileExInfoStandard,&a) ||
        (a.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) ||
        a.nFileSizeHigh || a.nFileSizeLow)return;
    if(audit::storage::begin(GW2VR_CAPTURE_ROOT,GW2VR_AUDIT_DIR))return;
    cap.owned=true;
    if(fopen_s(&cap.sink,GW2VR_AUDIT_DIR "panel.blocks","wbx") || !cap.sink)close();
}
void close() noexcept {
    cap.thread.store(0,std::memory_order_release);
    cap.collecting=false;
    cap.pass.detach();
    if(cap.sink){std::fclose(cap.sink);cap.sink=nullptr;}
    if(cap.owned){audit::storage::release();cap.owned=false;}
}
void begin(ID3D11DeviceContext* ctx,uint64_t gen) noexcept {
    if(!cap.sink || !gen || !ctx)return;
    auto& p=cap.pass;
    const auto thread=GetCurrentThreadId();
    auto prior=cap.thread.load(std::memory_order_acquire);
    if(prior && thread!=prior)return;
    cap.collecting=false;
    p.detach();
    auto now=GetTickCount64();
    if(!prior) {
        if(!p.setup(ctx)){close();return;}
        cap.thread.store(thread,std::memory_order_release);
        cap.started=now;cap.generation=gen;
    }
    if(gen!=cap.generation || ctx!=p.ctx.Get() || now-cap.started>90'000){close();return;}
    if(p.waiting) {
        const auto hr=p.collect();
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING)return;
        if(FAILED(hr) || !cap.dump() || ++cap.saved>=90){close();return;}
    }
    if(cap.last && now-cap.last<500)return;
    cap.last=now;
    p.result.header={0x314d5047,1,cap.saved+1};
    p.result.header.millis=unsigned(now-cap.started);
    p.count=0;p.late=false;cap.collecting=true;
}
void windows() noexcept {
    if(cap.thread.load(std::memory_order_acquire)==GetCurrentThreadId())cap.pass.late=true;
}
void draw(ID3D11DeviceContext* c) noexcept {
    // Most calls see a disarmed study. Never touch another drawing thread.
    auto thread=cap.thread.load(std::memory_order_relaxed);
    if(thread && GetCurrentThreadId()==thread && cap.collecting && c && c==cap.pass.ctx.Get())cap.pass.sprite(c);
}
void offer(Image* target,View* world,View* end,View* fixed,unsigned w,unsigned h,unsigned flags) noexcept {
    if(cap.thread.load(std::memory_order_acquire)!=GetCurrentThreadId() || !cap.collecting)return;
    cap.collecting=false;
    if(!cap.pass.eligible(target,world,end,fixed,w,h,flags))close();
}
void present(Image* back) noexcept {
    if(cap.thread.load(std::memory_order_acquire)!=GetCurrentThreadId())return;
    auto& p=cap.pass;
    if(p.prepared && back && !p.issue(back)){close();return;}
    cap.collecting=false;p.detach();
}
#endif
} // namespace vr::paneltest
