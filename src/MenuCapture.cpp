#include "MenuCapture.h"
#include "imgui.h"
#include <d3dcompiler.h>
#include <algorithm>
#include <cstddef>
#include <cstring>

namespace vr {
using Microsoft::WRL::ComPtr;
namespace {
#ifdef GW2VR_TEST_ADDON_WINDOWS
// Match the stock DX11 backend projection including nonzero DisplayPos.
// Only the transform varies. The shader itself is always ours.
constexpr char shader[]=R"hlsl(
cbuffer Params:register(b0) {float4x4 projection;};
struct Point {float4 p:SV_Position;float4 c:COLOR0;float2 uv:TEXCOORD0;};
Point vs(float2 p:POSITION,float4 c:COLOR0,float2 uv:TEXCOORD0) {
    Point o;
    o.p=mul(projection,float4(p,0,1));)hlsl"
#else
constexpr char shader[]=R"hlsl(
cbuffer Params:register(b0) {float4 scale;};
struct Point {float4 p:SV_Position;float4 c:COLOR0;float2 uv:TEXCOORD0;};
Point vs(float2 p:POSITION,float4 c:COLOR0,float2 uv:TEXCOORD0) {
    Point o;
    o.p=float4(p*scale.xy+scale.zw,0,1);)hlsl"
#endif
R"hlsl(
    o.c=c;o.uv=uv;
    return o;
}
SamplerState wrapped:register(s0);
Texture2D image:register(t0);
float4 ps(Point v):SV_Target {return v.c*image.Sample(wrapped,v.uv);}
)hlsl";
ComPtr<ID3DBlob> compile(const char* entry,const char* profile) {
    ComPtr<ID3DBlob> code;
    if(FAILED(D3DCompile(shader,sizeof(shader)-1,"MenuCapture",nullptr,nullptr,entry,profile,
                         D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,nullptr)))return {};
    return code;
}
// Everything this pass changes on the game's own context. Restored even
// though Nexus has finished, because other add-ons can follow.
struct SavedState {
    ID3D11DeviceContext* c;
    ID3D11RenderTargetView* targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    ID3D11DepthStencilView* depthView{};
    UINT viewports=D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    UINT scissors=D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT viewport[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    D3D11_RECT scissor[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11BlendState> blend;
    FLOAT factor[4]{};
    UINT mask{},reference{};
    ComPtr<ID3D11DepthStencilState> depth;
    ComPtr<ID3D11ShaderResourceView> image;
    ComPtr<ID3D11SamplerState> sampler;
    struct Stage {
        ID3D11ClassInstance* parts[256]{};
        UINT count=256;
        void release() {for(UINT i=0;i<count;++i)if(parts[i])parts[i]->Release();}
    } pixelParts,vertexParts,geometryParts,hullParts,domainParts;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11GeometryShader> geometry;
    ComPtr<ID3D11HullShader> hull;
    ComPtr<ID3D11DomainShader> domain;
    ComPtr<ID3D11Buffer> constants,vertices,indices;
    ComPtr<ID3D11InputLayout> layout;
    D3D11_PRIMITIVE_TOPOLOGY topology{};
    UINT stride{},offset{},indexOffset{};
    DXGI_FORMAT indexFormat{};
    explicit SavedState(ID3D11DeviceContext* context) : c(context) {
        c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,targets,&depthView);
        c->RSGetViewports(&viewports,viewport);c->RSGetScissorRects(&scissors,scissor);
        c->RSGetState(&raster);c->OMGetBlendState(&blend,factor,&mask);
        c->OMGetDepthStencilState(&depth,&reference);
        c->PSGetShaderResources(0,1,&image);c->PSGetSamplers(0,1,&sampler);
        c->PSGetShader(&pixel,pixelParts.parts,&pixelParts.count);
        c->VSGetShader(&vertex,vertexParts.parts,&vertexParts.count);
        c->GSGetShader(&geometry,geometryParts.parts,&geometryParts.count);
        c->HSGetShader(&hull,hullParts.parts,&hullParts.count);
        c->DSGetShader(&domain,domainParts.parts,&domainParts.count);
        c->VSGetConstantBuffers(0,1,&constants);
        c->IAGetPrimitiveTopology(&topology);c->IAGetInputLayout(&layout);
        c->IAGetVertexBuffers(0,1,&vertices,&stride,&offset);
        c->IAGetIndexBuffer(&indices,&indexFormat,&indexOffset);
    }
    SavedState(const SavedState&)=delete;
    SavedState& operator=(const SavedState&)=delete;
    ~SavedState() {
        c->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,targets,depthView);
        for(auto* target:targets)if(target)target->Release();
        if(depthView)depthView->Release();
        c->RSSetViewports(viewports,viewport);c->RSSetScissorRects(scissors,scissor);
        c->RSSetState(raster.Get());c->OMSetBlendState(blend.Get(),factor,mask);
        c->OMSetDepthStencilState(depth.Get(),reference);
        c->PSSetShaderResources(0,1,image.GetAddressOf());c->PSSetSamplers(0,1,sampler.GetAddressOf());
        c->PSSetShader(pixel.Get(),pixelParts.parts,pixelParts.count);pixelParts.release();
        c->VSSetShader(vertex.Get(),vertexParts.parts,vertexParts.count);vertexParts.release();
        c->GSSetShader(geometry.Get(),geometryParts.parts,geometryParts.count);geometryParts.release();
        c->HSSetShader(hull.Get(),hullParts.parts,hullParts.count);hullParts.release();
        c->DSSetShader(domain.Get(),domainParts.parts,domainParts.count);domainParts.release();
        c->VSSetConstantBuffers(0,1,constants.GetAddressOf());
        c->IASetPrimitiveTopology(topology);c->IASetInputLayout(layout.Get());
        c->IASetVertexBuffers(0,1,vertices.GetAddressOf(),&stride,&offset);
        c->IASetIndexBuffer(indices.Get(),indexFormat,indexOffset);
    }
};
struct Digest {
    uint64_t value=0x9e3779b97f4a7c15ull;
    void add(uint64_t v) noexcept {
        value=(value^v)*0xff51afd7ed558ccdull;
        value^=value>>32;
    }
    void add(const void* data,size_t bytes) noexcept {
        auto p=static_cast<const uint8_t*>(data);
        for(;bytes>=8;bytes-=8,p+=8) {uint64_t v;std::memcpy(&v,p,8);add(v);}
        uint64_t rest=bytes;
        if(bytes)std::memcpy(reinterpret_cast<uint8_t*>(&rest)+1,p,std::min<size_t>(bytes,7));
        add(rest);
    }
};
bool drawable(const ImDrawData* data) noexcept {
    return data && data->Valid && data->CmdListsCount>0 && data->TotalIdxCount>0 && data->TotalVtxCount>0 &&
           data->DisplaySize.x>0 && data->DisplaySize.y>0;
}
} // namespace

