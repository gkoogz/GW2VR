#include "ShadowDepth.h"
#include "ComputeBindings.h"
#include "HudPrograms.h"
#include <utility>

namespace vr {
bool ShadowDepth::supported(ID3D11Device* d) noexcept {
    constexpr UINT flags=D3D11_FORMAT_SUPPORT_TEXTURE2D|D3D11_FORMAT_SUPPORT_SHADER_SAMPLE|
        D3D11_FORMAT_SUPPORT_SHADER_SAMPLE_COMPARISON|D3D11_FORMAT_SUPPORT_SHADER_LOAD|
        D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW;
    UINT mask{};
    return d && d->GetFeatureLevel()>=D3D_FEATURE_LEVEL_11_0 &&
           SUCCEEDED(d->CheckFormatSupport(DXGI_FORMAT_R32_FLOAT,&mask)) && (mask&flags)==flags;
}

bool ShadowDepth::configure(ID3D11Device* dev,UINT n) noexcept {
    if(input_ && side_==n) {
        Ptr<ID3D11Device> owner;
        input_->GetDevice(&owner);
        if(dev==owner.Get())return true;
    }
    if(!supported(dev))return false;
    ShadowDepth temp;
    temp.side_=n;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=desc.Height=n;
    desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_R24G8_TYPELESS;
    desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
    srv.Texture2D.MipLevels=1;
    if(FAILED(dev->CreateTexture2D(&desc,nullptr,&temp.input_)) ||
       FAILED(dev->CreateShaderResourceView(temp.input_.Get(),&srv,&temp.samples_)))return false;
    desc.Format=DXGI_FORMAT_R32_FLOAT;
    desc.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
    if(FAILED(dev->CreateTexture2D(&desc,nullptr,&temp.output_)) ||
       FAILED(dev->CreateUnorderedAccessView(temp.output_.Get(),nullptr,&temp.write_)) ||
       FAILED(dev->CreateComputeShader(hudProgram::shadowDepth,sizeof(hudProgram::shadowDepth),
                                       nullptr,&temp.shader_)))return false;
    *this=std::move(temp);
    return true;
}

bool ShadowDepth::snapshot(ID3D11DeviceContext* c,ID3D11Texture2D* source) noexcept {
    if(!c || !source || c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return false;
    D3D11_TEXTURE2D_DESC d{};
    source->GetDesc(&d);
    if(d.Format!=DXGI_FORMAT_R24G8_TYPELESS || d.Width!=d.Height || d.Width<64 || d.Width>2048 ||
       d.MipLevels!=1 || d.ArraySize!=1 || d.SampleDesc.Count!=1 || d.SampleDesc.Quality ||
       d.Usage!=D3D11_USAGE_DEFAULT || d.CPUAccessFlags || d.MiscFlags ||
       d.BindFlags!=(D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE))return false;
    Ptr<ID3D11Device> device,owner;
    c->GetDevice(&device);
    source->GetDevice(&owner);
    if(device!=owner || !configure(device.Get(),d.Width))return false;
    c->CopyResource(input_.Get(),source);
    return true;
}

ID3D11Texture2D* ShadowDepth::convert(ID3D11DeviceContext* c) const noexcept {
    if(!c || !input_ || c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return nullptr;
    Ptr<ID3D11Device> device,owner;
    c->GetDevice(&device);
    input_->GetDevice(&owner);
    Ptr<ID3D11DeviceContext1> ctx;
    if(device!=owner || FAILED(c->QueryInterface(IID_PPV_ARGS(&ctx))))return nullptr;
    ComputeBindings restore(ctx.Get());
    c->CSSetShader(shader_.Get(),nullptr,0);
    c->CSSetShaderResources(0,1,samples_.GetAddressOf());
    c->CSSetUnorderedAccessViews(0,1,write_.GetAddressOf(),nullptr);
    c->Dispatch((side_+15)/16,(side_+15)/16,1);
    return output_.Get();
}

bool SunShadow::usable(ID3D11ShaderResourceView* v) noexcept {
    if(!v)return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC s{};
    v->GetDesc(&s);
    Ptr<ID3D11Resource> r;
    Ptr<ID3D11Texture2D> t;
    v->GetResource(&r);
    if(s.Format!=DXGI_FORMAT_R24_UNORM_X8_TYPELESS || s.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D ||
       s.Texture2D.MostDetailedMip || FAILED(r.As(&t)))return false;
    D3D11_TEXTURE2D_DESC d{};
    t->GetDesc(&d);
    return d.Format==DXGI_FORMAT_R24G8_TYPELESS && d.MipLevels==1 && d.ArraySize==1 && d.SampleDesc.Count==1 &&
        d.Width>=64 && d.Width<=8192 && d.Height>=64 && d.Height<=4096;
}

bool SunShadow::usableFar(ID3D11ShaderResourceView* v) noexcept {
    if(!v)return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC s{};
    v->GetDesc(&s);
    Ptr<ID3D11Resource> r;
    Ptr<ID3D11Texture2D> t;
    v->GetResource(&r);
    if(s.Format!=DXGI_FORMAT_R32G32_FLOAT || s.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D ||
       s.Texture2D.MostDetailedMip || FAILED(r.As(&t)))return false;
    D3D11_TEXTURE2D_DESC d{};
    t->GetDesc(&d);
    return d.Width==d.Height && d.Width>=farSide && d.Width<=4*farSide && d.Width%farSide==0 &&
        d.ArraySize==1 && d.SampleDesc.Count==1;
}

ID3D11Texture2D* SunShadow::convert(ID3D11DeviceContext* c,ID3D11ShaderResourceView* atlas,
                                     ID3D11ShaderResourceView* distant) noexcept {
    if(!c || !usable(atlas) || c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return nullptr;
    Ptr<ID3D11Device> device,owner;
    c->GetDevice(&device);
    atlas->GetDevice(&owner);
    Ptr<ID3D11DeviceContext1> ctx;
    if(device!=owner || FAILED(c->QueryInterface(IID_PPV_ARGS(&ctx))))return nullptr;
    Ptr<ID3D11Resource> r;
    Ptr<ID3D11Texture2D> t;
    atlas->GetResource(&r);
    r.As(&t);
    D3D11_TEXTURE2D_DESC d{};
    t->GetDesc(&d);
    const UINT smaller=part(d.Width);
    d.Width/=smaller;
    d.Height=d.Height/smaller+farSide;
    if(!usableFar(distant))distant=nullptr;
    if(output_)output_->GetDevice(owner.ReleaseAndGetAddressOf());
    if(!output_ || owner!=device || width_!=d.Width || height_!=d.Height) {
        *this=SunShadow{};
        UINT mask{};
        if(FAILED(device->CheckFormatSupport(DXGI_FORMAT_R16_UNORM,&mask)) ||
           !(mask&D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW))return nullptr;
        d.Format=DXGI_FORMAT_R16_UNORM;
        d.Usage=D3D11_USAGE_DEFAULT;
        d.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        d.CPUAccessFlags=d.MiscFlags=0;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&output_)) ||
           FAILED(device->CreateUnorderedAccessView(output_.Get(),nullptr,&write_)) ||
           FAILED(device->CreateComputeShader(hudProgram::sunShadow,sizeof(hudProgram::sunShadow),nullptr,&shader_))) {
            *this=SunShadow{};
            return nullptr;
        }
        width_=d.Width;height_=d.Height;
    }
    ComputeBindings restore(ctx.Get());
    c->CSSetShader(shader_.Get(),nullptr,0);
    ID3D11ShaderResourceView* maps[]{atlas,distant};
    c->CSSetShaderResources(0,2,maps);
    c->CSSetUnorderedAccessViews(0,1,write_.GetAddressOf(),nullptr);
    c->Dispatch((width_+15)/16,(height_+15)/16,1);
    return output_.Get();
}
} // namespace vr
