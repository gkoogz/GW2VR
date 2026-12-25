#pragma once
#include "View.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vr {
// While another window has the keyboard the game no longer hears the camera
// steering. Its camera stands still, and it goes on leaving out what lies
// beside that camera's view: to the side and behind, the world is bare. Until
// the player is back in the game, everything outside that view is darkened.
class ConeFade {
public:
    static constexpr float delayMs=400,inMs=1600,outMs=450;
    // One step per pair. Returns 0 to 1, eased at both ends.
    float step(bool away,uint64_t now) noexcept {
        // By the clock: while another program is in front, single pictures
        // come a tenth of a second late. A longer gap is no jump.
        const float ms=last_ && now>last_ ? float(std::min<uint64_t>(now-last_,120)) : 0.f;
        last_=now;
        waited_=away?std::min(waited_+ms,delayMs):0;
        at_=away?(waited_>=delayMs?std::min(1.f,at_+ms/inMs):at_):std::max(0.f,at_-ms/outMs);
        return amount();
    }
    float amount() const noexcept {return at_*at_*(3-2*at_);}
    void reset() noexcept {*this={};}
private:
    uint64_t last_{};
    float waited_{},at_{};
};

class ConeShade {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
public:
    static constexpr float darkest=.70f;       // of black, as the eye sees it
    static constexpr float soft=.28f;          // radians from the edge of the view to the full shade, 16 degrees
    struct Constants {
        float right[4],up[4],back[4];          // axes of the eye in the space of the game's camera, w its position
        float lens[4];                         // left, right, down, up tangents of the eye
        float cone[4];                         // tangents of the game's camera, soft, amount
        float depth[4];                        // width and height of the depth, 0: none
    };
    static_assert(sizeof(Constants)%16==0);
    // The eye is placed in the space of the game's camera: +Y up, -Z ahead.
    static bool prepare(const Eye& eye,Lens game,float amount,Constants& out) noexcept {
        const auto* q=eye.orientation;
        const float n=q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3];
        if(!(std::abs(n-1)<.01f) || !(eye.left<eye.right && eye.down<eye.up) || !game.valid() ||
           !std::isfinite(game.tanX) || !std::isfinite(game.tanY) || !(amount>0))return false;
        const float x=q[0],y=q[1],z=q[2],w=q[3];
        out={{1-2*(y*y+z*z),2*(x*y+w*z),2*(x*z-w*y),eye.position[0]},
             {2*(x*y-w*z),1-2*(x*x+z*z),2*(y*z+w*x),eye.position[1]},
             {2*(x*z+w*y),2*(y*z-w*x),1-2*(x*x+y*y),eye.position[2]},
             {eye.left,eye.right,eye.down,eye.up},{game.tanX,game.tanY,soft,std::min(amount,1.f)},{}};
        return true;
    }
    // 0 inside the game's view, 1 fully outside. The same maths as the
    // shader, for tests. ahead: distance along the eye's axis, 0: far away.
    static float outside(const Constants& c,float u,float v,float ahead) noexcept {
        const float tx=c.lens[0]+(c.lens[1]-c.lens[0])*u,ty=c.lens[3]+(c.lens[2]-c.lens[3])*v;
        if(!(ahead>0))ahead=1.e4f;
        float p[3];
        const float eye[]{c.right[3],c.up[3],c.back[3]};
        for(int i=0;i<3;++i)p[i]=eye[i]+ahead*(tx*c.right[i]+ty*c.up[i]-c.back[i]);
        const float ax=std::max(0.f,std::atan2(std::abs(p[0]),-p[2])-std::atan(c.cone[0]));
        const float ay=std::max(0.f,std::atan2(std::abs(p[1]),-p[2])-std::atan(c.cone[1]));
        const float t=std::clamp(std::hypot(ax,ay)/c.cone[2],0.f,1.f);
        return t*t*(3-2*t);
    }
    // depth: what this eye sees, reversed (.08 / metres along its axis), of
    // any size. Without it everything counts as far away.
    bool draw(ID3D11Device* device,ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,
              const Eye& eye,Lens game,float amount,ID3D11ShaderResourceView* depth) noexcept {
        Constants data{};
        if(!rt || !w || !h || !prepare(eye,game,amount,data) || !init(device))return false;
        if(depth) {
            Ptr<ID3D11Resource> r;
            Ptr<ID3D11Texture2D> t;
            depth->GetResource(&r);
            if(SUCCEEDED(r.As(&t))) {
                D3D11_TEXTURE2D_DESC d{};
                t->GetDesc(&d);
                if(d.SampleDesc.Count==1) {data.depth[0]=float(d.Width);data.depth[1]=float(d.Height);}
            }
            if(!data.depth[0])depth=nullptr;
        }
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
        c->PSSetShaderResources(0,1,&depth);
        c->Draw(3,0);
        ID3D11ShaderResourceView* none=nullptr;
        c->PSSetShaderResources(0,1,&none);
        c->OMSetRenderTargets(0,nullptr,nullptr);
        c->OMSetBlendState(nullptr,nullptr,~0u);
        c->RSSetState(nullptr);
        return true;
    }
