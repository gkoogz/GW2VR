#include "Surround.h"
#include "Observer.h"
#include <d3dcompiler.h>
#include <DirectXMath.h>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vr {
namespace {
constexpr unsigned columns=240, rows=135, indexCount=columns*rows*6;
// At most eight views or 32 MP, whichever fills first. The two 32-bit
// surfaces per pixel comprise at most 256 MB of retained history.
constexpr uint64_t lifetime=12000, budget=32000000;
float facing(const good_render::Camera& a,const good_render::Camera& b) {
    return a.front[0]*b.front[0]+a.front[1]*b.front[1]+a.front[2]*b.front[2];
}
float offset(const CameraDelta& d) {
    return std::hypot(d.translation[0],d.translation[1],d.translation[2]);
}
struct Params {
    float matrix[16];
    float metres, minDistance, gain, reserved;
};
const char code[]=R"(
cbuffer Frame:register(b0) {
    row_major float4x4 eye;
    float metres, minDistance, gain, reserved;
}
Texture2D<float> depth:register(t0);
Texture2D<float4> color:register(t1);
SamplerState linearSampler:register(s0);
struct V { float4 clip:SV_Position; float2 uv:TEXCOORD0; float z:TEXCOORD1; };
V vs(uint i:SV_VertexID) {
    V o;
    uint w,h; depth.GetDimensions(w,h);
    o.uv=float2(i%241,i/241)/float2(240,135);
    float z=depth.Load(int3(min(uint2(o.uv*float2(w,h)),uint2(w-1,h-1)),0))*metres;
    o.z=z;
    o.clip=mul(float4((o.uv*float2(2,-2)+float2(-1,1))*z,.08,z),eye);
    return o;
}
[maxvertexcount(3)] void gs(triangle V vertices[3],inout TriangleStream<V> stream) {
    float a=vertices[0].z,b=vertices[1].z,c=vertices[2].z;
    float lo=min(a,min(b,c)),hi=max(a,max(b,c));
    if(!(lo>=minDistance && hi<=metres*1.001 && hi<=lo*1.14)) return;
    for(int i=0;i<3;++i) stream.Append(vertices[i]);
}
float4 ps(V v):SV_Target {
    float3 rgb=color.SampleLevel(linearSampler,v.uv,0).rgb;
    float3 l=lerp(rgb/12.92,pow((rgb+.055)/1.055,2.4),step(.04045,rgb));
    return float4(l*gain,1);
}
// For near-coincident camera origins the depth mesh drops too many small
// triangles on silhouettes. Instead solve one source ray per target pixel.
struct Ray { float4 clip:SV_Position; float2 ndc:TEXCOORD0; };
Ray rayVS(uint i:SV_VertexID) {
    Ray v;
    v.ndc=float2(i==1?3:-1,i==2?3:-1);
    v.clip=float4(v.ndc,0,1);
    return v;
}
float4 rayPS(Ray v,out float reversedZ:SV_Depth):SV_Target {
    // The inverse clip transform maps a point at axial eye distance t
    // into the original clip frame as origin + t * direction.
    float4 dir=mul(float4(v.ndc,0,1),eye);
    float4 origin=mul(float4(0,0,.08,0),eye);
    if(dir.w<=.01) discard;
    float2 base=.5+float2(.5,-.5)*dir.xy/dir.w;
    float2 shift=float2(.5,-.5)*(origin.xy-origin.w*dir.xy/dir.w);
    if(any(abs(base-.5)>.5+abs(shift)/minDistance)) discard;
    uint w,h; depth.GetDimensions(w,h);
    float2 uv=base;
    float d=0;
    [unroll] for(int k=0;k<3;k++) {
        uint2 pixel=min(uint2(saturate(uv)*float2(w,h)),uint2(w-1,h-1));
        d=depth.Load(int3(pixel,0))*metres;
        if(!(d>=minDistance && d<=metres*1.001)) discard;
        uv=base+shift/d;
    }
    if(any(abs(uv-.5)>.5)) discard;
    float checkZ=depth.Load(int3(min(uint2(uv*float2(w,h)),uint2(w-1,h-1)),0))*metres;
    if(!(abs(checkZ-d)<.1*d)) discard;
    reversedZ=.08*dir.w/(d-origin.w);
    float3 rgb=color.SampleLevel(linearSampler,uv,0).rgb;
    float3 l=lerp(rgb/12.92,pow((rgb+.055)/1.055,2.4),step(.04045,rgb));
    return float4(l*gain*smoothstep(minDistance,minDistance+.4,d),1);
}
)";
ComPtr<ID3DBlob> compile(const char* name,const char* profile) {
    ComPtr<ID3DBlob> shader,errors;
    if(FAILED(D3DCompile(code,sizeof(code)-1,"Surround",nullptr,nullptr,name,profile,
        D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&shader,&errors)))
        throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"Surround shader failed");
    return shader;
}
struct Source {
    ComPtr<ID3D11Texture2D> texture;
    D3D11_TEXTURE2D_DESC desc{};
    D3D11_SHADER_RESOURCE_VIEW_DESC view{};
    uint64_t pixels() const { return uint64_t(desc.Width)*desc.Height; }

