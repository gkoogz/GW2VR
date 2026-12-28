#include "CurvedScreen.h"
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>

namespace vr {
using Microsoft::WRL::ComPtr;
struct CurvedScreen::Params {
    float view[16];
    float flat[4];   // half width, half height, tilt sine and cosine
    float arc[4];    // longitude and latitude spans, sphere radius, bulge
    float bounds[4];
    float look[4];   // opacity, transparent, distance to the sheet, room opacity
    float cursor[4]; // position and source size
    float right[4],up[4],back[4]; // eye axes, lens edges in w: left, right, up
    float place[4];  // eye position in metres, lower lens edge
};
namespace {
constexpr unsigned columns=96,rows=48;
constexpr char shader[]=R"hlsl(
cbuffer Params:register(b0) {
    row_major float4x4 view;
    float4 flatSheet,arc,bounds,look,cursor,right,up,back,place;
};
Texture2D<float4> image:register(t0);
SamplerState smooth:register(s0);
struct Point {float4 p:SV_Position;float2 uv:TEXCOORD0;};

Point sheetVertex(uint id:SV_VertexID) {
    static const float2 corners[6]={float2(0,0),float2(1,0),float2(0,1),float2(0,1),float2(1,0),float2(1,1)};
    uint cell=id/6;
    float2 at=float2(cell%COLUMNS,cell/COLUMNS)+corners[id%6];
    Point o;
    o.uv=lerp(bounds.xy,bounds.zw,at/float2(COLUMNS,ROWS));
    // Keep in step with HudPlacement::point.
    float x=2*o.uv.x-1,y=(1-2*o.uv.y)*(1+arc.w*saturate(1-x*x));
    float3 p=float3(x*flatSheet.x,y*flatSheet.y,1);
    if(arc.z>0) {
        float longitude=x*arc.x,t=y*arc.y;
        float r=1/cosh(t);
        p=float3(sin(longitude)*r,tanh(t),cos(longitude)*r-1)*arc.z;
        p.z+=1;
    }
    p=look.z*float3(p.x,p.y*flatSheet.w-p.z*flatSheet.z,p.z*flatSheet.w+p.y*flatSheet.z);
    o.p=mul(float4(p.xy,1,p.z),view);
    return o;
}
float3 decode(float3 c) {
    return lerp(c/12.92,pow(max(0,(c+.055)/1.055),2.4),step(.04045,c));
}
float4 sheetPixel(Point v):SV_Target {
    float4 c=image.Sample(smooth,v.uv);
    float4 result;
    if(look.y>0) {
        // Windows were blended in display RGB. Fit the same result over
        // black and white for this linear target, as the game HUD does.
        float3 black=decode(c.rgb),white=decode(saturate(c.rgb+1-c.a));
        result=float4(black,saturate(1-dot(white-black,float3(.2126,.7152,.0722))));
    } else {
        // Soften the outer rim by about one eye pixel.
        float2 rim=saturate(min(v.uv,1-v.uv)/max(fwidth(v.uv),1.e-5));
        result=float4(decode(c.rgb),1)*(rim.x*rim.y);
    }
    if(cursor.x>=0) {
        // Fallback only. The sheet leaves this disabled when the golden
        // pointer is drawn from the same physical mouse position.
        float radius=clamp(cursor.w/110,7,20);
        float range=length((v.uv-cursor.xy)*cursor.zw);
        float soft=max(fwidth(range),.75);
        float ring=abs(range-radius);
        float white=max(1-smoothstep(1.6,1.6+soft,ring),1-smoothstep(1.6,1.6+soft,range));
        float dark=max(1-smoothstep(3.6,3.6+soft,ring),1-smoothstep(3.6,3.6+soft,range));
        result=float4(white.xxx,dark)+result*(1-dark);
    }
    result*=look.x;
    if(result.a<.002)discard;
    return result;
}

float4 roomVertex(uint id:SV_VertexID):SV_Position {
    float2 uv=float2((id<<1)&2,id&2);
    return float4(uv*float2(2,-2)+float2(-1,1),0,1);
}
float4 roomPixel(float4 pos:SV_Position):SV_Target {
    float2 uv=pos.xy/cursor.zw;
    float2 tangent=float2(lerp(right.w,up.w,uv.x),lerp(back.w,place.w,uv.y));
    float3 ray=normalize(tangent.x*right.xyz+tangent.y*up.xyz-back.xyz);
    // A dim blue dusk with a level horizon to steady the eye.
    float3 colour=lerp(float3(.020,.027,.041),float3(.003,.0045,.010),
                       smoothstep(0,.75,ray.y));
    if(ray.y<0) {
        // The floor is a metre and a quarter below the seated eye. A soft
        // pool of light marks the seat and moves correctly with the head.
        float2 floorAt=place.xz+ray.xz*(-(1.25+place.y)/min(ray.y,-.001));
        float pool=exp(-dot(floorAt,floorAt)*.10);
        colour=lerp(float3(.020,.027,.041),float3(.006,.008,.012)+pool*float3(.016,.019,.024),
                    smoothstep(0,.16,-ray.y));
    }
    // One display step of ordered noise. Dark ramps band badly otherwise.
    float noise=frac(52.9829189*frac(dot(floor(pos.xy),float2(.06711056,.00583715))))-.5;
    colour=pow(max(0,pow(colour,1/2.2)+noise/255),2.2);
    return float4(colour,1)*look.w;
}
)hlsl";

ComPtr<ID3DBlob> compile(const char* entry,const char* profile) {
    const D3D_SHADER_MACRO grid[]{{"COLUMNS","96"},{"ROWS","48"},{nullptr,nullptr}};
    static_assert(columns==96 && rows==48);
    ComPtr<ID3DBlob> code,errors;
    if(FAILED(D3DCompile(shader,sizeof(shader)-1,"CurvedScreen",grid,nullptr,entry,profile,
                         D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors))) {
        if(errors)OutputDebugStringA(static_cast<const char*>(errors->GetBufferPointer()));
        return {};
    }
    return code;
}
// The eye's axes in the seat's right, up, back frame.
void axes(const Eye& eye,float right[4],float up[4],float back[4]) {
    const float x=eye.orientation[0],y=eye.orientation[1],z=eye.orientation[2],w=eye.orientation[3];
    const float r[]{1-2*(y*y+z*z),2*(x*y+z*w),2*(x*z-y*w),eye.left};
    const float u[]{2*(x*y-z*w),1-2*(x*x+z*z),2*(y*z+x*w),eye.right};
    const float b[]{2*(x*z+y*w),2*(y*z-x*w),1-2*(x*x+y*y),eye.up};
    std::copy_n(r,4,right);std::copy_n(u,4,up);std::copy_n(b,4,back);
}
} // namespace

