#include "PanePainter.h"
#include <d3dcompiler.h>

// Package B.
namespace vr::pane {
struct PanePainter::Constants{
    float view[16];
    float sheet[4];  // du to longitude or metres, du to latitude, 1/curve, curve
    float tilt[4];   // sine, cosine, distance of the sheet
    float box[4];    // middle and half size, du
    float form[4];   // radius, line, soft, shape
    float colour[4]; // linear light
    float uv[4];
    float more[4];   // -, -, kind of image, extra border for soft edges
    UINT grid[4];
};
namespace {
constexpr float cell=2.5f; // du. The curve is then right to a tenth of a pixel
constexpr char shader[]=R"hlsl(
cbuffer C:register(b0) {
    row_major float4x4 view;
    float4 sheet,tilt,box,form,colour,uv,more;
    uint4 grid;
};
Texture2D<float4> image:register(t0);
SamplerState smooth:register(s0);
struct V{float4 p:SV_Position;float2 at:TEXCOORD0;};
V vertex(uint id:SV_VertexID) {
    static const float2 corners[6]={float2(0,0),float2(1,0),float2(0,1),float2(0,1),float2(1,0),float2(1,1)};
    uint n=id/6;
    float2 part=(float2(n%grid.x,n/grid.x)+corners[id%6])/float2(grid.xy);
    V o;
    o.at=box.xy+(2*part-1)*(box.zw+more.w);
    // Keep in step with HudPlacement::point.
    float3 p=float3(o.at*sheet.xy,1);
    if(sheet.w>0) {
        float r=1/cosh(p.y);
        p=float3(sin(p.x)*r,tanh(p.y),cos(p.x)*r-1)*sheet.z;
        p.z+=1;
    }
    p=tilt.z*float3(p.x,p.y*tilt.y-p.z*tilt.x,p.z*tilt.y+p.y*tilt.x);
    o.p=mul(float4(p.xy,1,p.z),view);
    return o;
}
float3 decode(float3 c) {return lerp(c/12.92,pow(max(0,(c+.055)/1.055),2.4),step(.04045,c));}
float4 pixel(V i):SV_Target {
    float2 p=i.at-box.xy,size=box.zw;
    // One eye pixel in du. From the position itself, so no edge inside a
    // shape can disturb it.
    float soft=max(.5*(length(float2(ddx(i.at.x),ddy(i.at.x)))+length(float2(ddx(i.at.y),ddy(i.at.y)))),1.e-5);
    float2 t=clamp(p/size,-1,1)*float2(.5,-.5)+.5;
    float4 c=image.Sample(smooth,lerp(uv.xy,uv.zw,t));
    float d,thick=.5*form.y;
    if(form.w<.5) {
        float2 q=abs(p)-size+form.x;
        d=length(max(q,0))+min(max(q.x,q.y),0)-form.x;
        if(form.y>0)d=abs(d+thick)-thick;
    } else if(form.w<1.5) {
        float2 q=abs(p);
        float reach=size.x-thick;
        d=length(q-reach*saturate((q.x+q.y)/(2*reach)))-thick;
    } else if(form.w<2.5) {
        float reach=size.x-thick;
        d=p.x>0 && p.y<0 ? abs(length(p)-reach) : min(length(p-float2(reach,0)),length(p-float2(0,-reach)));
        d-=thick;
    } else if(form.w<3.5) {
        d=abs(length(p)-size.x+thick)-thick;
        if(form.x>0)d=max(d,form.x-abs(p.y));
    } else {
        // One premultiplied, antialiased disc. Two circular arcs, iris,
        // highlight and (when closed) a slashed red eye. No icon texture.
        float2 q=p/size.x;
        float r=length(q),aa=size.x/soft;
        float almond=length(float2(q.x,abs(q.y)+.4))-.78;
        float lid=saturate(.5+(.051-abs(almond))*aa);
        float iris=saturate(.5+(.066-abs(r-.165))*aa);
        float shine=saturate(.5+(.056-length(q-float2(-.084,.083)))*aa);
        float rim=saturate(.5+(.025-abs(r-.93))*aa);
        float3 fg=colour.rgb;
        float3 bg=lerp(float3(.008,.012,.021),float3(.034,.048,.061),form.x);
        float3 ink=lerp(bg,fg,max(max(lid,iris),max(shine,.60*rim)));
        if(form.w>4.5) {
            float2 slash=float2(1,-1)*.70710678;
            float cut=length(q-slash*clamp(dot(q,slash),-.745,.745));
            ink=lerp(ink,bg,saturate(.5+(.14-cut)*aa));
            ink=lerp(ink,fg,saturate(.5+(.071-cut)*aa));
        }
        return float4(ink,1)*saturate(.5+(1-r)*aa);
    }
    float cover=saturate(.5-d/soft);
    if(form.z>0) {
        // Flat at both ends, so no edge can be made out.
        float t=saturate(d/form.z);
        cover=1-t*t*t*(t*(6*t-15)+10);
    }
    float4 ink=float4(colour.rgb,1);
    [branch] if(form.z>0 && more.z>2.5) {
        // The shape of the letters, blurred.
        float a=0;
        [unroll] for(uint n=0;n<16;++n) {
            float2 way;
            sincos(n*2.399963,way.y,way.x);
            float2 s=clamp((p+way*form.z*sqrt((n+.5)/16))/size,-1,1)*float2(.5,-.5)+.5;
            float4 tap=image.SampleBias(smooth,lerp(uv.xy,uv.zw,s),2);
            a+=(more.z>4.5?tap.r:tap.a)/16;
        }
        return ink*(colour.a*(1-exp(-4.5*a)));
    }
    if(more.z>4.5)ink*=c.r;                                  // coverage only
    else if(more.z>3.5)ink=float4(ink.rgb*c.rgb,c.a);        // premultiplied in linear light
    else if(more.z>2.5)                                      // premultiplied in display RGB
        ink=float4(ink.rgb*decode(saturate(c.rgb/max(c.a,1.e-4))),1)*c.a;
    else if(more.z>.5)ink.rgb*=more.z>1.5?decode(c.rgb):c.rgb;
    // The alpha of a glow is how dark it looks, so that it also fades evenly
    // for the eye. In linear light the end would come too suddenly.
    if(form.z>0)return ink*(1-pow(saturate(1-colour.a*cover),2.2));
    return ink*(colour.a*cover);
}
)hlsl";
Microsoft::WRL::ComPtr<ID3DBlob> compile(const char* entry,const char* profile) {
    Microsoft::WRL::ComPtr<ID3DBlob> code,errors;
    if(FAILED(D3DCompile(shader,sizeof(shader)-1,"PanePainter",nullptr,nullptr,entry,profile,
                         D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors))) {
        if(errors)OutputDebugStringA(static_cast<const char*>(errors->GetBufferPointer()));
        return {};
    }
    return code;
}
float linear(float c) noexcept {return c<=.04045f?c/12.92f:std::pow((c+.055f)/1.055f,2.4f);}
float kind(const Quad& q) noexcept {
    if(!q.image)return 0;
    D3D11_SHADER_RESOURCE_VIEW_DESC d{};
    q.image->GetDesc(&d);
    if(d.Format==DXGI_FORMAT_R8_UNORM)return 5;
    const bool light=d.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || d.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
        d.Format==DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
    return (q.mask?3.f:1.f)+(q.mask?light:!light);
}
} // namespace

