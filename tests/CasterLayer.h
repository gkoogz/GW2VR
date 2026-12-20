#pragma once
// The simulator holds one immutable, calibrated, camera-space triangle
// list on its private device. No read from the game device. No actor data.
// Preserve textured surfaces when a less accurate caster is coplanar.
#include "CapturedBatch.h"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
namespace vr {
class CasterLayer {
    template<typename T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11VertexShader> vs_;
    Ptr<ID3D11PixelShader> ps_;
    Ptr<ID3D11InputLayout> layout_;
    Ptr<ID3D11Buffer> vertices_, constants_;
    Ptr<ID3D11RasterizerState> raster_;
    Ptr<ID3D11DepthStencilState> depth_;
    UINT count_{},firstTier_{};
    good_render::Camera origin_{};
    ULONGLONG stamp_{};
    struct Parameters { float screen[16],up[4],sun[4]; };
public:
    UINT count() const noexcept {return count_;}
    uint64_t stamp() const noexcept {return stamp_;}
    bool build(ID3D11Device* d,const ShadowSurface& mesh,const good_render::Camera& c,ULONGLONG stamp) {
        count_=0;
        CameraDelta delta;
        if(!d || mesh.points.empty() || mesh.points.size()%3 || mesh.points.size()>6000000 ||
           !relativeCamera(c,c,delta) || !stamp) return false;
        for(const auto& p:mesh.points)
            if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)) return false;
        // Vertices from the stream-out replay are expanded triangle corners.
        for(size_t i=0;i<mesh.indices.size();++i) if(mesh.indices[i]!=i) return false;
        if(!mesh.indices.empty() && mesh.indices.size()!=mesh.points.size()) return false;
        static constexpr char code[]=R"(
        cbuffer View : register(b0) { row_major float4x4 screen; float4 up; float4 sun; };
        struct V {float4 p: SV_Position; float3 m:TEXCOORD0;};
        V project(float3 p:POSITION){
            V v; v.m=p;
            v.p=mul(float4(p.xy,.08,p.z),screen);
            // Reversed depth. Let full-quality geometry win within 1.2%.
            v.p.z=.08*.988;
            return v;
        }
        float4 shade(V v):SV_Target {
            float3 n=cross(ddx(v.m),ddy(v.m));
            n*=rsqrt(max(dot(n,n),1e-20));
            float horizontal=abs(dot(n,up.xyz));
            float key=saturate(.5+.5*dot(n,sun.xyz));
            float3 stone=lerp(float3(.028,.047,.070),float3(.127,.167,.226),key);
            float3 road=float3(.135,.168,.252);
            float3 base=lerp(stone,road,smoothstep(.83,.99,horizontal)*.67);
            float3 fog=float3(.017,.049,.085);
            float range=rcp(max(.0001,v.p.w));
            return float4(lerp(base,fog,saturate(1-exp(-.009*range))),1);
        })";
        Ptr<ID3DBlob> v,p;
        if(FAILED(D3DCompile(code,sizeof(code)-1,nullptr,nullptr,nullptr,"project","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&v,nullptr)) ||
           FAILED(D3DCompile(code,sizeof(code)-1,nullptr,nullptr,nullptr,"shade","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&p,nullptr))) return false;
        D3D11_INPUT_ELEMENT_DESC input{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0};
        if(FAILED(d->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs_)) ||
           FAILED(d->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps_)) ||
           FAILED(d->CreateInputLayout(&input,1,v->GetBufferPointer(),v->GetBufferSize(),&layout_))) return false;
        D3D11_RASTERIZER_DESC r{};r.FillMode=D3D11_FILL_SOLID;r.CullMode=D3D11_CULL_NONE;r.DepthClipEnable=TRUE;
        D3D11_DEPTH_STENCIL_DESC ds{};ds.DepthEnable=TRUE;ds.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
        ds.DepthFunc=D3D11_COMPARISON_GREATER;
        if(FAILED(d->CreateRasterizerState(&r,&raster_)) || FAILED(d->CreateDepthStencilState(&ds,&depth_))) return false;
        D3D11_BUFFER_DESC desc{};desc.ByteWidth=UINT(mesh.points.size()*sizeof(SurfacePoint));
        desc.Usage=D3D11_USAGE_IMMUTABLE;desc.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA init{mesh.points.data(),0,0};
        if(FAILED(d->CreateBuffer(&desc,&init,&vertices_))) return false;
        desc.ByteWidth=sizeof(Parameters);desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(FAILED(d->CreateBuffer(&desc,nullptr,&constants_))) return false;
        if(mesh.baselineCorners>mesh.points.size() || mesh.baselineCorners%3) return false;
        count_=UINT(mesh.points.size());
        firstTier_=mesh.baselineCorners ? UINT(mesh.baselineCorners) : std::min(1800000u,count_);
        origin_=c;stamp_=stamp;return true;
    }
    bool usable(const good_render::Camera& cam,ULONGLONG now,CameraDelta& diff) const noexcept {
        return count_ && now>=stamp_ && now-stamp_<=240000 && relativeCamera(origin_,cam,diff) &&
               std::hypot(diff.translation[0],diff.translation[1],diff.translation[2])<=55.f;
    }
    bool draw(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,ID3D11DepthStencilView* z,
              UINT w,UINT h,const Eye& e,const good_render::Camera& cam,ULONGLONG now,unsigned tier=0) const {
        CameraDelta diff;
        const UINT start=tier==2?firstTier_:0;
        const UINT stop=tier==1?firstTier_:count_;
        if(stop<=start || tier>2) return false;
        if(!ctx || !rt || !z || !w || !h || !usable(cam,now,diff)) return false;
        Parameters params{};
        if(!eyeClipMatrix(ClipSource{{1,1},1,0,.08f},e,params.screen,&diff)) return false;
        const auto* u=origin_.up;
        const auto* f=origin_.front;
        params.up[0]=u[2]*f[0]-u[0]*f[2];params.up[1]=u[1];params.up[2]=f[1];
        params.sun[0]=.48f;params.sun[1]=.83f;params.sun[2]=-.28f;
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&params,0,0);
        ctx->OMSetRenderTargets(1,&rt,z);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        ctx->OMSetDepthStencilState(depth_.Get(),0);
        const D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
        ctx->RSSetViewports(1,&vp);
        ctx->RSSetState(raster_.Get());
        ctx->IASetInputLayout(layout_.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const UINT stride=sizeof(SurfacePoint),offset=0;
        ctx->IASetVertexBuffers(0,1,vertices_.GetAddressOf(),&stride,&offset);
        ctx->VSSetShader(vs_.Get(),nullptr,0);ctx->GSSetShader(nullptr,nullptr,0);
        ctx->PSSetShader(ps_.Get(),nullptr,0);
        ctx->VSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->PSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->Draw(stop-start,start);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        return true;
    }
};

// Hold a few static views across consecutive light updates. Never displace
// a known-good set on calibration failure or out-of-order completion.
class CasterHistory {
    std::array<CasterLayer,3> layers_{};
    unsigned size_{};
public:
    void reset() noexcept {layers_={};size_=0;}
    unsigned count() const noexcept {return size_;}
    unsigned usable(const good_render::Camera& cam,ULONGLONG now) const noexcept {
        unsigned live=0;
        CameraDelta delta{};
        for(unsigned i=0;i<size_;++i) live+=layers_[i].usable(cam,now,delta);
        return live;
    }
    unsigned vertices() const noexcept {
        unsigned total=0;
        for(unsigned i=0;i<size_;++i) total+=layers_[i].count();
        return total;
    }
    uint64_t newest() const noexcept {return size_ ? layers_[0].stamp() : 0;}
    bool adopt(ID3D11Device* dev,const CapturedBatch& packet) {
        if(packet.supplement.points.empty()) return false;
        auto stamp=packet.supplementTime?packet.supplementTime:packet.time;
        const auto& cam=packet.supplementTime?packet.supplementCamera:packet.camera;
        if(stamp<=newest()) return false;
        CasterLayer layer;
        if(!layer.build(dev,packet.supplement,cam,stamp)) return false;
        unsigned retain=0,total=layer.count();
        const UINT ceiling=packet.expandedShadow || total>1800000u ? 10800000u : 3600000u;
        while(retain<size_ && retain+1<layers_.size() &&
            layers_[retain].count()<=ceiling-std::min(ceiling,total)) {
            total+=layers_[retain++].count();
        }
        for(unsigned i=retain;i>0;--i) layers_[i]=std::move(layers_[i-1]);
        for(unsigned i=retain+1;i<size_;++i) layers_[i]={};
        layers_[0]=std::move(layer);
        size_=retain+1;
        return true;
    }
    bool draw(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,ID3D11DepthStencilView* z,
              UINT w,UINT h,const Eye& e,const good_render::Camera& cam,ULONGLONG now,unsigned tier=0) const {
        bool any=false;
        for(unsigned i=0;i<size_;++i)
            any=layers_[i].draw(ctx,rt,z,w,h,e,cam,now,tier)||any;
        return any;
    }
};
}
