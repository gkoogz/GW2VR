#include "FocusNotice.h"
#include <d3dcompiler.h>
#include <cstring>
#include <vector>

namespace vr {
using Microsoft::WRL::ComPtr;

Foreground Foreground::read(HWND game) noexcept {
    Foreground f;
    if(const HWND front=GetForegroundWindow()) {
        DWORD process{};
        f.window=GetWindowThreadProcessId(front,&process)!=0;
        f.ours=f.window && process==GetCurrentProcessId();
    }
    if(game) {
        const HWND root=GetAncestor(game,GA_ROOT);
        f.minimised=IsIconic(root)!=FALSE;
        POINT p{};
        if(f.window && !f.ours && !f.minimised && GetCursorPos(&p))
            if(const HWND under=WindowFromPoint(p))f.pointed=GetAncestor(under,GA_ROOT)==root;
    }
    return f;
}

struct FocusNoticePainter::Constants {
    float corner[4][4];
    float look[4]; // opacity, spinner angle or -1 for the quiet line, first text row, rows in the texture or 0
};
namespace {
// Wordings of two lines each, stacked in one texture.
constexpr int textWidth=1024,textHeight=192,wordings=3;
struct Words{std::wstring first,second;};
constexpr char shader[]=R"hlsl(
cbuffer C:register(b0){float4 corner[4];float4 look;}
Texture2D<float> lettering:register(t0);
SamplerState smooth:register(s0);
struct V{float4 p:SV_Position;float2 at:TEXCOORD0;};
V vertex(uint i:SV_VertexID) {
    V o;
    o.p=corner[i];
    o.at=float2(i&1?1:-1,i&2?-1:1)*float2(HALF_W,HALF_H);
    return o;
}
float4 pixel(V i):SV_Target {
    float2 p=i.at;
    float px=max(length(ddx(p))+length(ddy(p)),1.e-6)*.35; // half a soft pixel
    // A dark cushion that fades out. It keeps the notice readable over a
    // bright sky and hides that nearer scenery is drawn behind it.
    bool quiet=look.y<0;
    float2 e=quiet ? pow(abs(p-float2(0,-.066))/float2(.36,.085),2.6) :
                     pow(abs(p-float2(0,-.004))/float2(HALF_W,HALF_H)*1.03,2.6);
    float shade=1-smoothstep(.30,1,pow(e.x+e.y,1/2.6));
    float4 c=float4(.0012,.0015,.0022,1)*((quiet?.72:.90)*shade);

    const float3 amber=float3(.62,.33,.075),ink=float3(.66,.63,.56);
    float2 q=p-float2(0,.070);
    float range=length(q);
    float ring=abs(range-.060);
    float track=(1-smoothstep(.0020-px,.0020+px,ring))*.20;
    // The arc is brightest at its head and fades along a quarter turn.
    float behind=frac((look.y-atan2(q.x,q.y))/6.2831853+1);
    float arc=(1-smoothstep(.0032-px,.0032+px,ring))*saturate(1-behind/.30);
    float s,k;sincos(look.y,s,k);
    arc=max(arc,1-smoothstep(.0032-px,.0032+px,length(q-.060*float2(s,k))));
    float bar=length(float2(q.x,q.y-clamp(q.y,-.0060,.0285)))-lerp(.0038,.0064,saturate((q.y+.006)/.0345));
    float dotted=length(q-float2(0,-.0260))-.0062;
    float mark=1-smoothstep(-px,px,min(bar,dotted));
    float a=quiet?0:max(max(track,arc),mark);
    c=float4(amber*a,a)+c*(1-a);

    if(look.w>0) {
        const float2 extent=float2(.28,.28*TEXT_H/TEXT_W);
        float2 uv=(p-float2(0,-.066))/extent;
        if(all(abs(uv)<1)) {
            uv=float2(uv.x*.5+.5,(.5-uv.y*.5)/look.w+look.z);
            float t=lettering.Sample(smooth,uv);
            c=float4(ink*t,t)+c*(1-t);
        }
    }
    // Never leave a visible edge where the quad ends.
    float2 rim=saturate((float2(HALF_W,HALF_H)-abs(p))/.02);
    return c*(look.x*rim.x*rim.y);
}
)hlsl";

// Letters come from Windows once. Any failure leaves the sign without words.
std::vector<uint8_t> letters(const std::vector<Words>& words) {
    const int height=textHeight*int(words.size());
    BITMAPINFO info{};
    info.bmiHeader.biSize=sizeof(info.bmiHeader);
    info.bmiHeader.biWidth=textWidth;info.bmiHeader.biHeight=-height;
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
    const HDC dc=CreateCompatibleDC(nullptr);
    if(!dc)return {};
    void* bits=nullptr;
    const HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    std::vector<uint8_t> out;
    if(bitmap && bits) {
        const auto oldBitmap=SelectObject(dc,bitmap);
        SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(255,255,255));
        bool drawn=true;
        const auto line=[&](const wchar_t* text,int top,int tall,int size,int weight) {
            // A long line gets smaller letters until it fits.
            for(int tries=0;tries<6;++tries) {
                const HFONT font=CreateFontW(-size,0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_TT_PRECIS,
                    CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH|FF_SWISS,L"Segoe UI");
                const auto old=font?SelectObject(dc,font):nullptr;
                RECT need{},area{0,top,textWidth,top+tall};
                DrawTextW(dc,text,-1,&need,DT_SINGLELINE|DT_NOPREFIX|DT_CALCRECT);
                const bool fits=need.right<=textWidth-16 || tries==5;
                if(fits)drawn&=DrawTextW(dc,text,-1,&area,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX)>0;
                if(font) {SelectObject(dc,old);DeleteObject(font);}
                if(fits)break;
                size=std::min(size-1,size*(textWidth-16)/int(need.right));
            }
        };
        for(int i=0;i<int(words.size());++i) {
            line(words[i].first.c_str(),i*textHeight+8,94,70,FW_SEMIBOLD);
            line(words[i].second.c_str(),i*textHeight+106,70,52,FW_NORMAL);
        }
        GdiFlush();
        if(drawn) {
            out.resize(size_t(textWidth)*height);
            for(size_t i=0;i<out.size();++i)out[i]=static_cast<const uint8_t*>(bits)[i*4+1];
        }
        SelectObject(dc,oldBitmap);
    }
    if(bitmap)DeleteObject(bitmap);
    DeleteDC(dc);
    return out;
}
ComPtr<ID3D11ShaderResourceView> upload(ID3D11Device* device,const std::vector<Words>& words) {
    std::vector<uint8_t> level[6];
    level[0]=letters(words);
    if(level[0].empty())return {};
    // Plain box mips. Small text must not shimmer as the head moves.
    D3D11_SUBRESOURCE_DATA data[6]{};
    int w=textWidth,h=textHeight*int(words.size());
    data[0]={level[0].data(),UINT(w),0};
    for(int n=1;n<6;++n) {
        const int nw=w/2,nh=h/2;
        level[n].resize(size_t(nw)*nh);
        const auto& from=level[n-1];
        for(int y=0;y<nh;++y)for(int x=0;x<nw;++x) {
            const size_t at=size_t(2*y)*w+2*x;
            level[n][size_t(y)*nw+x]=uint8_t((from[at]+from[at+1]+from[at+w]+from[at+w+1]+2)/4);
        }
        w=nw;h=nh;
        data[n]={level[n].data(),UINT(w),0};
    }
    D3D11_TEXTURE2D_DESC d{};
    d.Width=textWidth;d.Height=textHeight*UINT(words.size());d.MipLevels=6;d.ArraySize=1;
    d.Format=DXGI_FORMAT_R8_UNORM;d.SampleDesc.Count=1;
    d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> view;
    if(FAILED(device->CreateTexture2D(&d,data,&texture)) ||
       FAILED(device->CreateShaderResourceView(texture.Get(),nullptr,&view)))return {};
    return view;
}
ComPtr<ID3DBlob> compile(const char* entry,const char* profile) {
    const D3D_SHADER_MACRO sizes[]{{"HALF_W",".46"},{"HALF_H",".29"},{"TEXT_W","1024."},{"TEXT_H","192."},
                                   {nullptr,nullptr}};
    static_assert(FocusNoticePainter::halfWidth==.46f && FocusNoticePainter::halfHeight==.29f &&
                  textWidth==1024 && textHeight==192);
    ComPtr<ID3DBlob> code,errors;
    if(FAILED(D3DCompile(shader,sizeof(shader)-1,"FocusNotice",sizes,nullptr,entry,profile,
                         D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors))) {
        if(errors)OutputDebugStringA(static_cast<const char*>(errors->GetBufferPointer()));
        return {};
    }
    return code;
}
// With a key that leads home, and when Windows did something of its own. A
// click leads back only where the game can be seen on the desktop. Anywhere
// else it would land in the other program, so it is not offered there.
constexpr int specials=6;
std::vector<Words> special(const std::wstring& key) {
    const auto press=key.empty()?std::wstring(L"Click the game"):L"Press "+key;
    const auto back=key.empty()?std::wstring(L"Click the game to continue"):press+L" to go back";
    const auto desk=press+L", or use your headset's desktop view";
    const auto either=key.empty()?back:L"Click in the game or press "+key;
    return {{L"Guild Wars 2 has lost focus",back},{L"Another window is in front",back},
            {L"Windows kept the focus",desk},{L"An administrator window is in front",desk},
            {L"Guild Wars 2 has lost focus",either},{L"Another window is in front",either}};
}
// Row of special(), or -1 for the two ordinary wordings.
int specialRow(const FocusNotice::Picture& at,bool key) noexcept {
    switch(at.why) {
    case pane::Refusal::Another: return at.click?5:1;
    case pane::Refusal::KeptFocus: return 2;
    case pane::Refusal::ElevatedFront: return 3;
    default: return key && !at.minimised?(at.click?4:0):-1;
    }
}
} // namespace