private:
    bool init(ID3D11Device* device) noexcept {
        if(!device)return false;
        if(device_.Get()==device)return ps_!=nullptr;
        *this={};
        device_=device;
        static constexpr char source[]=R"(
cbuffer C:register(b0){float4 right,up,back,lens,cone,extent;}
Texture2D<float> reversed:register(t0);
struct V{float4 p:SV_Position;float2 uv:TEXCOORD0;};
V vertex(uint i:SV_VertexID){V o;o.uv=float2((i<<1)&2,i&2);o.p=float4(o.uv.x*2-1,1-o.uv.y*2,0,1);return o;}
float4 pixel(V i):SV_Target{
    float tx=lerp(lens.x,lens.y,i.uv.x),ty=lerp(lens.w,lens.z,i.uv.y);
    float ahead=1.e4;
    if(extent.x>0){
        float d=reversed.Load(int3(min(i.uv*extent.xy,extent.xy-1),0));
        if(d>.08e-4)ahead=.08/d;
    }
    float3 p=float3(right.w,up.w,back.w)+ahead*(tx*right.xyz+ty*up.xyz-back.xyz);
    float2 past=max(atan2(abs(p.xy),-p.z)-atan(cone.xy),0);
    float shade=smoothstep(0,1,length(past)/cone.z)*cone.w;
    if(shade<=0)discard;
    // A share of black as the eye sees it, in a picture that blends light.
    // 2 and not 2.2: the encoding is steeper in the dark, and nights are dark.
    return float4(0,0,0,pow(1-DARKEST*shade,2));
})";
        const D3D_SHADER_MACRO sizes[]{{"DARKEST",".70"},{nullptr,nullptr}};
        static_assert(darkest==.70f);
        Ptr<ID3DBlob> v,p;
        const auto build=[&](const char* entry,const char* profile,Ptr<ID3DBlob>& out){
            return SUCCEEDED(D3DCompile(source,sizeof(source)-1,"ConeShade",sizes,nullptr,entry,profile,
                                        D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&out,nullptr));
        };
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=sizeof(Constants);b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_BLEND_DESC m{};
        auto& r=m.RenderTarget[0];
        r.BlendEnable=TRUE;r.SrcBlend=D3D11_BLEND_ZERO;r.DestBlend=D3D11_BLEND_SRC_ALPHA;r.BlendOp=D3D11_BLEND_OP_ADD;
        r.SrcBlendAlpha=D3D11_BLEND_ZERO;r.DestBlendAlpha=D3D11_BLEND_ONE;r.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        r.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED|D3D11_COLOR_WRITE_ENABLE_GREEN|D3D11_COLOR_WRITE_ENABLE_BLUE;
        const D3D11_DEPTH_STENCIL_DESC z{};
        D3D11_RASTERIZER_DESC s{};
        s.FillMode=D3D11_FILL_SOLID;s.CullMode=D3D11_CULL_NONE;s.DepthClipEnable=TRUE;
        return build("vertex","vs_4_0",v) && build("pixel","ps_4_0",p) &&
            SUCCEEDED(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs_)) &&
            SUCCEEDED(device->CreateBuffer(&b,nullptr,&constants_)) && SUCCEEDED(device->CreateBlendState(&m,&blend_)) &&
            SUCCEEDED(device->CreateDepthStencilState(&z,&depth_)) && SUCCEEDED(device->CreateRasterizerState(&s,&raster_)) &&
            SUCCEEDED(device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps_));
    }
    Ptr<ID3D11Device> device_;
    Ptr<ID3D11VertexShader> vs_;
    Ptr<ID3D11PixelShader> ps_; // last: without it nothing is drawn
    Ptr<ID3D11Buffer> constants_;
    Ptr<ID3D11BlendState> blend_;
    Ptr<ID3D11DepthStencilState> depth_;
    Ptr<ID3D11RasterizerState> raster_;
};
} // namespace vr
