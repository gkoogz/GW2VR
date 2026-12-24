#include "EyeWarp.h"
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>

namespace vr {
namespace {
constexpr char shader[]=R"hlsl(
cbuffer Warp:register(b0) {
    float4 across,up,back; // new eye axes in the old eye, w: new position
    float4 fresh,drawn;    // left, right, down, up tangents
    float4 size;           // output, source
    float4 limits;         // longest path, edge fade, tile radius, scale
    float4 clear;          // 1 with `solid`
};
Texture2D<float4> picture:register(t0);
Texture2D<float> depth:register(t1);
Texture2D<float> nearest:register(t2);
Texture2D<float> solid:register(t3);
SamplerState smooth:register(s0);

float4 screen(uint i:SV_VertexID):SV_Position {
    float2 uv=float2((i<<1)&2,i&2);
    return float4(uv.x*2-1,1-uv.y*2,0,1);
}
float keep(float4 pos:SV_Position):SV_Target {return depth.Load(int3(pos.xy,0));}
// Largest value of a tile. Larger is nearer.
float summary(float4 pos:SV_Position):SV_Target {
    int2 first=int2(pos.xy)*16,last=int2(size.zw)-1;
    float most=0;
    [loop] for(int y=0;y<16;++y)
        [loop] for(int x=0;x<16;++x)
            most=max(most,depth.Load(int3(min(first+int2(x,y),last),0)));
    return most;
}
// Largest value within the distance a near thing can move on screen.
float spread(float4 pos:SV_Position):SV_Target {
    int2 tiles;
    nearest.GetDimensions(tiles.x,tiles.y);
    int r=int(limits.z);
    float most=0;
    [loop] for(int y=-r;y<=r;++y)
        [loop] for(int x=-r;x<=r;++x) {
            int2 p=int2(pos.xy)+int2(x,y);
            if(all(p>=0) && all(p<tiles)) most=max(most,nearest.Load(int3(p,0)));
        }
    return most;
}

// A sight line d + w*t of the new eye, seen by the old one. w is the inverse
// distance along the new eye's axis.
static float3 origin,direction;
float2 project(float w,out float ahead) {
    float3 at=direction+w*origin;
    ahead=-at.z;
    float2 slope=at.xy/max(ahead,1e-4);
    return float2((slope.x-drawn.x)/(drawn.y-drawn.x),(drawn.w-slope.y)/(drawn.w-drawn.z))*size.zw;
}
// The inverse distance the old image holds where w lands. Equal to w on a
// surface, smaller while the line is still in front of it.
float surface(float w,out float2 at) {
    float ahead;
    at=project(w,ahead);
    int2 p=clamp(int2(floor(at)),0,int2(size.zw)-1);
    return depth.Load(int3(p,0))*limits.w*max(ahead,0);
}
// Catmull-Rom through five bilinear reads. Keeps the picture equally sharp
// at every fraction of a pixel, so a slow head turn does not make it breathe.
float3 crisp(float2 at) {
    float2 centre=floor(at-.5)+.5,f=at-centre;
    [branch] if(all(abs(f-round(f))<.03))
        return picture.Load(int3(clamp(int2(floor(centre+round(f))),0,int2(size.zw)-1),0)).rgb;
    float2 w0=f*(-.5+f*(1-.5*f)),w1=1+f*f*(1.5*f-2.5),w2=f*(.5+f*(2-1.5*f)),w3=f*f*(.5*f-.5);
    float2 w12=w1+w2;
    float2 a=(centre-1)/size.zw,b=(centre+w2/w12)/size.zw,c=(centre+2)/size.zw;
    float4 sum=float4(picture.SampleLevel(smooth,b,0).rgb,1)*(w12.x*w12.y);
    sum+=float4(picture.SampleLevel(smooth,float2(b.x,a.y),0).rgb,1)*(w12.x*w0.y);
    sum+=float4(picture.SampleLevel(smooth,float2(a.x,b.y),0).rgb,1)*(w0.x*w12.y);
    sum+=float4(picture.SampleLevel(smooth,float2(c.x,b.y),0).rgb,1)*(w3.x*w12.y);
    sum+=float4(picture.SampleLevel(smooth,float2(b.x,c.y),0).rgb,1)*(w12.x*w3.y);
    return saturate(sum.rgb/sum.a);
}
float4 warp(float4 pos:SV_Position,out float reached:SV_Target1):SV_Target0 {
    reached=-1;
    float2 uv=pos.xy/size.xy;
    float3 ray=float3(lerp(fresh.x,fresh.y,uv.x),lerp(fresh.w,fresh.z,uv.y),-1);
    direction=ray.x*across.xyz+ray.y*up.xyz+ray.z*back.xyz;
    origin=float3(across.w,up.w,back.w);
    float ahead;
    float2 far=project(0,ahead);
    if(ahead<=.05) return float4(0,0,0,1);
    int2 cell=clamp(int2(far/16),0,int2((size.zw+15)/16)-1);
    float most=nearest.Load(int3(cell,0))*limits.w*1.05*max(1,ahead);
    float unused;
    float path=length(project(most,unused)-far);
    float2 at=far;
    bool found=false;
    [branch] if(path<.3) {
        reached=surface(surface(0,at),at);
        found=true;
    } else {
        // From the nearest possible surface outwards, a pixel at a time.
        int steps=int(clamp(ceil(path),2,limits.x));
        float before=most,emptiest=1e9;
        float2 filler=far;
        bool front=true;
        [loop] for(int i=1;i<=steps && !found;++i) {
            float w=most*(1-float(i)/steps);
            float2 p;
            float s=surface(w,p);
            if(s<emptiest) {emptiest=s;filler=p;}
            if(s<w) {front=true;before=w;continue;}
            // A surface that starts between two looks can lie this much
            // in front of the second one.
            float gap=most/steps;
            [branch] if(front) {
                // Crossed something on this step. Close in on it.
                float a=before,b=w;
                [loop] for(int k=0;k<4;++k) {
                    float m=.5*(a+b);
                    float2 q;
                    float v=surface(m,q);
                    if(v>=m) {b=m;s=v;p=q;}
                    else {a=m;if(v<emptiest) {emptiest=v;filler=q;}}
                }
                w=b;gap=a-b;
            }
            // A real surface is here. Otherwise the line passed behind a
            // near edge. The old eye could not see that place.
            if(s-w<=gap+.04*s+1e-5) {
                float2 q;
                float v=surface(s,q);
                at=abs(v-s)<=.04*s+1e-5?q:p;
                reached=s;
                found=true;
            }
            front=false;
        }
        if(!found) {at=clamp(floor(filler)+.5,.5,size.zw-.5);reached=emptiest;}
    }
    // Past the edge of the old picture there is nothing. Fade, so a fast
    // turn meets a soft border instead of a hard black one.
    float2 perPixel=float2(drawn.y-drawn.x,drawn.w-drawn.z)/size.zw;
    float2 out2=max(max(-at,at-size.zw),0)*perPixel;
    float share=1-smoothstep(0,limits.y,length(out2));
    if(share<=0) {reached=-1;return float4(0,0,0,1);}
    [branch] if(clear.x>0) {
        // What stands behind the water in this very pixel. Solve for where
        // the new sight line gets as far away from the old eye.
        int3 p=int3(clamp(int2(floor(at)),0,int2(size.zw)-1),0);
        float behind=solid.Load(p)*limits.w;
        if(behind<depth.Load(p)*limits.w)reached=max(0,-direction.z*behind/max(1+behind*origin.z,.01));
    }
    reached/=limits.w;
    return float4(crisp(clamp(at,.5,size.zw-.5))*share,1);
}
)hlsl";
Microsoft::WRL::ComPtr<ID3DBlob> compile(const char* entry,const char* profile) noexcept {
    Microsoft::WRL::ComPtr<ID3DBlob> code,errors;
    if(FAILED(D3DCompile(shader,sizeof(shader)-1,"EyeWarp",nullptr,nullptr,entry,profile,
                         D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors))) {
        if(errors)OutputDebugStringA(static_cast<const char*>(errors->GetBufferPointer()));
        return {};
    }
    return code;
}
void axes(const Eye& eye,float (&m)[3][3]) noexcept {
    const float x=eye.orientation[0],y=eye.orientation[1],z=eye.orientation[2],w=eye.orientation[3];
    const float rows[3][3]{{1-2*(y*y+z*z),2*(x*y+z*w),2*(x*z-y*w)},
                           {2*(x*y-z*w),1-2*(x*x+z*z),2*(y*z+x*w)},
                           {2*(x*z+y*w),2*(y*z-x*w),1-2*(x*x+y*y)}};
    std::copy_n(&rows[0][0],9,&m[0][0]);
}
bool usable(const Eye& e) noexcept {
    float n=0;
    for(float q:e.orientation)n+=q*q;
    for(float p:e.position)if(!std::isfinite(p))return false;
    return std::abs(n-1)<.01f && e.left<e.right && e.down<e.up && std::isfinite(e.right-e.left) && std::isfinite(e.up-e.down);
}
} // namespace

