#include "SurfaceStereo.h"
#include "Observer.h"
#include <d3dcompiler.h>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace vr {
namespace {
constexpr float nearM=.06f;
struct Params {
    float matrix[16], invX, invY, farM, mark;
};
static_assert(sizeof(Params)==80 && sizeof(SurfacePoint)==12);

constexpr char shader[]=R"(
cbuffer View : register(b0) {
    row_major float4x4 toEye;
    float2 inverseLens;
    float farM, mark;
};
Texture2D<float4> world : register(t0);
Texture2D<float> depth : register(t1);
struct V {
    float4 clip : SV_Position;
    float3 projected : TEXCOORD0;
};
V vs(float3 p : POSITION) {
    V o;
    // Infinite reversed-Z perspective. toEye operates on source clip space.
    float2 xy = p.xy * inverseLens;
    o.clip = mul(float4(xy, 0.06, p.z), toEye);
    // Interpolate the homogeneous source coordinates in the new eye.
    // Dividing at the vertices would distort oblique triangles.
    o.projected = float3(xy*float2(.5,-.5)+.5*p.z, p.z);
    return o;
}
float3 linearRGB(float3 c) {
    return lerp(c/12.92, pow((c+.055)/1.055,2.4), step(.04045,c));
}
bool matches(float z, int2 xy) {
    float d=depth.Load(int3(xy,0));
    // Reject sky, missing samples and either sign of depth disagreement.
    return d>0 && d<1 && abs(d*farM-z)<=max(.02,.02*z);
}
float4 ps(V v) : SV_Target {
    float z=v.projected.z;
    float2 uv=v.projected.xy/max(z,.00001);
    uint w,h,dw,dh;
    world.GetDimensions(w,h);
    depth.GetDimensions(dw,dh);
    float2 worldSize=float2(w,h), depthSize=float2(dw,dh);
    if (z>0 && all(uv>=0) && all(uv<1) && matches(z,int2(uv*depthSize))) {
        // Bilinear reconstruction with independently depth-checked taps.
        // Ordinary linear filtering leaks foreground colors into revealed edges.
        float2 samplePos=uv*worldSize-.5;
        int2 base=int2(floor(samplePos));
        float2 f=frac(samplePos);
        float3 sum=0;
        float weight=0;
        [unroll] for(int j=0;j<4;++j) {
            int2 delta=int2(j&1,j>>1);
            int2 at=clamp(base+delta,0,int2(w,h)-1);
            float2 blend=lerp(1-f,f,float2(delta));
            int2 depthAt=int2((at+.5)*depthSize/worldSize);
            if (matches(z,depthAt)) {
                float a=blend.x*blend.y;
                sum+=a*world.Load(int3(at,0)).rgb;
                weight+=a;
            }
        }
        if (weight>0) return float4(linearRGB(sum/weight),1);
    }
    if (mark>0) return float4(1,0,1,1);
    discard;
    return 0;
}
)";

ComPtr<ID3DBlob> compile(const char* entry,const char* profile) {
    ComPtr<ID3DBlob> code,err;
    if (FAILED(D3DCompile(shader,sizeof(shader)-1,"SurfaceStereo",nullptr,nullptr,entry,profile,
        D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&err)))
        throw std::runtime_error(err ? static_cast<const char*>(err->GetBufferPointer()) :
                                      "Surface shader compilation failed");
    return code;
}

bool ownedBy(ID3D11DeviceChild* child,ID3D11Device* device) {
    ComPtr<ID3D11Device> owner;
    if (child) child->GetDevice(&owner);
    return device && owner.Get()==device;
}
} // namespace

void SurfaceStereo::init(ID3D11Device* device) {
    if (!device) throw std::runtime_error("Missing private surface device");
    *this=SurfaceStereo{};
    device_=device;
    auto v=compile("vs","vs_4_0"),p=compile("ps","ps_4_0");
    check(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs_),"Surface VS");
    check(device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps_),"Surface PS");
    const D3D11_INPUT_ELEMENT_DESC element{
        "POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0};
    check(device->CreateInputLayout(&element,1,v->GetBufferPointer(),v->GetBufferSize(),&layout_),
          "Surface vertex layout");
    D3D11_BUFFER_DESC b{};
    b.ByteWidth=sizeof(Params);
    b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    check(device->CreateBuffer(&b,nullptr,&params_),"Surface parameters");
    D3D11_RASTERIZER_DESC raster{};
    raster.CullMode=D3D11_CULL_NONE;
    raster.DepthClipEnable=TRUE;
    raster.FillMode=D3D11_FILL_SOLID;
    check(device->CreateRasterizerState(&raster,&raster_),"Surface rasterizer");
    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthEnable=TRUE;
    depth.DepthFunc=D3D11_COMPARISON_GREATER;
    depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
    check(device->CreateDepthStencilState(&depth,&writeDepth_),"Surface depth write");
    depth.DepthFunc=D3D11_COMPARISON_EQUAL;
    depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
    check(device->CreateDepthStencilState(&depth,&testDepth_),"Surface visibility");
}