void MenuCapture::stop(MenuFeed& feed) noexcept {
    if(shown_)feed.hide();
    shown_=false;
    hash_=next_=refresh_=0;
#ifdef GW2VR_TEST_ADDON_WINDOWS
    if(hadWindows_)++windows.counts.closed;
    hadWindows_=false;
    windows.discard();
#endif
}

void MenuCapture::update(ID3D11Device* device,ID3D11DeviceContext* ctx,const ImDrawData* data,
                         unsigned width,unsigned height,MenuFeed& feed,uint64_t now) noexcept try {
#ifdef GW2VR_TEST_ADDON_WINDOWS
    // Consume the command list at most once, including a busy writer or
    // an early return. No borrowed texture crosses the frame boundary.
    struct Release {AddonWindows& w;~Release(){w.discard();}} release{windows};
    if(!device || !ctx || !width || !height){stop(feed);return;}
    const bool external=windows.valid(device,width,height) && windows.present();
    const bool closed=hadWindows_ && !external;
    const bool local=drawable(data);
    if(!external && !local){stop(feed);return;}
    if(!closed && (now<next_ || (external && !windows.sampled())))return;
    ImDrawData client{};
    client.DisplaySize=ImVec2(float(width),float(height));
    if(!local)data=&client;
#else
    if(!device || !ctx || !width || !height)return;
    if(!drawable(data)) {stop(feed);return;}
    if(now<next_)return;
#endif
    // Bounds of the visible geometry, so the headset only shades the
    // part of the sheet that holds windows.
    float l=data->DisplaySize.x,t=data->DisplaySize.y,r=0,b=0;
    Digest digest;
    digest.add(uint64_t(width)<<32|height);
    for(int i=0;i<data->CmdListsCount;++i) {
        const auto& list=*data->CmdLists[i];
        if(list.VtxBuffer.empty() || list.IdxBuffer.empty())continue;
        float x0=1e9f,y0=1e9f,x1=-1e9f,y1=-1e9f;
        for(const auto& v:list.VtxBuffer) {
            x0=std::min(x0,v.pos.x);y0=std::min(y0,v.pos.y);
            x1=std::max(x1,v.pos.x);y1=std::max(y1,v.pos.y);
        }
        for(const auto& cmd:list.CmdBuffer) {
            if(cmd.UserCallback || !cmd.ElemCount)continue;
            const float cl=std::max(x0,cmd.ClipRect.x)-data->DisplayPos.x,ct=std::max(y0,cmd.ClipRect.y)-data->DisplayPos.y;
            const float cr=std::min(x1,cmd.ClipRect.z)-data->DisplayPos.x,cb=std::min(y1,cmd.ClipRect.w)-data->DisplayPos.y;
            if(cl<cr && ct<cb) {l=std::min(l,cl);t=std::min(t,ct);r=std::max(r,cr);b=std::max(b,cb);}
            digest.add(&cmd.ClipRect,sizeof cmd.ClipRect);
            digest.add(uint64_t(reinterpret_cast<uintptr_t>(cmd.TextureId)));
            digest.add(uint64_t(cmd.VtxOffset)<<32|cmd.IdxOffset);
            digest.add(cmd.ElemCount);
        }
        digest.add(list.VtxBuffer.Data,size_t(list.VtxBuffer.Size)*sizeof(ImDrawVert));
        digest.add(list.IdxBuffer.Data,size_t(list.IdxBuffer.Size)*sizeof(ImDrawIdx));
    }
    float bounds[]{std::clamp((l-1)/data->DisplaySize.x,0.f,1.f),std::clamp((t-1)/data->DisplaySize.y,0.f,1.f),
                         std::clamp((r+1)/data->DisplaySize.x,0.f,1.f),std::clamp((b+1)/data->DisplaySize.y,0.f,1.f)};
#ifdef GW2VR_TEST_ADDON_WINDOWS
    if(external) {
        if(!(l<r && t<b)){bounds[0]=bounds[1]=1;bounds[2]=bounds[3]=0;}
        windows.expand(bounds);
    }
    if(!(bounds[0]<bounds[2] && bounds[1]<bounds[3])) {stop(feed);return;}
#else
    if(!(l<r && t<b)) {stop(feed);return;}
#endif
    next_=now+intervalMs;
#ifdef GW2VR_TEST_ADDON_WINDOWS
    // A meter can change in place with identical local ImGui data.
    if(external || closed)refresh_=0;
#endif
    if(shown_ && digest.value==hash_ && now<refresh_)return;
    if(!initialize(device))return;
    auto* target=feed.begin(device,width,height);
    if(!target) {
#ifdef GW2VR_TEST_ADDON_WINDOWS
        if(external)++windows.counts.busy;
        if(closed)stop(feed);
#endif
        next_=now;return; // the headset is reading, try on the next frame
    }
    {
        SavedState saved(ctx);
        constexpr float clear[4]{};
        ctx->ClearRenderTargetView(target,clear);
#ifdef GW2VR_TEST_ADDON_WINDOWS
        if(external) {
            // An empty client-sized list binds the same trusted pipeline,
            // with no external callbacks or shader code.
            draw(ctx,target,client,width,height);
            windows.draw(ctx);
        }
        if(local && upload(ctx,*data))draw(ctx,target,*data,width,height);
#else
        if(upload(ctx,*data))draw(ctx,target,*data,width,height);
#endif
    }
    feed.end(ctx,bounds);
#ifdef GW2VR_TEST_ADDON_WINDOWS
    windows.counts.sent+=external;
    windows.counts.closed+=closed;
    hadWindows_=external;
#endif
    hash_=digest.value;
    refresh_=now+refreshMs;
    shown_=true;
    ++updates_;
} catch(...) {}