bool FocusNoticePainter::corner(const Eye& eye,float scale,const FocusNotice::Picture& at,
                                float u,float v,float out[4]) noexcept {
    const auto* q=eye.orientation;
    const float n=q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3];
    if(!(std::abs(n-1)<.01f) || !(eye.left<eye.right && eye.down<eye.up) || !(scale>0))return false;
    const float x=q[0],y=q[1],z=q[2],w=q[3];
    const float right[]{1-2*(y*y+z*z),2*(x*y+w*z),2*(x*z-w*y)};
    const float up[]{2*(x*y-w*z),1-2*(x*x+z*z),2*(y*z+w*x)};
    const float back[]{2*(x*z+w*y),2*(y*z-w*x),1-2*(x*x+y*y)};
    float side=0,rise=0,ahead=0;
    for(int i=0;i<3;++i) {
        const float d=at.centre[i]+u*halfWidth*at.right[i]+v*halfHeight*at.up[i]-eye.position[i]*scale;
        side+=d*right[i];rise+=d*up[i];ahead-=d*back[i];
    }
    out[0]=(2*side-(eye.left+eye.right)*ahead)/(eye.right-eye.left);
    out[1]=(2*rise-(eye.up+eye.down)*ahead)/(eye.up-eye.down);
    out[2]=0;out[3]=ahead;
    return true;
}
bool FocusNoticePainter::init(ID3D11Device* device,const wchar_t* homeKey) noexcept {
    if(!device)return false;
    const std::wstring_view key=homeKey?homeKey:L"";
    if(device_.Get()==device) {
        if(ready_ && key!=key_)try {key_=key;more_=upload(device,special(key_));} catch(...) {more_.Reset();}
        return ready_;
    }
    *this={};
    device_=device;
    try {
        key_=key;
        const auto v=compile("vertex","vs_4_0"),p=compile("pixel","ps_4_0");
        if(!v || !p)return false;
        text_=upload(device,{{L"Guild Wars 2 has lost focus",L"Click the game to continue"},
                             {L"Guild Wars 2 has lost focus",L"The game is minimized"},
                             {L"Another window has the keyboard",L"Click in Guild Wars 2 to go back to it"}});
        more_=upload(device,special(key_));
        D3D11_BUFFER_DESC b{};b.ByteWidth=sizeof(Constants);b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        static_assert(sizeof(Constants)%16==0);
        D3D11_SAMPLER_DESC s{};
        s.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;s.MaxAnisotropy=1;s.MaxLOD=D3D11_FLOAT32_MAX;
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
    } catch(...) {ready_=false;}
    return ready_;
}
bool FocusNoticePainter::draw(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,
                              const Eye& eye,float scale,const FocusNotice::Picture& at) noexcept {
    if(!ready_ || !c || !rt || !w || !h || !(at.opacity>0))return false;
    Constants data{};
    for(int i=0;i<4;++i)
        if(!corner(eye,scale,at,i&1?1.f:-1.f,i&2?-1.f:1.f,data.corner[i]))return false;
    data.look[0]=std::min(at.opacity,1.f);data.look[1]=at.hung?-1.f:at.phase;
    const int row=more_ && !at.hung?specialRow(at,!key_.empty()):-1;
    auto* const words=row<0?text_.Get():more_.Get();
    const float rows=float(row<0?wordings:specials);
    data.look[2]=(row<0?(at.hung?2.f:float(at.minimised)):float(row))/rows;data.look[3]=words?rows:0.f;
    c->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
    const D3D11_VIEWPORT view{0,0,float(w),float(h),0,1};
    c->RSSetViewports(1,&view);c->RSSetState(raster_.Get());
    c->OMSetRenderTargets(1,&rt,nullptr);
    c->OMSetBlendState(blend_.Get(),nullptr,~0u);c->OMSetDepthStencilState(depth_.Get(),0);
    c->IASetInputLayout(nullptr);c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    c->GSSetShader(nullptr,nullptr,0);
    if(device_->GetFeatureLevel()>=D3D_FEATURE_LEVEL_11_0) {
        c->HSSetShader(nullptr,nullptr,0);c->DSSetShader(nullptr,nullptr,0);
    }
    c->VSSetShader(vs_.Get(),nullptr,0);c->VSSetConstantBuffers(0,1,constants_.GetAddressOf());
    c->PSSetShader(ps_.Get(),nullptr,0);c->PSSetConstantBuffers(0,1,constants_.GetAddressOf());
    c->PSSetShaderResources(0,1,&words);c->PSSetSamplers(0,1,sampler_.GetAddressOf());
    c->Draw(4,0);
    // Leave nothing bound that the next pass could trip over.
    ID3D11ShaderResourceView* empty=nullptr;
    c->PSSetShaderResources(0,1,&empty);
    c->OMSetRenderTargets(0,nullptr,nullptr);
    c->OMSetBlendState(nullptr,nullptr,~0u);c->RSSetState(nullptr);
    return true;
}
} // namespace vr
