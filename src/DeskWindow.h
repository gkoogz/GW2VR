#pragma once
#include "View.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace vr {
// An opening in the picture where the real keyboard is. The headset's own
// cameras fill it, so hands and keys appear where they really are. No image
// of the room ever reaches this program.
class DeskWindow {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11VertexShader> vs_;
    Ptr<ID3D11PixelShader> ps_;
    Ptr<ID3D11Buffer> constants_;
    Ptr<ID3D11BlendState> blend_;
    Ptr<ID3D11DepthStencilState> depth_;
    Ptr<ID3D11RasterizerState> raster_;
    bool failed_{},shown_{};
public:
    struct Constants {
        float right[4],up[4],back[4]; // eye axes, w holds the eye position
        float lens[4];                // left, right, down, up tangents
        float area[4];                // centre right, height, centre back, soft edge
        float half[4];                // half width, half depth, corner, on
        float turn[4];                // cosine and sine about the vertical
    };
    static_assert(sizeof(Constants)%16==0);
    static constexpr float shape=.42f; // usual depth of the opening for its width
    // Metres from the recentred head. Down and forward are positive.
    struct Place {float right{},forward{.42f},down{.42f},width{.56f},turn{};
                  float depth{}; // front to back, 0 follows the width
                  float deep() const noexcept {return depth>0 ? depth : shape*width;}};
    static bool opening(const Eye& eye,float scale,const Place& p,Constants& out) noexcept {
        const auto* q=eye.orientation;
        const float n=q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3];
        if(!(std::abs(n-1)<.01f) || !(eye.left<eye.right && eye.down<eye.up) || !(p.width>.05f))return false;
        const float x=q[0],y=q[1],z=q[2],w=q[3];
        out={{1-2*(y*y+z*z),2*(x*y+w*z),2*(x*z-w*y),eye.position[0]*scale},
             {2*(x*y-w*z),1-2*(x*x+z*z),2*(y*z+w*x),eye.position[1]*scale},
             {2*(x*z+w*y),2*(y*z-w*x),1-2*(x*x+y*y),eye.position[2]*scale},
             {eye.left,eye.right,eye.down,eye.up},
             {p.right,-p.down,-p.forward,.018f},
             {.5f*p.width,.5f*p.deep(),.03f,1},
             {std::cos(p.turn),std::sin(p.turn)}};
        return true;
    }
    // How open a direction is. The same maths as the shader, for tests.
    static float open(const Constants& c,float u,float v) noexcept {
        const float tx=c.lens[0]+(c.lens[1]-c.lens[0])*u,ty=c.lens[3]+(c.lens[2]-c.lens[3])*v;
        float ray[3];
        for(int i=0;i<3;++i)ray[i]=tx*c.right[i]+ty*c.up[i]-c.back[i];
        const float eye[]{c.right[3],c.up[3],c.back[3]};
        const float drop=eye[1]-c.area[1];
        if(!(ray[1]<-.05f) || !(drop>.02f))return 0;
        const float t=drop/-ray[1];
        const float x=eye[0]+t*ray[0]-c.area[0],z=eye[2]+t*ray[2]-c.area[2];
        const float dx=std::abs(x*c.turn[0]-z*c.turn[1])-(c.half[0]-c.half[2]);
        const float dz=std::abs(x*c.turn[1]+z*c.turn[0])-(c.half[1]-c.half[2]);
        const float d=std::hypot(std::max(dx,0.f),std::max(dz,0.f))+std::min(std::max(dx,dz),0.f)-c.half[2];
        return std::clamp(-d/c.area[3],0.f,1.f);
    }
    // Some part of the opening lies within `reach` (a tangent) of straight
    // ahead. At the lower rim of the lens it is of no use to the player.
    static bool inSight(const Constants& c,float reach) noexcept {
        constexpr int side=32;
        for(int y=0;y<side;++y)for(int x=0;x<side;++x) {
            const float u=(x+.5f)/side,v=(y+.5f)/side;
            const float tx=c.lens[0]+(c.lens[1]-c.lens[0])*u,ty=c.lens[3]+(c.lens[2]-c.lens[3])*v;
            if(tx*tx+ty*ty<reach*reach && open(c,u,v)>0)return true;
        }
        return false;
    }
    // Asked once per pair, for its first eye. A runtime that streams to the
    // headset (Steam Link) carries the camera view by keying out a colour,
    // green, from the whole picture. So the opening is there, and the blend
    // asked for, only while the player looks towards the keyboard: it opens
    // about 36 degrees below the middle of the view and closes at 42.
    bool wanted(const Eye& eye,float scale,const Place& place) noexcept {
        Constants c{};
        shown_=opening(eye,scale,place,c) && inSight(c,shown_?.90f:.73f);
        return shown_;
    }
    bool shown() const noexcept {return shown_;}
    bool init(ID3D11Device* device) noexcept {
        if(ps_)return true;
        if(failed_ || !device)return false;
        failed_=true;
        static constexpr char source[]=R"(
cbuffer C:register(b0){float4 right,up,back,lens,area,extent,turn;}
struct V{float4 p:SV_Position;float2 uv:TEXCOORD0;};
V vertex(uint i:SV_VertexID){V o;o.uv=float2((i<<1)&2,i&2);o.p=float4(o.uv.x*2-1,1-o.uv.y*2,0,1);return o;}
float4 pixel(V i):SV_Target{
    float tx=lerp(lens.x,lens.y,i.uv.x),ty=lerp(lens.w,lens.z,i.uv.y);
    float3 ray=tx*right.xyz+ty*up.xyz-back.xyz;
    float3 eye=float3(right.w,up.w,back.w);
    float fall=eye.y-area.y,hole=0;
    if(ray.y<-.05 && fall>.02 && extent.w>0){
        float t=fall/-ray.y;
        float2 q=eye.xz+t*ray.xz-area.xz;
        float2 d=abs(float2(q.x*turn.x-q.y*turn.y,q.x*turn.y+q.y*turn.x))-(extent.xy-extent.z);
        float s=length(max(d,0))+min(max(d.x,d.y),0)-extent.z;
        hole=saturate(-s/area.w);
    }
    return float4(0,0,0,1-hole);
})";
        Ptr<ID3DBlob> v,p;
        const auto build=[&](const char* entry,const char* profile,Ptr<ID3DBlob>& out){
            return SUCCEEDED(D3DCompile(source,sizeof(source)-1,"DeskWindow",nullptr,nullptr,entry,profile,
                                        D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&out,nullptr));
        };
        if(!build("vertex","vs_4_0",v) || !build("pixel","ps_4_0",p) ||
           FAILED(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs_)))return false;
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=sizeof(Constants);b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        // Darken by the opening and replace whatever alpha earlier passes
        // left behind. Everything outside the opening becomes opaque.
        D3D11_BLEND_DESC m{};
        auto& r=m.RenderTarget[0];
        r.BlendEnable=TRUE;r.SrcBlend=D3D11_BLEND_ZERO;r.DestBlend=D3D11_BLEND_SRC_ALPHA;r.BlendOp=D3D11_BLEND_OP_ADD;
        r.SrcBlendAlpha=D3D11_BLEND_ONE;r.DestBlendAlpha=D3D11_BLEND_ZERO;r.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        r.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        D3D11_DEPTH_STENCIL_DESC z{};
        D3D11_RASTERIZER_DESC s{};
        s.FillMode=D3D11_FILL_SOLID;s.CullMode=D3D11_CULL_NONE;s.DepthClipEnable=TRUE;
        if(FAILED(device->CreateBuffer(&b,nullptr,&constants_)) || FAILED(device->CreateBlendState(&m,&blend_)) ||
           FAILED(device->CreateDepthStencilState(&z,&depth_)) || FAILED(device->CreateRasterizerState(&s,&raster_)) ||
           FAILED(device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps_)))return false;
        failed_=false;
        return true;
    }
    bool draw(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& eye,float scale,const Place& place) noexcept {
        Constants data{};
        if(!ps_ || !opening(eye,scale,place,data))return false;
        c->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
        const D3D11_VIEWPORT view{0,0,float(w),float(h),0,1};
        c->OMSetRenderTargets(1,&rt,nullptr);
        c->OMSetBlendState(blend_.Get(),nullptr,~0u);
        c->OMSetDepthStencilState(depth_.Get(),0);
        c->RSSetState(raster_.Get());
        c->RSSetViewports(1,&view);
        c->IASetInputLayout(nullptr);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->VSSetShader(vs_.Get(),nullptr,0);
        c->GSSetShader(nullptr,nullptr,0);
        c->PSSetShader(ps_.Get(),nullptr,0);
        c->PSSetConstantBuffers(0,1,constants_.GetAddressOf());
        c->Draw(3,0);
        return true;
    }
};
} // namespace vr
