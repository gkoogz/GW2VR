#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>

namespace vr {
// While the opening for the keyboard is on display, Steam Link carries the
// headset's cameras by keying out a colour, by default green. SteamVR's "Key
// Mode: Protect Content" then shifts the game's own colours away from it, and
// greens turn grey. (SteamVR settings, Per-Application Video Settings, Chroma
// Key: colour and threshold can be chosen there, which is the better cure.)
// Assumed, not known: like other keys it goes by how far green stands out
// from the stronger of red and blue. So for as long as the opening is there,
// that lead is made smaller: yellowish greens move towards yellow, bluish
// ones towards cyan, and they still read as green. Colours without a lead of
// green stay as they are, to the bit.
class GreenGuard {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
public:
    // Encoded colour, strength 0 to 1: how much of the lead is taken away.
    // The same maths as the shader, for tests.
    static void move(const float in[3],float strength,float out[3]) noexcept {
        const float most=std::max(in[0],in[2]),lead=in[1]-most;
        std::copy_n(in,3,out);
        if(!(lead>least))return;
        // Clear of the smallest leads without a step.
        const float take=strength*lead*std::min(1.f,(lead-least)/least);
        const float level=most+raise*take;
        const float t=std::clamp(((in[0]-in[2])/std::max(in[1],.05f)+.30f)/.25f,0.f,1.f);
        const float yellow=t*t*(3-2*t);
        out[0]=in[0]+(level-in[0])*yellow;
        out[1]=in[1]-(1-raise)*take;
        out[2]=in[2]+(level-in[2])*(1-yellow);
    }
    // In place, on a finished eye. The picture's alpha is not touched.
    bool draw(ID3D11Device* device,ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,float strength) noexcept {
        if(!rt || !w || !h || !(strength>0) || !init(device))return false;
        D3D11_RENDER_TARGET_VIEW_DESC view{};
        rt->GetDesc(&view);
        Ptr<ID3D11Resource> r;
        Ptr<ID3D11Texture2D> from;
        rt->GetResource(&r);
        if(FAILED(r.As(&from)))return false;
        D3D11_TEXTURE2D_DESC d{};
        from->GetDesc(&d);
        UINT slice=0,mip=0;
        if(view.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D)mip=view.Texture2D.MipSlice;
        else if(view.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2DARRAY) {
            mip=view.Texture2DArray.MipSlice;slice=view.Texture2DArray.FirstArraySlice;
        } else return false;
        const bool encoded=view.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || view.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        if(d.SampleDesc.Count!=1 || mip || !encoded)return false;
        if(!copy_ || w_!=d.Width || h_!=d.Height || format_!=view.Format) {
            copy_.Reset();read_.Reset();
            D3D11_TEXTURE2D_DESC t{};
            t.Width=d.Width;t.Height=d.Height;t.MipLevels=t.ArraySize=t.SampleDesc.Count=1;
            t.Format=view.Format;t.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            if(FAILED(device->CreateTexture2D(&t,nullptr,&copy_)) ||
               FAILED(device->CreateShaderResourceView(copy_.Get(),nullptr,&read_))) {copy_.Reset();return false;}
            w_=d.Width;h_=d.Height;format_=view.Format;
        }
        const float data[4]{std::min(strength,1.f)};
        ID3D11RenderTargetView* noTarget=nullptr;
        c->OMSetRenderTargets(1,&noTarget,nullptr);
        c->CopySubresourceRegion(copy_.Get(),0,0,0,0,from.Get(),D3D11CalcSubresource(0,slice,d.MipLevels),nullptr);
        c->UpdateSubresource(constants_.Get(),0,nullptr,data,0,0);
        const D3D11_VIEWPORT port{0,0,float(w),float(h),0,1};
        c->OMSetRenderTargets(1,&rt,nullptr);
        c->OMSetBlendState(blend_.Get(),nullptr,~0u);
        c->OMSetDepthStencilState(depth_.Get(),0);
        c->RSSetState(raster_.Get());
        c->RSSetViewports(1,&port);
        c->IASetInputLayout(nullptr);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->VSSetShader(vs_.Get(),nullptr,0);
        c->GSSetShader(nullptr,nullptr,0);
        c->PSSetShader(ps_.Get(),nullptr,0);
        c->PSSetConstantBuffers(0,1,constants_.GetAddressOf());
        c->PSSetShaderResources(0,1,read_.GetAddressOf());
        c->Draw(3,0);
        ID3D11ShaderResourceView* none=nullptr;
        c->PSSetShaderResources(0,1,&none);
        c->OMSetRenderTargets(0,nullptr,nullptr);
        c->OMSetBlendState(nullptr,nullptr,~0u);
        c->RSSetState(nullptr);
        return true;
    }
    // The opening is closed: the copy of an eye (37 MB) is given back.
    void rest() noexcept {copy_.Reset();read_.Reset();}
    static constexpr float least=.03f,raise=.65f;
private:
    bool init(ID3D11Device* device) noexcept {
        if(!device)return false;
        if(device_.Get()==device)return ps_!=nullptr;
        *this={};
        device_=device;
        static constexpr char source[]=R"(
cbuffer C:register(b0){float4 how;}
Texture2D<float4> eye:register(t0);
float4 vertex(uint i:SV_VertexID):SV_Position{float2 t=float2((i<<1)&2,i&2);return float4(t.x*2-1,1-t.y*2,0,1);}
float3 encode(float3 c){return lerp(c*12.92,1.055*pow(max(c,0),1/2.4)-.055,step(.0031308,c));}
float3 decode(float3 c){return lerp(c/12.92,pow(max((c+.055)/1.055,0),2.4),step(.04045,c));}
float4 pixel(float4 at:SV_Position):SV_Target{
    float3 c=encode(eye.Load(int3(at.xy,0)).rgb);
    float most=max(c.r,c.b),lead=c.g-most;
    if(!(lead>LEAST))discard;
    float take=how.x*lead*min(1,(lead-LEAST)/LEAST);
    float level=most+RAISE*take;
    float yellow=smoothstep(-.30,-.05,(c.r-c.b)/max(c.g,.05));
    c=float3(lerp(c.r,level,yellow),c.g-(1-RAISE)*take,lerp(c.b,level,1-yellow));
    return float4(decode(c),1);
})";
        const D3D_SHADER_MACRO numbers[]{{"LEAST",".03"},{"RAISE",".65"},{nullptr,nullptr}};
        static_assert(least==.03f && raise==.65f);
        Ptr<ID3DBlob> v,p;
        const auto build=[&](const char* entry,const char* profile,Ptr<ID3DBlob>& out){
            return SUCCEEDED(D3DCompile(source,sizeof(source)-1,"GreenGuard",numbers,nullptr,entry,profile,
                                        D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&out,nullptr));
        };
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=16;b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_BLEND_DESC m{};
        m.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED|D3D11_COLOR_WRITE_ENABLE_GREEN|D3D11_COLOR_WRITE_ENABLE_BLUE;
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
    Ptr<ID3D11Texture2D> copy_;
    Ptr<ID3D11ShaderResourceView> read_;
    UINT w_{},h_{};
    DXGI_FORMAT format_{};
};
} // namespace vr