void MenuCapture::onto(ID3D11Device* device,ID3D11DeviceContext* ctx,ID3D11RenderTargetView* target,const ImDrawData& data,
                       unsigned width,unsigned height) noexcept try {
    if(!device || !ctx || !target || !drawable(&data) || !initialize(device))return;
    SavedState saved(ctx);
    if(upload(ctx,data))draw(ctx,target,data,width,height);
} catch(...) {}

bool MenuCapture::initialize(ID3D11Device* device) {
    if(device_.Get()==device)return ready_;
    device_=device;
    ready_=false;
    vertexRoom_=indexRoom_=0;
#ifdef GW2VR_TEST_ADDON_WINDOWS
    vertices_.Reset();indices_.Reset();
#endif
    const auto vs=compile("vs","vs_4_0"),ps=compile("ps","ps_4_0");
    if(!vs || !ps)return false;
    const D3D11_INPUT_ELEMENT_DESC inputs[]{
        {"POSITION",0,DXGI_FORMAT_R32G32_FLOAT,0,UINT(offsetof(ImDrawVert,pos)),D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,UINT(offsetof(ImDrawVert,uv)),D3D11_INPUT_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,UINT(offsetof(ImDrawVert,col)),D3D11_INPUT_PER_VERTEX_DATA,0}};
    D3D11_BUFFER_DESC cb{};cb.ByteWidth=16;cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
#ifdef GW2VR_TEST_ADDON_WINDOWS
    cb.ByteWidth=64;
#endif
    D3D11_SAMPLER_DESC sd{};
    sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_WRAP;
    sd.ComparisonFunc=D3D11_COMPARISON_ALWAYS;sd.MaxLOD=D3D11_FLOAT32_MAX;
    // Same colours as the desktop, with coverage collected in alpha.
    D3D11_BLEND_DESC bd{};auto& b=bd.RenderTarget[0];
    b.BlendEnable=TRUE;b.SrcBlend=D3D11_BLEND_SRC_ALPHA;b.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
    b.SrcBlendAlpha=D3D11_BLEND_ONE;b.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
    b.BlendOp=b.BlendOpAlpha=D3D11_BLEND_OP_ADD;b.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.ScissorEnable=rd.DepthClipEnable=TRUE;
    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthFunc=D3D11_COMPARISON_ALWAYS;
    dd.FrontFace={D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_KEEP,D3D11_COMPARISON_ALWAYS};
    dd.BackFace=dd.FrontFace;
    ready_=SUCCEEDED(device->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,vertex_.ReleaseAndGetAddressOf())) &&
        SUCCEEDED(device->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,pixel_.ReleaseAndGetAddressOf())) &&
        SUCCEEDED(device->CreateInputLayout(inputs,3,vs->GetBufferPointer(),vs->GetBufferSize(),layout_.ReleaseAndGetAddressOf())) &&
        SUCCEEDED(device->CreateBuffer(&cb,nullptr,params_.ReleaseAndGetAddressOf())) &&
        SUCCEEDED(device->CreateSamplerState(&sd,sampler_.ReleaseAndGetAddressOf())) &&
        SUCCEEDED(device->CreateBlendState(&bd,blend_.ReleaseAndGetAddressOf())) &&
        SUCCEEDED(device->CreateRasterizerState(&rd,raster_.ReleaseAndGetAddressOf())) &&
        SUCCEEDED(device->CreateDepthStencilState(&dd,depth_.ReleaseAndGetAddressOf()));
    return ready_;
}