bool EyeWarp::constants(const Eye& fresh,unsigned w,unsigned h,const Eye& drawn,EyeExtent source,Constants& out) noexcept {
    if(!w || !h || !source.valid() || !usable(fresh) || !usable(drawn))return false;
    float n[3][3],o[3][3];
    axes(fresh,n);axes(drawn,o);
    float* rows[]{out.across,out.up,out.back};
    for(int i=0;i<3;++i)for(int k=0;k<3;++k)
        rows[i][k]=n[i][0]*o[k][0]+n[i][1]*o[k][1]+n[i][2]*o[k][2];
    float moved=0;
    for(int k=0;k<3;++k) {
        float v=0;
        for(int j=0;j<3;++j)v+=(fresh.position[j]-drawn.position[j])*o[k][j];
        rows[k][3]=v;
        moved+=v*v;
    }
    moved=std::sqrt(moved);
    // A jump is a new place, not a head movement. Never stretch across it.
    if(!(moved<1.5f))return false;
    const Eye* e[]{&fresh,&drawn};
    float* lens[]{out.fresh,out.drawn};
    for(int i=0;i<2;++i) {
        lens[i][0]=e[i]->left;lens[i][1]=e[i]->right;lens[i][2]=e[i]->down;lens[i][3]=e[i]->up;
    }
    out.size[0]=float(w);out.size[1]=float(h);out.size[2]=float(source.width);out.size[3]=float(source.height);
    // Tiles a thing 40 cm from the eye can cross.
    const float pixels=moved/.4f*std::max(source.width/(drawn.right-drawn.left),source.height/(drawn.up-drawn.down));
    out.limits[0]=32;out.limits[1]=.035f;
    out.limits[2]=std::clamp(std::ceil(pixels/tile),1.f,6.f);
    out.limits[3]=1/.08f;
    return true;
}