void SurfaceStereo::upload(ID3D11DeviceContext* ctx,const SurfaceMesh& mesh) {
    count_=0;
    if (!ownedBy(ctx,device_.Get())) throw std::runtime_error("Wrong surface context");
    const auto n=mesh.vertices.size();
    if (!n) {
        vertices_.Reset();
        capacity_=0;
        return;
    }
    if (n%3 || n>std::numeric_limits<UINT>::max()/sizeof(SurfacePoint))
        throw std::runtime_error("Invalid surface triangle count");
    for (auto p : mesh.vertices)
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
            throw std::runtime_error("Invalid surface coordinates");
    const auto bytes=static_cast<UINT>(n*sizeof(SurfacePoint));
    if (bytes>capacity_) {
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=bytes;
        b.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        ComPtr<ID3D11Buffer> next;
        check(device_->CreateBuffer(&b,nullptr,&next),"Surface vertices");
        vertices_=next;
        capacity_=bytes;
    }
    const D3D11_BOX region{0,0,0,bytes,1,1};
    ctx->UpdateSubresource(vertices_.Get(),0,&region,mesh.vertices.data(),0,0);
    count_=static_cast<UINT>(n);
}

void SurfaceStereo::draw(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* target,
                         unsigned width,unsigned height,const Eye& eye,const Sample& src,
                         bool markExposed,bool overlay) {
    if (!width || !height || !ownedBy(ctx,device_.Get()) || !ownedBy(target,device_.Get()))
        throw std::runtime_error("Invalid surface target or device");
    constexpr float black[]{0,0,0,1};
    if (!overlay) ctx->ClearRenderTargetView(target,black);
    const auto& f=src.info;
    if (!count_ || !ownedBy(src.world.Get(),device_.Get()) || !ownedBy(src.depth.Get(),device_.Get()) ||
        !std::isfinite(f.zFar) || f.zFar<=nearM) return;
    Params data{};
    if (!eyeClipMatrix({f.lens,1,0,nearM},eye,data.matrix)) return;
    data.invX=1/f.lens.tanX;
    data.invY=1/f.lens.tanY;
    data.farM=f.zFar;
    data.mark=markExposed && !overlay ? 1.f:0.f;
    if (!depth_ || width!=width_ || height!=height_) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width;
        d.Height=height;
        d.Format=DXGI_FORMAT_D32_FLOAT;
        d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        ComPtr<ID3D11Texture2D> z;
        check(device_->CreateTexture2D(&d,nullptr,&z),"Surface depth buffer");
        check(device_->CreateDepthStencilView(z.Get(),nullptr,depth_.ReleaseAndGetAddressOf()),
              "Surface depth view");
        width_=width;
        height_=height;
    }
    ctx->UpdateSubresource(params_.Get(),0,nullptr,&data,0,0);
    const D3D11_VIEWPORT view{0,0,float(width),float(height),0,1};
    ctx->RSSetViewports(1,&view);
    ctx->RSSetState(raster_.Get());
    ctx->OMSetBlendState(nullptr,nullptr,~0u);
    ctx->IASetInputLayout(layout_.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const UINT stride=sizeof(SurfacePoint),start=0;
    ctx->IASetVertexBuffers(0,1,vertices_.GetAddressOf(),&stride,&start);
    ctx->VSSetShader(vs_.Get(),nullptr,0);
    ctx->VSSetConstantBuffers(0,1,params_.GetAddressOf());
    ctx->GSSetShader(nullptr,nullptr,0);

    // Resolve visible geometry BEFORE validation. A newly exposed foreground
    // pixel with no reliable color must still occlude a farther triangle.
    ctx->OMSetRenderTargets(0,nullptr,depth_.Get());
    ctx->ClearDepthStencilView(depth_.Get(),D3D11_CLEAR_DEPTH,0,0);
    ctx->OMSetDepthStencilState(writeDepth_.Get(),0);
    ctx->PSSetShader(nullptr,nullptr,0);
    ctx->Draw(count_,0);

    ctx->OMSetRenderTargets(1,&target,depth_.Get());
    ctx->OMSetDepthStencilState(testDepth_.Get(),0);
    ctx->PSSetShader(ps_.Get(),nullptr,0);
    ctx->PSSetConstantBuffers(0,1,params_.GetAddressOf());
    ID3D11ShaderResourceView* inputs[]{src.world.Get(),src.depth.Get()};
    ctx->PSSetShaderResources(0,2,inputs);
    ctx->Draw(count_,0);

    ID3D11ShaderResourceView* none[2]{};
    ctx->PSSetShaderResources(0,2,none);
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
    ctx->OMSetDepthStencilState(nullptr,0);
    ctx->RSSetState(nullptr);
    ID3D11Buffer* empty=nullptr;
    ctx->IASetVertexBuffers(0,1,&empty,&stride,&start);
    ctx->IASetInputLayout(nullptr);
}
} // namespace vr