bool ScreenImage::store(ID3D11Device* device,ID3D11DeviceContext* ctx,ID3D11ShaderResourceView* source) noexcept {
    if(!source)return false;
    ComPtr<ID3D11Resource> resource;source->GetResource(&resource);
    ComPtr<ID3D11Texture2D> texture;
    return SUCCEEDED(resource.As(&texture)) && store(device,ctx,texture.Get());
}
bool ScreenImage::store(ID3D11Device* device,ID3D11DeviceContext* ctx,ID3D11Texture2D* source) noexcept {
    if(!device || !ctx || !source)return false;
    D3D11_TEXTURE2D_DESC d{};source->GetDesc(&d);
    if(d.SampleDesc.Count!=1 || d.ArraySize!=1)return false;
    if(!view_ || width_!=d.Width || height_!=d.Height || format_!=d.Format) {
        reset();
        D3D11_TEXTURE2D_DESC own{};
        own.Width=d.Width;own.Height=d.Height;own.Format=d.Format;
        own.MipLevels=0;own.ArraySize=1;own.SampleDesc.Count=1;
        own.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        own.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
        if(FAILED(device->CreateTexture2D(&own,nullptr,&texture_)) ||
           FAILED(device->CreateShaderResourceView(texture_.Get(),nullptr,&view_))) {reset();return false;}
        width_=d.Width;height_=d.Height;format_=d.Format;
    }
    ctx->CopySubresourceRegion(texture_.Get(),0,0,0,0,source,0,nullptr);
    ctx->GenerateMips(view_.Get());
    return true;
}