bool EyeWarp::init(ID3D11Device* device) noexcept {
    if(!device)return false;
    if(device_.Get()==device)return ready_;
    *this={};
    device_=device;
    const auto v=compile("screen","vs_5_0"),p=compile("warp","ps_5_0"),t=compile("summary","ps_5_0"),r=compile("spread","ps_5_0"),k=compile("keep","ps_5_0");
    if(!v || !p || !t || !r || !k)return false;
    D3D11_BUFFER_DESC cb{};cb.ByteWidth=sizeof(Constants);cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc=D3D11_COMPARISON_NEVER;sd.MaxAnisotropy=1;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;
    ready_=SUCCEEDED(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs_)) &&
        SUCCEEDED(device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&warp_)) &&
        SUCCEEDED(device->CreatePixelShader(t->GetBufferPointer(),t->GetBufferSize(),nullptr,&tiles_)) &&
        SUCCEEDED(device->CreatePixelShader(r->GetBufferPointer(),r->GetBufferSize(),nullptr,&spread_)) &&
        SUCCEEDED(device->CreatePixelShader(k->GetBufferPointer(),k->GetBufferSize(),nullptr,&keep_)) &&
        SUCCEEDED(device->CreateBuffer(&cb,nullptr,&params_)) && SUCCEEDED(device->CreateSamplerState(&sd,&linear_)) &&
        SUCCEEDED(device->CreateRasterizerState(&rd,&raster_));
    return ready_;
}