bool MenuCapture::upload(ID3D11DeviceContext* ctx,const ImDrawData& data) {
    const auto room=[&](ComPtr<ID3D11Buffer>& buffer,unsigned& have,unsigned need,UINT stride,UINT bind) {
        if(buffer && have>=need)return true;
        D3D11_BUFFER_DESC d{};
        have=need+need/2+1024;
        d.ByteWidth=have*stride;d.Usage=D3D11_USAGE_DYNAMIC;
        d.BindFlags=bind;d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        if(SUCCEEDED(device_->CreateBuffer(&d,nullptr,buffer.ReleaseAndGetAddressOf())))return true;
        have=0;
        return false;
    };
    if(!room(vertices_,vertexRoom_,unsigned(data.TotalVtxCount),sizeof(ImDrawVert),D3D11_BIND_VERTEX_BUFFER) ||
       !room(indices_,indexRoom_,unsigned(data.TotalIdxCount),sizeof(ImDrawIdx),D3D11_BIND_INDEX_BUFFER))return false;
    D3D11_MAPPED_SUBRESOURCE v{},i{};
    if(FAILED(ctx->Map(vertices_.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&v)))return false;
    if(FAILED(ctx->Map(indices_.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&i))) {ctx->Unmap(vertices_.Get(),0);return false;}
    auto* vertex=static_cast<ImDrawVert*>(v.pData);
    auto* index=static_cast<ImDrawIdx*>(i.pData);
    unsigned usedV=0,usedI=0;
    bool complete=true;
    for(int n=0;n<data.CmdListsCount;++n) {
        const auto& list=*data.CmdLists[n];
        const unsigned nv=unsigned(list.VtxBuffer.Size),ni=unsigned(list.IdxBuffer.Size);
        // Never trust the totals over the lists themselves.
        if(usedV+nv>vertexRoom_ || usedI+ni>indexRoom_) {complete=false;break;}
        if(nv)std::memcpy(vertex+usedV,list.VtxBuffer.Data,nv*sizeof(ImDrawVert));
        if(ni)std::memcpy(index+usedI,list.IdxBuffer.Data,ni*sizeof(ImDrawIdx));
        usedV+=nv;usedI+=ni;
    }
    ctx->Unmap(vertices_.Get(),0);ctx->Unmap(indices_.Get(),0);
    return complete;
}

