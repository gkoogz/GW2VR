#include "LightPatterns.h"
#include "ComputeBindings.h"
#include "HudPrograms.h"
#include <cmath>
#include <cstring>

namespace vr {
bool LightPatterns::supported(const D3D11_SHADER_RESOURCE_VIEW_DESC& v,const D3D11_TEXTURE2D_DESC& d,
                              const D3D11_SAMPLER_DESC& s) noexcept {
    if(v.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || v.Texture2D.MostDetailedMip>=d.MipLevels ||
       d.ArraySize!=1 || d.SampleDesc.Count!=1 || d.BindFlags!=D3D11_BIND_SHADER_RESOURCE ||
       (d.Usage!=D3D11_USAGE_DEFAULT && d.Usage!=D3D11_USAGE_IMMUTABLE) ||
       d.Width>4096 || d.Height>4096 || !d.Width || !d.Height ||
       s.AddressU!=D3D11_TEXTURE_ADDRESS_CLAMP || s.AddressV!=D3D11_TEXTURE_ADDRESS_CLAMP ||
       D3D11_DECODE_IS_COMPARISON_FILTER(s.Filter)) return false;
    switch(v.Format) {
    case DXGI_FORMAT_BC1_UNORM: case DXGI_FORMAT_BC1_UNORM_SRGB:
    case DXGI_FORMAT_BC2_UNORM: case DXGI_FORMAT_BC2_UNORM_SRGB:
    case DXGI_FORMAT_BC3_UNORM: case DXGI_FORMAT_BC3_UNORM_SRGB:
    case DXGI_FORMAT_BC7_UNORM: case DXGI_FORMAT_BC7_UNORM_SRGB:
    case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return true;
    default: return false;
    }
}

bool LightPatterns::describe(LampPattern& out,UINT index,UINT height,const float* rows) noexcept {
    out={};
    if(!rows || !dimensions(width,height) || index>=columns*(height/side)) return false;
    for(UINT i=0;i<12;++i) if(!std::isfinite(rows[i]) || std::abs(rows[i])>1e7f) return false;
    if(!(std::abs(rows[8])+std::abs(rows[9])+std::abs(rows[10])+std::abs(rows[11])>1e-8f)) return false;
    out.tile[0]=float(index%columns)/columns;out.tile[1]=float((index/columns)*side)/height;
    out.tile[2]=1.f/columns;out.tile[3]=float(side)/height;
    std::memcpy(out.rows,rows,sizeof out.rows);
    return true;
}
void LightPatterns::reset() noexcept {
    while(count_) masks_[--count_].Reset();
}
UINT LightPatterns::add(ID3D11ShaderResourceView* image,ID3D11SamplerState* sampler) noexcept {
    if(!image || !sampler) return invalid;
    D3D11_SAMPLER_DESC s{};sampler->GetDesc(&s);
    D3D11_SHADER_RESOURCE_VIEW_DESC v{};image->GetDesc(&v);
    Ptr<ID3D11Resource> r;image->GetResource(&r);
    Ptr<ID3D11Texture2D> t;
    if(!r || FAILED(r.As(&t))) return invalid;
    D3D11_TEXTURE2D_DESC d{};t->GetDesc(&d);
    if(!supported(v,d,s)) return invalid;
    for(UINT i=0;i<count_;++i) if(masks_[i].Get()==image) return i;
    if(count_==capacity) return invalid;
    masks_[count_]=image;
    return count_++;
}
bool LightPatterns::prepare(ID3D11Device* dev) noexcept {
    Ptr<ID3D11Device> owner;
    if(shader_) shader_->GetDevice(&owner);
    if(owner.Get()!=dev) {
        shader_.Reset();linear_.Reset();texture_.Reset();write_.Reset();height_=0;
        for(auto& b:origins_) b.Reset();
        UINT mask{};
        if(FAILED(dev->CheckFormatSupport(DXGI_FORMAT_R8G8B8A8_UNORM,&mask)) ||
           !(mask&D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW)) return false;
        D3D11_SAMPLER_DESC s{};
        s.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        s.MaxAnisotropy=1;s.ComparisonFunc=D3D11_COMPARISON_NEVER;
        if(FAILED(dev->CreateSamplerState(&s,&linear_)) ||
           FAILED(dev->CreateComputeShader(hudProgram::lampPattern,sizeof(hudProgram::lampPattern),nullptr,&shader_))) return false;
    }
    for(UINT i=0;i<count_;++i) if(!origins_[i]) {
        const UINT origin[]{i%columns*side,i/columns*side,side,0};
        D3D11_SUBRESOURCE_DATA data{origin,0,0};
        D3D11_BUFFER_DESC d{};d.ByteWidth=sizeof origin;d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(FAILED(dev->CreateBuffer(&d,&data,&origins_[i]))) return false;
    }
    // Grow in powers of two to avoid reallocating as one lamp crosses the
    // frustum. At most 8 MiB. No resource is needed in a scene without masks.
    if(count_<=columns*(height_/side)) return true;
    UINT rows=1;
    while(rows*columns<count_) rows*=2;
    D3D11_TEXTURE2D_DESC d{};
    d.Width=width;d.Height=rows*side;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
    Ptr<ID3D11Texture2D> t;
    Ptr<ID3D11UnorderedAccessView> u;
    if(FAILED(dev->CreateTexture2D(&d,nullptr,&t)) || FAILED(dev->CreateUnorderedAccessView(t.Get(),nullptr,&u))) return false;
    texture_=t;write_=u;height_=d.Height;
    return true;
}
ID3D11Texture2D* LightPatterns::pack(ID3D11DeviceContext* ctx) noexcept {
    if(!count_ || !ctx || ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return nullptr;
    Ptr<ID3D11Device> dev,owner;
    ctx->GetDevice(&dev);
    for(UINT i=0;i<count_;++i) {
        masks_[i]->GetDevice(owner.ReleaseAndGetAddressOf());
        if(owner!=dev) return nullptr;
    }
    Ptr<ID3D11DeviceContext1> c;
    if(FAILED(ctx->QueryInterface(IID_PPV_ARGS(&c))) || !prepare(dev.Get())) return nullptr;
    ComputeBindings restore(c.Get());
    if(count_!=columns*(height_/side)) {
        const float black[4]{};
        ctx->ClearUnorderedAccessViewFloat(write_.Get(),black);
    }
    ctx->CSSetShader(shader_.Get(),nullptr,0);
    ctx->CSSetUnorderedAccessViews(0,1,write_.GetAddressOf(),nullptr);
    ctx->CSSetSamplers(0,1,linear_.GetAddressOf());
    for(UINT i=0;i<count_;++i) {
        ctx->CSSetShaderResources(0,1,masks_[i].GetAddressOf());
        ctx->CSSetConstantBuffers(0,1,origins_[i].GetAddressOf());
        ctx->Dispatch(side/16,side/16,1);
    }
    return texture_.Get();
}
} // namespace vr
