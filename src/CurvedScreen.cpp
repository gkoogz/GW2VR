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
    float stack[4];  // texture count, source height, aspect, top scale
    float sheet[4];  // lift, forward, distance, stereo eye row
    float sizes[4];  // ratios of the four surfaces behind the controls
};
namespace {
constexpr unsigned columns=96,rows=48;
constexpr char shader[]=R"hlsl(
cbuffer Params:register(b0) {
    row_major float4x4 view;
    float4 flatSheet,arc,bounds,look,cursor,right,up,back,place,stack,sheet,sizes;
};
Texture2D<float4> image:register(t0);
Texture2DArray<float4> book:register(t1);
SamplerState smooth:register(s0);
struct Point {
    float4 p:SV_Position;float2 uv:TEXCOORD0;
    float4 lower:TEXCOORD1;float4 upper:TEXCOORD2;
};
float3 untilt(float3 v) {
    return float3(v.x,v.y*flatSheet.w+v.z*flatSheet.z,v.z*flatSheet.w-v.y*flatSheet.z);
}
// Intersect a physical sightline with a scaled copy of HudPlacement.
// This is also the coordinate system for the colour outside the frame.
// The eye is in physical, seat-relative metres and +Z is forward here.
float2 sheetUV(float3 eye,float3 ray,float k) {
    float3 o=untilt(eye/k-float3(0,sheet.xy))/sheet.z;
    float3 d=untilt(ray);
    float2 xy;
    if(arc.z>0) {
        o.z+=arc.z-1;
        float b=dot(o,d);
        float t=sqrt(max(0,b*b+arc.z*arc.z-dot(o,o)))-b;
        float3 h=o+max(0,t)*d;
        float longitude=atan2(h.x,abs(h.z)<1.e-6?1.e-6:h.z);
        float y=clamp(h.y/arc.z,-.99999,.99999);
        xy=float2(longitude,.5*log((1+y)/(1-y)))/arc.xy;
    } else {
        float t=(1-o.z)/max(d.z,.0001);
        xy=(o.xy+d.xy*t)/flatSheet.xy;
    }
    xy.y/=1+arc.w*saturate(1-xy.x*xy.x);
    return .5+xy*float2(.5,-.5);
}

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
    o.lower=o.upper=o.uv.xyxy;
    if(stack.x>0) {
        float3 eye=place.xyz*float3(1,1,-1);
        float3 ray=normalize(p+float3(0,stack.w*sheet.xy)-eye);
        o.lower.xy=sheetUV(eye,ray,sizes.x);
        if(stack.x>=2)o.lower.zw=sheetUV(eye,ray,sizes.y);
        if(stack.x>=5) {
            o.upper.xy=sheetUV(eye,ray,sizes.z);
            o.upper.zw=sheetUV(eye,ray,sizes.w);
        }
    }
    return o;
}
float3 decode(float3 c) {
    return lerp(c/12.92,pow(max(0,(c+.055)/1.055),2.4),step(.04045,c));
}
float peak(float3 c) {return max(max(c.r,c.g),c.b);}
float3 snapshot(float2 uv,float i) {
    return book.Sample(smooth,float3(uv,i)).rgb;
}
// Above and below are *cumulative* snapshots. Keep opaque glyph cores
// opaque. Fit a premultiplied edge that reproduces the native pixel over
// the underlying colour, rather than drawing that colour a second time.
float4 change(float3 above,float3 below) {
    float delta=peak(abs(above-below));
    if(delta<.0009)return 0;
    float3 a=decode(above),b=decode(below);
    float coverage=max(smoothstep(0,.065,delta),peak(saturate((b-a)/max(b,.0001))));
    return float4(max(0,a-b*(1-coverage)),coverage);
}
float4 over(float4 bg,float4 fg) {return fg+bg*(1-fg.a);}
float3 correction(float2 uv) {
    // Compare before tone mapping on both sides of the character pass.
    // Never lift a full frame of colour correction along with the actor.
    // A postprocess delta from the centre camera carries the old
    // silhouette. Only the flat fallback can reuse that delta.
    if(stack.x==6)return 0;
    float3 raw=snapshot(uv,3);
    float mask=smoothstep(.0009,.046,peak(abs(raw-snapshot(uv,2))));
    return (snapshot(uv,4)-raw)*(1-mask);
}
// Resolve in a single draw. Each vertex carries four independent
// intersections behind the top sheet, so the outer edge and the opacity
// of the entire stack stay continuous during a fade.
float4 relief(Point v,float2 edges) {
    float2 a=v.lower.xy,b=v.lower.zw,c=v.upper.xy,d=v.upper.zw;
    float3 top=image.Sample(smooth,v.uv).rgb;
    if(stack.x>=5) {
        float3 sky=snapshot(a,0),beneath=snapshot(b,0);
        float3 mid=correction(b),nearby=correction(c);
        float3 hills=saturate(snapshot(b,1)+mid);
        // A sky may end halfway down the painting. Test the foreground
        // coverage at the *shifted* sky sample too. If the next bank
        // replaces that sample, the artist never exposed this texel.
        // Use the complete bank at its own intersection. This works at
        // filtered edges and on coloured mattes without a black key.
        float changed=max(peak(abs(sky-snapshot(a,1))),peak(abs(beneath-snapshot(b,1))));
        float support=1-smoothstep(.0009,.010,changed);
        float3 shift=decode(saturate(sky+correction(a)))-decode(saturate(beneath+mid));
        float4 wall=float4(saturate(decode(hills)+support*shift),1);
        wall=over(wall,change(saturate(snapshot(c,2)+nearby),saturate(snapshot(c,1)+nearby)));
        float3 actor=snapshot(d,sheet.w);
        wall=over(wall,change(actor,saturate(snapshot(d,2)+correction(d))));
        // Feather the scenery into its own extension. Keep pale letters,
        // controls and portrait frames clear even at the four corners.
        float2 rim=smoothstep(0,float2(.047,.081),edges);
        wall*=rim.x*rim.y;
        float4 ui=change(top,snapshot(v.uv,4));
        float ink=smoothstep(.09,.38,peak(top));
        // The native bottom strip is a black brush stroke behind small
        // commands. Dissolve its backing into the low light of the room.
        // Keep the actual button shapes and lettering at full contrast.
        float2 fringe=smoothstep(0,float2(.016,.055),edges);
        ink=max(ink,smoothstep(.055,.18,peak(fwidth(top))));
        return over(wall,ui*max(ink,fringe.x*fringe.y));
    }
    float4 paper=float4(decode(snapshot(a,0)),1);
    if(stack.x==2)paper=over(paper,change(snapshot(b,1),snapshot(b,0)));
    return over(paper,change(top,snapshot(v.uv,stack.x-1)));
}
float4 sheetPixel(Point v):SV_Target {
    float4 result;
    if(stack.x>0) {
        float2 edges=min(v.uv,1-v.uv);
        result=relief(v,edges);
        float2 rim=saturate(edges/max(fwidth(v.uv),1.e-5));
        result*=rim.x*rim.y;
    } else if(look.y>0) {
        float4 c=image.Sample(smooth,v.uv);
        // Windows were blended in display RGB. Fit the same result over
        // black and white for this linear target, as the game HUD does.
        float3 black=decode(c.rgb),white=decode(saturate(c.rgb+1-c.a));
        result=float4(black,saturate(1-dot(white-black,float3(.2126,.7152,.0722))));
    } else {
        // Soften the outer rim by about one eye pixel.
        float2 rim=saturate(min(v.uv,1-v.uv)/max(fwidth(v.uv),1.e-5));
        result=float4(decode(image.Sample(smooth,v.uv).rgb),1)*(rim.x*rim.y);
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
    if(stack.x>=5) {
        // Match the *local edge* of the painting, including seat height,
        // tilt, curve and bulge. Increase blur and decrease contrast into
        // the distance, meeting a common gradient behind the viewer. No
        // changes to the selected actor or the menus enter this palette.
        float3 mirror=float3(1,1,-1);
        float2 panel=sheetUV(place.xyz*mirror,ray*mirror,sizes.z);
        float2 outside=max(abs(panel-.5)-.5,0)*float2(stack.z,1);
        float reach=length(outside);
        float facing=untilt(ray*mirror).z;
        float blend=(1-smoothstep(.02,.90,reach))*smoothstep(-.08,.25,facing);
        // Pull the footprint slightly inwards as the cone grows. Sampling
        // the last texel all the way out draws long vertical streaks.
        float soft=.032+min(reach,1.)*.65+.074*smoothstep(0,.15,reach);
        float2 edgePad=min(.16,.32*soft)/float2(stack.z,1);
        float2 pointAt=clamp(panel,edgePad,1-edgePad);
        float level=log2(max(stack.y*soft,1.));
        float3 edge=book.SampleLevel(smooth,float3(pointAt,2),level).rgb;
        float2 side=clamp(.50+ray.xy*float2(.40,-.42),0,1);
        float3 band=book.SampleLevel(smooth,float3(side,2),log2(max(stack.y*.42,1.))).rgb;
        float3 mean=book.SampleLevel(smooth,float3(.5,.5,2),16).rgb;
        float3 ambient=lerp(mean,band,.50);
        float dim=(.30+.27*smoothstep(-.85,.55,facing))*(.82+.18*ray.y);
        float3 surround=ambient*dim;
        float light=.96-.44*smoothstep(0,.43,reach);
        float skirt=smoothstep(.88,.992,panel.y)*(1-smoothstep(.0,.35,reach));
        float3 glow=lerp(surround,edge*light,blend)*(1-.67*skirt);
        colour=lerp(colour,decode(glow),.98);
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

bool PanelImages::store(ID3D11Device* device,ID3D11DeviceContext* ctx,ID3D11ShaderResourceView* strip,
                        PanelLayers layers,unsigned w,unsigned h) noexcept {
    const auto fail=[this]{reset();return false;};
    if(!device || !ctx || !strip || !validLayers(layers,panelFor(layers,GamePanel::Ordinary),w,h))return fail();
    ComPtr<ID3D11Resource> source;strip->GetResource(&source);
    ComPtr<ID3D11Texture2D> src;
    if(!source || FAILED(source.As(&src)))return fail();
    D3D11_TEXTURE2D_DESC d{};src->GetDesc(&d);
    if(d.SampleDesc.Count!=1 || d.ArraySize!=1 || d.Width!=w || d.Height!=h*unsigned(layers) ||
       d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM)return fail();
    if(!view_ || width_!=w || height_!=h || layers_!=layers) {
        reset();
        D3D11_TEXTURE2D_DESC own{};
        own.Width=w;own.Height=h;own.Format=d.Format;
        own.ArraySize=unsigned(layers);own.SampleDesc.Count=1;
        own.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        own.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
        if(FAILED(device->CreateTexture2D(&own,nullptr,&texture_)))return fail();
        texture_->GetDesc(&own);
        // Force an array view for a one-slice loading picture as well.
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.Format=d.Format;sv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        sv.Texture2DArray.MipLevels=own.MipLevels;sv.Texture2DArray.ArraySize=own.ArraySize;
        if(FAILED(device->CreateShaderResourceView(texture_.Get(),&sv,&view_)))return fail();
        width_=w;height_=h;mips_=own.MipLevels;layers_=layers;
    }
    for(UINT i=0;i<unsigned(layers);++i) {
        const D3D11_BOX row{0,h*i,0,w,h*(i+1),1};
        ctx->CopySubresourceRegion(texture_.Get(),D3D11CalcSubresource(0,i,mips_),0,0,0,src.Get(),0,&row);
    }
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
    ID3D11ShaderResourceView* empty[2]{};
    c->PSSetShaderResources(0,2,empty);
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
    const auto layers=s.images && !s.transparent?s.images->layers():PanelLayers::None;
    p.stack[0]=float(unsigned(layers));
    if(layers!=PanelLayers::None) {
        const auto front=PanelSurface::passes(layers)-1;
        p.sheet[0]=q.lift;p.sheet[1]=q.forward;p.sheet[2]=q.metres;
        p.sheet[3]=layers==PanelLayers::StereoPortrait?(s.rightEye?5.f:3.f):4.f;
        for(unsigned i=0;i<3;++i)p.place[i]=eye.position[i]*s.scale;
        for(unsigned i=0;i<front;++i)p.sizes[i]=PanelSurface::ratio(q,layers,i);
        p.stack[3]=PanelSurface::ratio(q,layers,front);
        const auto at=PanelSurface::plane(q,layers,front);
        p.look[2]=at.metres;
        if(!at.matrix(eye,s.scale,p.view))return false;
    }
    begin(c,rt,w,h,p);
    c->VSSetShader(sheetVertex_.Get(),nullptr,0);c->PSSetShader(sheetPixel_.Get(),nullptr,0);
    ID3D11ShaderResourceView* textures[]{s.image,s.images?s.images->view():nullptr};
    c->PSSetShaderResources(0,2,textures);c->PSSetSamplers(0,1,sampler_.GetAddressOf());
    c->Draw(columns*rows*6,0);
    finish(c);
    return true;
}
bool CurvedScreen::room(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,
                        const Eye& eye,float scale,float opacity,const Sheet* backdrop) noexcept {
    if(!ready_ || !c || !rt || !w || !h || !(opacity>0) || !(scale>0))return false;
    Params p{};
    axes(eye,p.right,p.up,p.back);
    for(int i=0;i<3;++i)p.place[i]=eye.position[i]*scale;
    p.place[3]=eye.down;
    p.look[3]=std::min(opacity,1.f);
    p.cursor[2]=float(w);p.cursor[3]=float(h);
    if(backdrop && backdrop->images && portraitLayers(backdrop->images->layers()) &&
       backdrop->height && backdrop->panel.halfWidth>0 && backdrop->panel.metres>0) {
        p.stack[0]=5;
        p.stack[1]=float(backdrop->height);p.stack[2]=float(backdrop->width)/backdrop->height;
        const auto& q=backdrop->panel;
        p.flat[0]=q.halfWidth;p.flat[1]=q.halfHeight;p.flat[2]=q.sine;p.flat[3]=q.cosine;
        p.arc[0]=q.angleX;p.arc[1]=q.angleY;p.arc[2]=q.curve>0?1.f/q.curve:0.f;p.arc[3]=q.bulge;
        p.sheet[0]=q.lift;p.sheet[1]=q.forward;p.sheet[2]=q.metres;
        p.sizes[2]=PanelSurface::ratio(q,PanelLayers::Portrait,2);
        auto* scenery=backdrop->images->view();
        c->PSSetShaderResources(1,1,&scenery);c->PSSetSamplers(0,1,sampler_.GetAddressOf());
    }
    begin(c,rt,w,h,p);
    c->VSSetShader(roomVertex_.Get(),nullptr,0);c->PSSetShader(roomPixel_.Get(),nullptr,0);
    c->Draw(3,0);
    finish(c);
    return true;
}
} // namespace vr