void MenuCapture::draw(ID3D11DeviceContext* c,ID3D11RenderTargetView* target,const ImDrawData& data,unsigned w,unsigned h) {
    const float scale[]{2/data.DisplaySize.x,-2/data.DisplaySize.y,
                        -1-2*data.DisplayPos.x/data.DisplaySize.x,1+2*data.DisplayPos.y/data.DisplaySize.y};
#ifdef GW2VR_TEST_ADDON_WINDOWS
    const float projection[]{scale[0],0,0,0, 0,scale[1],0,0, 0,0,.5f,0, scale[2],scale[3],.5f,1};
    c->UpdateSubresource(params_.Get(),0,nullptr,projection,0,0);
#else
    c->UpdateSubresource(params_.Get(),0,nullptr,scale,0,0);
#endif
    c->OMSetRenderTargets(1,&target,nullptr);
    // The overlay is laid out in client pixels. Fill the whole image in
    // case the game's picture was created at another size.
    const D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
    const float sx=w/data.DisplaySize.x,sy=h/data.DisplaySize.y;
    constexpr float factor[4]{};
    c->RSSetViewports(1,&vp);c->RSSetState(raster_.Get());
    c->OMSetBlendState(blend_.Get(),factor,~0u);c->OMSetDepthStencilState(depth_.Get(),0);
    const UINT stride=sizeof(ImDrawVert),offset=0;
    c->IASetInputLayout(layout_.Get());
    c->IASetVertexBuffers(0,1,vertices_.GetAddressOf(),&stride,&offset);
    c->IASetIndexBuffer(indices_.Get(),sizeof(ImDrawIdx)==2?DXGI_FORMAT_R16_UINT:DXGI_FORMAT_R32_UINT,0);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(vertex_.Get(),nullptr,0);c->VSSetConstantBuffers(0,1,params_.GetAddressOf());
    c->PSSetShader(pixel_.Get(),nullptr,0);c->PSSetSamplers(0,1,sampler_.GetAddressOf());
    c->GSSetShader(nullptr,nullptr,0);c->HSSetShader(nullptr,nullptr,0);c->DSSetShader(nullptr,nullptr,0);
    unsigned baseV=0,baseI=0;
    for(int n=0;n<data.CmdListsCount;++n) {
        const auto& list=*data.CmdLists[n];
        for(const auto& cmd:list.CmdBuffer) {
            // A callback belongs to the original pass. Running it a
            // second time could draw into the wrong target.
            if(cmd.UserCallback || !cmd.ElemCount || !cmd.TextureId)continue;
            const D3D11_RECT clip{LONG((cmd.ClipRect.x-data.DisplayPos.x)*sx),LONG((cmd.ClipRect.y-data.DisplayPos.y)*sy),
                                  LONG((cmd.ClipRect.z-data.DisplayPos.x)*sx),LONG((cmd.ClipRect.w-data.DisplayPos.y)*sy)};
            if(clip.left>=clip.right || clip.top>=clip.bottom)continue;
            auto* image=static_cast<ID3D11ShaderResourceView*>(cmd.TextureId);
            c->RSSetScissorRects(1,&clip);
            c->PSSetShaderResources(0,1,&image);
            c->DrawIndexed(cmd.ElemCount,cmd.IdxOffset+baseI,int(cmd.VtxOffset+baseV));
        }
        baseV+=unsigned(list.VtxBuffer.Size);
        baseI+=unsigned(list.IdxBuffer.Size);
    }
}
} // namespace vr