bool PanePainter::init(ID3D11Device* device) noexcept {
    if(!device)return false;
    if(device_.Get()==device)return ready_;
    *this={};
    device_=device;
    const auto v=compile("vertex","vs_5_0"),p=compile("pixel","ps_5_0");
    if(!v || !p)return false;
    static_assert(sizeof(Constants)%16==0);
    D3D11_BUFFER_DESC b{};b.ByteWidth=sizeof(Constants);b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SAMPLER_DESC s{};
    s.Filter=D3D11_FILTER_ANISOTROPIC;s.MaxAnisotropy=8;s.MipLODBias=-.25f;s.MaxLOD=D3D11_FLOAT32_MAX;
    s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;s.ComparisonFunc=D3D11_COMPARISON_NEVER;
    D3D11_BLEND_DESC m{};auto& r=m.RenderTarget[0];
    r.BlendEnable=TRUE;r.SrcBlend=r.SrcBlendAlpha=D3D11_BLEND_ONE;
    r.DestBlend=r.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
    r.BlendOp=r.BlendOpAlpha=D3D11_BLEND_OP_ADD;r.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    const D3D11_DEPTH_STENCIL_DESC z{};
    D3D11_RASTERIZER_DESC a{};a.FillMode=D3D11_FILL_SOLID;a.CullMode=D3D11_CULL_NONE;a.DepthClipEnable=TRUE;
    ready_=SUCCEEDED(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs_)) &&
        SUCCEEDED(device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps_)) &&
        SUCCEEDED(device->CreateBuffer(&b,nullptr,&constants_)) && SUCCEEDED(device->CreateSamplerState(&s,&sampler_)) &&
        SUCCEEDED(device->CreateBlendState(&m,&blend_)) && SUCCEEDED(device->CreateDepthStencilState(&z,&depth_)) &&
        SUCCEEDED(device->CreateRasterizerState(&a,&raster_));
    return ready_;
}
void PanePainter::begin(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& eye,float worldScale) noexcept {
    ctx_=nullptr;
    if(!ready_ || !c || !rt || !w || !h || !(eye.right>eye.left && eye.up>eye.down) || !(worldScale>0))return;
    ctx_=c;eye_=eye;scale_=worldScale;
    pixel_=(eye.right-eye.left)/w/HudPlacement::rad;
    const D3D11_VIEWPORT view{0,0,float(w),float(h),0,1};
    c->RSSetViewports(1,&view);c->RSSetState(raster_.Get());
    c->OMSetRenderTargets(1,&rt,nullptr);
    c->OMSetBlendState(blend_.Get(),nullptr,~0u);c->OMSetDepthStencilState(depth_.Get(),0);
    c->IASetInputLayout(nullptr);c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->GSSetShader(nullptr,nullptr,0);c->HSSetShader(nullptr,nullptr,0);c->DSSetShader(nullptr,nullptr,0);
    c->VSSetShader(vs_.Get(),nullptr,0);c->VSSetConstantBuffers(0,1,constants_.GetAddressOf());
    c->PSSetShader(ps_.Get(),nullptr,0);c->PSSetConstantBuffers(0,1,constants_.GetAddressOf());
    c->PSSetSamplers(0,1,sampler_.GetAddressOf());
}
void PanePainter::draw(const Quad& q) noexcept {
    if(!ctx_ || !q.pane || !q.pane->valid() || !(q.halfWidth>0 && q.halfHeight>0 && q.colour[3]>.001f))return;
    const auto& pane=*q.pane;
    const auto& s=pane.shape;
    Constants data{};
    Eye eye;
    float scale;
    pane.eye(eye_,scale_,eye,scale);
    if(!s.matrix(eye,scale,data.view))return;
    const bool curved=s.curve>0;
    const float sheet[]{2*(curved?s.angleX:s.halfWidth)/pane.width(),2*(curved?s.angleY:s.halfHeight)/pane.height(),
                        curved?1/s.curve:0.f,s.curve};
    std::copy_n(sheet,4,data.sheet);
    data.tilt[0]=s.sine;data.tilt[1]=s.cosine;data.tilt[2]=HudPlacement::distance;
    data.box[0]=q.x;data.box[1]=q.y;data.box[2]=q.halfWidth;data.box[3]=q.halfHeight;
    data.form[0]=q.shape==Shape::Box?std::min({q.radius,q.halfWidth,q.halfHeight}):q.radius;
    data.form[1]=q.line;data.form[2]=q.soft;data.form[3]=float(q.shape);
    for(int i=0;i<3;++i)data.colour[i]=linear(q.colour[i]);
    data.colour[3]=std::min(q.colour[3],1.f);
    std::copy_n(q.uv,4,data.uv);
    const float border=std::max(q.soft,2*pixel_);
    data.more[2]=kind(q);data.more[3]=border;
    const auto cells=[&](float half) {return curved?UINT(std::clamp(std::ceil(2*(half+border)/cell),1.f,96.f)):1u;};
    data.grid[0]=cells(q.halfWidth);data.grid[1]=cells(q.halfHeight);
    ctx_->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
    ctx_->PSSetShaderResources(0,1,&q.image);
    ctx_->Draw(6*data.grid[0]*data.grid[1],0);
}
void PanePainter::eyeButton(const Pane& at,bool open,bool hover,bool pressed) noexcept {
    const float r=at.width()*.5f;
    Quad q{&at,0,0,r,r,pressed?1.f:hover?.72f:0.f,0,
           {1.f,open?(hover?.93f:.85f):(hover?.44f:.29f),open?.57f:.28f,1.f}};
    q.shape=open?Shape::Eye:Shape::EyeOff;
    draw(q);
}
void PanePainter::ring(const Sight& sight,float range,float red,float opacity) noexcept {
    const auto spot=Pane::spot(sight,range);
    const float r=std::max(.33f,3.2f*pixel_),line=std::max(.075f,1.1f*pixel_),dark=std::max(.05f,.8f*pixel_);
    red=std::clamp(red,0.f,1.f);
    const auto part=[&](float radius,float width,float cr,float cg,float cb) {
        Quad q{&spot,0,0,radius,radius,0,width,{cr,cg,cb,opacity}};
        q.shape=Shape::Ring;
        if(radius>.5f*r)q.radius=.36f*r*std::clamp(2*red-1,0.f,1.f);
        draw(q);
    };
    // The gold and red of GoldRay.hlsli, as display values.
    part(r+dark,line+2*dark,.20f,.10f,.01f);
    part(r,line,1,.81f-.31f*red,.36f+.04f*red);
    part(.32f*r,.32f*r,1,.95f-.25f*red,.73f-.04f*red);
}
void PanePainter::end() noexcept {
    if(!ctx_)return;
    // Leave nothing bound that the next pass could trip over.
    ID3D11ShaderResourceView* empty=nullptr;
    ctx_->PSSetShaderResources(0,1,&empty);
    ctx_->OMSetRenderTargets(0,nullptr,nullptr);
    ctx_->OMSetBlendState(nullptr,nullptr,~0u);ctx_->RSSetState(nullptr);
    ctx_=nullptr;
}
} // namespace vr::pane