void EyeWarp::pass(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,ID3D11PixelShader* ps,
                   ID3D11RenderTargetView* second) noexcept {
    const D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
    ID3D11RenderTargetView* targets[]{rt,second};
    c->OMSetRenderTargets(second?2:1,targets,nullptr);
    c->OMSetBlendState(nullptr,nullptr,~0u);c->OMSetDepthStencilState(nullptr,0);
    c->RSSetViewports(1,&vp);c->RSSetState(raster_.Get());
    c->IASetInputLayout(nullptr);c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(vs_.Get(),nullptr,0);c->GSSetShader(nullptr,nullptr,0);
    c->HSSetShader(nullptr,nullptr,0);c->DSSetShader(nullptr,nullptr,0);
    c->PSSetShader(ps,nullptr,0);c->PSSetConstantBuffers(0,1,params_.GetAddressOf());
    c->Draw(3,0);
    ID3D11ShaderResourceView* empty[4]{};
    c->PSSetShaderResources(0,4,empty);
    c->OMSetRenderTargets(0,nullptr,nullptr);
    c->RSSetState(nullptr);
}

bool EyeWarp::summarize(ID3D11DeviceContext* c,ID3D11ShaderResourceView* depth,EyeExtent size,ID3D11RenderTargetView* nearest) noexcept {
    if(!ready_ || !c || !depth || !nearest || !size.valid())return false;
    Constants data{};
    data.size[2]=float(size.width);data.size[3]=float(size.height);
    c->UpdateSubresource(params_.Get(),0,nullptr,&data,0,0);
    c->OMSetRenderTargets(0,nullptr,nullptr);
    c->PSSetShaderResources(1,1,&depth);
    const auto n=tiles(size);
    pass(c,nearest,n.width,n.height,tiles_.Get());
    return true;
}

bool EyeWarp::store(ID3D11DeviceContext* c,ID3D11ShaderResourceView* depth,EyeExtent size,
                    ID3D11RenderTargetView* copy,ID3D11RenderTargetView* nearest) noexcept {
    return copy && summarize(c,depth,size,nearest) && this->copy(c,depth,size,copy);
}

bool EyeWarp::copy(ID3D11DeviceContext* c,ID3D11ShaderResourceView* depth,EyeExtent size,ID3D11RenderTargetView* to) noexcept {
    if(!ready_ || !c || !depth || !to || !size.valid())return false;
    c->OMSetRenderTargets(0,nullptr,nullptr);
    c->PSSetShaderResources(1,1,&depth);
    pass(c,to,size.width,size.height,keep_.Get());
    return true;
}

bool EyeWarp::draw(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& fresh,const Picture& p,
                   ID3D11RenderTargetView* reached) noexcept {
    Constants data{};
    if(!ready_ || !c || !rt || !p.color || !p.depth || !p.nearest || !constants(fresh,w,h,p.eye,p.size,data))return false;
    data.clear[0]=reached && p.solid;
    const auto n=tiles(p.size);
    if(!reachView_ || reachSize_!=n) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=n.width;d.Height=n.height;d.Format=DXGI_FORMAT_R32_FLOAT;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        Ptr<ID3D11Texture2D> image;
        reach_.Reset();reachView_.Reset();
        if(FAILED(device_->CreateTexture2D(&d,nullptr,&image)) ||
           FAILED(device_->CreateRenderTargetView(image.Get(),nullptr,&reach_)) ||
           FAILED(device_->CreateShaderResourceView(image.Get(),nullptr,&reachView_)))return false;
        reachSize_=n;
    }
    c->UpdateSubresource(params_.Get(),0,nullptr,&data,0,0);
    c->PSSetShaderResources(2,1,&p.nearest);
    pass(c,reach_.Get(),n.width,n.height,spread_.Get());
    ID3D11ShaderResourceView* input[]{p.color,p.depth,reachView_.Get(),data.clear[0]?p.solid:nullptr};
    c->PSSetShaderResources(0,4,input);
    c->PSSetSamplers(0,1,linear_.GetAddressOf());
    pass(c,rt,w,h,warp_.Get(),reached);
    return true;
}
} // namespace vr