    bool inspect(ID3D11ShaderResourceView* src,bool depth) {
        ComPtr<ID3D11Resource> resource;
        src->GetResource(&resource);
        if(FAILED(resource.As(&texture))) return false;
        texture->GetDesc(&desc);
        src->GetDesc(&view);
        if(desc.SampleDesc.Count!=1 || desc.ArraySize!=1 || desc.MipLevels!=1 ||
           view.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || pixels()>budget) return false;
        // Keep the budget tied to a pair of four-byte texels per pixel.
        if(depth) return view.Format==DXGI_FORMAT_R32_FLOAT;
        return view.Format==DXGI_FORMAT_R8G8B8A8_UNORM || view.Format==DXGI_FORMAT_B8G8R8A8_UNORM;
    }
    ComPtr<ID3D11ShaderResourceView> snapshot(ID3D11Device* dev,ID3D11DeviceContext* c) const {
        auto d=desc;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags=d.CPUAccessFlags=0;
        d.Usage=D3D11_USAGE_DEFAULT;
        ComPtr<ID3D11Texture2D> copy;
        check(dev->CreateTexture2D(&d,nullptr,&copy),"Surround texture");
        c->CopyResource(copy.Get(),texture.Get());
        ComPtr<ID3D11ShaderResourceView> result;
        check(dev->CreateShaderResourceView(copy.Get(),&view,&result),"Surround texture view");
        return result;
    }
};
}
void Surround::init(ID3D11Device* dev) {
    device_=dev;
    auto v=compile("vs","vs_5_0"), g=compile("gs","gs_5_0"), p=compile("ps","ps_5_0");
    check(dev->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs_),"Surround vertex shader");
    check(dev->CreateGeometryShader(g->GetBufferPointer(),g->GetBufferSize(),nullptr,&gs_),"Surround geometry shader");
    check(dev->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps_),"Surround color shader");
    auto rv=compile("rayVS","vs_5_0"),rp=compile("rayPS","ps_5_0");
    check(dev->CreateVertexShader(rv->GetBufferPointer(),rv->GetBufferSize(),nullptr,&rayVS_),"History ray vertex shader");
    check(dev->CreatePixelShader(rp->GetBufferPointer(),rp->GetBufferSize(),nullptr,&rayPS_),"History ray color shader");
    std::vector<UINT> ids;
    ids.reserve(indexCount);
    for(unsigned y=0;y<rows;++y) for(unsigned x=0;x<columns;++x) {
        auto i=y*(columns+1)+x, j=i+columns+1;
        ids.insert(ids.end(),{i,i+1,j,j,i+1,j+1});
    }
    D3D11_BUFFER_DESC b{};
    b.ByteWidth=indexCount*4; b.BindFlags=D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA data{ids.data()};
    check(dev->CreateBuffer(&b,&data,&indices_),"Surround mesh");
    b.ByteWidth=sizeof(Params); b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    check(dev->CreateBuffer(&b,nullptr,&constants_),"Surround transform");
    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode=D3D11_FILL_SOLID; rs.CullMode=D3D11_CULL_NONE; rs.DepthClipEnable=TRUE;
    check(dev->CreateRasterizerState(&rs,&raster_),"Surround raster state");
    D3D11_DEPTH_STENCIL_DESC z{};
    z.DepthEnable=TRUE; z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL; z.DepthFunc=D3D11_COMPARISON_GREATER_EQUAL;
    check(dev->CreateDepthStencilState(&z,&depthState_),"Surround depth state");
    D3D11_SAMPLER_DESC sm{};
    sm.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sm.AddressU=sm.AddressV=sm.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sm.ComparisonFunc=D3D11_COMPARISON_NEVER; sm.MaxAnisotropy=1;
    check(dev->CreateSamplerState(&sm,&sampler_),"Surround sampler");
}
void Surround::remember(ID3D11DeviceContext* c,const Sample& current,uint64_t now) {
    auto& f=current.info;
    CameraDelta change;
    if (!current.world || !current.depth || !f.lens.valid() || !std::isfinite(f.zFar) || f.zFar<=0 ||
        !f.sequence || !relativeCamera(f.camera,f.camera,change)) { reset(); return; }
    history_.erase(std::remove_if(history_.begin(),history_.end(),[&](const View& v) {
        return now-v.time>=lifetime || !relativeCamera(v.frame.camera,f.camera,change) || offset(change)>25.f;
    }),history_.end());
    if (lastSequence_==f.sequence) return;
    lastSequence_=f.sequence;
    auto replace=history_.end();
    for(auto it=history_.begin();it!=history_.end();++it) {
        const float dot=facing(it->frame.camera,f.camera);
        if (dot>.819152f) {
            if(dot<.99f || now-it->time<1000) return;
            replace=it;
            break;
        }
    }
    View v{};
    v.frame=f; v.time=now;
    // Preflight both actual surfaces. Either can differ from the window size.
    // Drop old snapshots before allocating either half of the new pair.
    Source world,depth;
    if(!world.inspect(current.world.Get(),false) || !depth.inspect(current.depth.Get(),true)) return;
    v.pixels=std::max(world.pixels(),depth.pixels());
    if(replace!=history_.end()) history_.erase(replace);
    uint64_t size=v.pixels;
    for(auto& prev:history_) size+=prev.pixels;
    while(!history_.empty() && (size>budget || history_.size()>=8)) {
        size-=history_.front().pixels;
        history_.erase(history_.begin());
    }
    v.world=world.snapshot(device_.Get(),c);
    v.depth=depth.snapshot(device_.Get(),c);
    history_.push_back(std::move(v));
}
bool Surround::draw(ID3D11DeviceContext* c,ID3D11RenderTargetView* target,unsigned w,unsigned h,
                    const Eye& eye,const Sample& current,uint64_t now) {
    constexpr float black[]{.002f,.003f,.005f,1.f};
    c->ClearRenderTargetView(target,black);
    if(history_.empty()) return false;
    DepthTarget* cache=nullptr;
    for(auto& entry:depths_) {
        if(entry.view && entry.width==w && entry.height==h) { cache=&entry; break; }
    }
    if(!cache) {
        cache=&depths_[nextDepth_];
        nextDepth_=1-nextDepth_;
        *cache={};
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w; d.Height=h; d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_D32_FLOAT; d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        ComPtr<ID3D11Texture2D> z;
        check(device_->CreateTexture2D(&d,nullptr,&z),"Surround depth");
        check(device_->CreateDepthStencilView(z.Get(),nullptr,&cache->view),"Surround depth view");
        cache->width=w; cache->height=h;
    }
    c->ClearDepthStencilView(cache->view.Get(),D3D11_CLEAR_DEPTH,0,0);
    D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
    c->RSSetViewports(1,&viewport);
    c->RSSetState(raster_.Get());
    c->OMSetDepthStencilState(depthState_.Get(),0);
    c->OMSetBlendState(nullptr,nullptr,~0u);
    c->OMSetRenderTargets(1,&target,cache->view.Get());
    c->IASetInputLayout(nullptr);
    c->IASetIndexBuffer(indices_.Get(),DXGI_FORMAT_R32_UINT,0);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetConstantBuffers(0,1,constants_.GetAddressOf());
    c->GSSetConstantBuffers(0,1,constants_.GetAddressOf());
    c->PSSetConstantBuffers(0,1,constants_.GetAddressOf());
    c->PSSetSamplers(0,1,sampler_.GetAddressOf());
    bool drew=false;
    for(auto& v:history_) {
        auto& f=v.frame;
        const auto age=now-v.time;
        if(age>=lifetime || facing(f.camera,current.info.camera)>.9961947f) continue;
        CameraDelta change;
        if(!relativeCamera(f.camera,current.info.camera,change) || offset(change)>25.f) continue;
        Params params{};
        if(!eyeClipMatrix({f.lens,1.f,0.f,.08f},eye,params.matrix,&change)) continue;
        params.metres=f.zFar;
        params.minDistance=std::max(4.f,offset(change)+1.f);
        params.gain=.85f*std::min(1.f,float(lifetime-age)/2000.f);
        const auto& p=eye.position;
        const float travel=offset(change)+std::hypot(p[0],p[1],p[2]);
        const bool rays=travel<.3f;
        if(rays) {
            using namespace DirectX;
            XMFLOAT4X4 inv;
            std::memcpy(&inv,params.matrix,sizeof(inv));
            XMStoreFloat4x4(&inv,XMMatrixInverse(nullptr,XMLoadFloat4x4(&inv)));
            std::memcpy(params.matrix,&inv,sizeof(inv));
            params.minDistance=2.05f+1.95f*std::clamp((travel-.1f)*5.f,0.f,1.f);
            // Reject views entirely behind this eye before shading any pixels.
            if(inv._44+std::abs(inv._14)+std::abs(inv._24)<=.01f) continue;
        }
        c->UpdateSubresource(constants_.Get(),0,nullptr,&params,0,0);
        c->PSSetShaderResources(1,1,v.world.GetAddressOf());
        if(rays) {
            c->VSSetShader(rayVS_.Get(),nullptr,0); c->GSSetShader(nullptr,nullptr,0);
            c->PSSetShader(rayPS_.Get(),nullptr,0);
            c->PSSetShaderResources(0,1,v.depth.GetAddressOf());
            c->Draw(3,0);
        } else {
            c->VSSetShader(vs_.Get(),nullptr,0); c->GSSetShader(gs_.Get(),nullptr,0);
            c->PSSetShader(ps_.Get(),nullptr,0);
            c->VSSetShaderResources(0,1,v.depth.GetAddressOf());
            c->DrawIndexed(indexCount,0,0);
        }
        drew=true;
    }
    ID3D11ShaderResourceView* none=nullptr;
    c->VSSetShaderResources(0,1,&none);
    c->PSSetShaderResources(0,1,&none);
    c->PSSetShaderResources(1,1,&none);
    c->GSSetShader(nullptr,nullptr,0);
    c->OMSetRenderTargets(0,nullptr,nullptr);
    c->IASetIndexBuffer(nullptr,DXGI_FORMAT_R32_UINT,0);
    c->OMSetDepthStencilState(nullptr,0);
    return drew;
}
} // namespace vr