bool CurvedScreen::init(ID3D11Device* device) noexcept {
    if(!device)return false;
    if(device_.Get()==device)return ready_;
    *this={};
    device_=device;
    const auto sv=compile("sheetVertex","vs_5_0"),sp=compile("sheetPixel","ps_5_0");
    const auto rv=compile("roomVertex","vs_5_0"),rp=compile("roomPixel","ps_5_0");
    if(!sv || !sp || !rv || !rp)return false;
    D3D11_BUFFER_DESC cb{};cb.ByteWidth=sizeof(Params);cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    static_assert(sizeof(Params)%16==0);
    D3D11_SAMPLER_DESC sd{};
    sd.Filter=D3D11_FILTER_ANISOTROPIC;sd.MaxAnisotropy=8;
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc=D3D11_COMPARISON_NEVER;sd.MaxLOD=D3D11_FLOAT32_MAX;
    D3D11_BLEND_DESC bd{};auto& b=bd.RenderTarget[0];
    b.BlendEnable=TRUE;b.SrcBlend=b.SrcBlendAlpha=D3D11_BLEND_ONE;
    b.DestBlend=b.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
    b.BlendOp=b.BlendOpAlpha=D3D11_BLEND_OP_ADD;b.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;
    ready_=SUCCEEDED(device->CreateVertexShader(sv->GetBufferPointer(),sv->GetBufferSize(),nullptr,&sheetVertex_)) &&
        SUCCEEDED(device->CreatePixelShader(sp->GetBufferPointer(),sp->GetBufferSize(),nullptr,&sheetPixel_)) &&
        SUCCEEDED(device->CreateVertexShader(rv->GetBufferPointer(),rv->GetBufferSize(),nullptr,&roomVertex_)) &&
        SUCCEEDED(device->CreatePixelShader(rp->GetBufferPointer(),rp->GetBufferSize(),nullptr,&roomPixel_)) &&
        SUCCEEDED(device->CreateBuffer(&cb,nullptr,&params_)) && SUCCEEDED(device->CreateSamplerState(&sd,&sampler_)) &&
        SUCCEEDED(device->CreateBlendState(&bd,&blend_)) && SUCCEEDED(device->CreateRasterizerState(&rd,&raster_));
    return ready_;
}
void CurvedScreen::begin(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Params& p) noexcept {
    c->UpdateSubresource(params_.Get(),0,nullptr,&p,0,0);
    const D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
    c->RSSetViewports(1,&vp);c->RSSetState(raster_.Get());
    c->OMSetRenderTargets(1,&rt,nullptr);
    c->OMSetBlendState(blend_.Get(),nullptr,~0u);c->OMSetDepthStencilState(nullptr,0);
    c->IASetInputLayout(nullptr);c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->GSSetShader(nullptr,nullptr,0);c->HSSetShader(nullptr,nullptr,0);c->DSSetShader(nullptr,nullptr,0);
    c->VSSetConstantBuffers(0,1,params_.GetAddressOf());c->PSSetConstantBuffers(0,1,params_.GetAddressOf());
}
void CurvedScreen::finish(ID3D11DeviceContext* c) noexcept {
    ID3D11ShaderResourceView* empty=nullptr;
    c->PSSetShaderResources(0,1,&empty);
    c->OMSetRenderTargets(0,nullptr,nullptr);
    c->OMSetBlendState(nullptr,nullptr,~0u);c->RSSetState(nullptr);
}
bool CurvedScreen::sheet(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,
                         const Eye& eye,const Sheet& s) noexcept {
    Params p{};
    if(!ready_ || !c || !rt || !w || !h || !s.image || !s.width || !s.height || !(s.opacity>0) ||
       !s.panel.matrix(eye,s.scale,p.view))return false;
    std::copy_n(s.bounds,4,p.bounds);
    const bool cursor=s.cursorX>=0 && s.cursorX<1 && s.cursorY>=0 && s.cursorY<1;
    if(cursor) {
        // Cover the ring even beyond the used part of the image.
        const float x=26.f/s.width,y=26.f/s.height;
        p.bounds[0]=std::min(p.bounds[0],s.cursorX-x);p.bounds[1]=std::min(p.bounds[1],s.cursorY-y);
        p.bounds[2]=std::max(p.bounds[2],s.cursorX+x);p.bounds[3]=std::max(p.bounds[3],s.cursorY+y);
    }
    for(auto& v:p.bounds)v=std::clamp(v,0.f,1.f);
    if(!(p.bounds[0]<p.bounds[2] && p.bounds[1]<p.bounds[3]))return false;
    const auto& q=s.panel;
    const float flat[]{q.halfWidth,q.halfHeight,q.sine,q.cosine};
    const float arc[]{q.angleX,q.angleY,q.curve>0?1.f/q.curve:0.f,q.bulge};
    std::copy_n(flat,4,p.flat);std::copy_n(arc,4,p.arc);
    p.look[0]=std::min(s.opacity,1.f);p.look[1]=s.transparent?1.f:0.f;p.look[2]=q.metres;
    p.cursor[0]=cursor?s.cursorX:-1.f;p.cursor[1]=s.cursorY;
    p.cursor[2]=float(s.width);p.cursor[3]=float(s.height);
    begin(c,rt,w,h,p);
    c->VSSetShader(sheetVertex_.Get(),nullptr,0);c->PSSetShader(sheetPixel_.Get(),nullptr,0);
    c->PSSetShaderResources(0,1,&s.image);c->PSSetSamplers(0,1,sampler_.GetAddressOf());
    c->Draw(columns*rows*6,0);
    finish(c);
    return true;
}
bool CurvedScreen::room(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,
                        const Eye& eye,float scale,float opacity) noexcept {
    if(!ready_ || !c || !rt || !w || !h || !(opacity>0) || !(scale>0))return false;
    Params p{};
    axes(eye,p.right,p.up,p.back);
    for(int i=0;i<3;++i)p.place[i]=eye.position[i]*scale;
    p.place[3]=eye.down;
    p.look[3]=std::min(opacity,1.f);
    p.cursor[2]=float(w);p.cursor[3]=float(h);
    begin(c,rt,w,h,p);
    c->VSSetShader(roomVertex_.Get(),nullptr,0);c->PSSetShader(roomPixel_.Get(),nullptr,0);
    c->Draw(3,0);
    finish(c);
    return true;
}
} // namespace vr
