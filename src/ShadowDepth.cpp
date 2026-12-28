#include "ShadowDepth.h"
#include "ComputeBindings.h"
#include "HudPrograms.h"
#include <algorithm>
#include <utility>
#include <cmath>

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

SunShadow::Address SunShadow::address(ID3D11SamplerState* sampler) noexcept {
    D3D11_SAMPLER_DESC s{};
    if(sampler) sampler->GetDesc(&s);
    if(s.AddressU==s.AddressV) {
        if(s.AddressU==D3D11_TEXTURE_ADDRESS_WRAP) return Address::Wrap;
        if(s.AddressU==D3D11_TEXTURE_ADDRESS_CLAMP) return Address::Clamp;
    }
    return Address::LitOutside;
}

bool SunShadow::snapshot(ID3D11DeviceContext* c,ID3D11Buffer* source) noexcept {
    if(!source || !c || c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
    D3D11_BUFFER_DESC desc{};
    source->GetDesc(&desc);
    if(desc.ByteWidth!=projectorBytes || desc.BindFlags!=D3D11_BIND_CONSTANT_BUFFER) return false;
    Ptr<ID3D11Device> owner,device;
    source->GetDevice(&owner);
    c->GetDevice(&device);
    if(device!=owner) return false;
    owner.Reset();
    if(transform_) transform_->GetDevice(&owner);
    if(device!=owner) {
        D3D11_BUFFER_DESC copy{};
        copy.ByteWidth=projectorBytes;
        copy.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        copy.Usage=D3D11_USAGE_DEFAULT;
        if(FAILED(device->CreateBuffer(&copy,nullptr,transform_.ReleaseAndGetAddressOf()))) return false;
    }
    c->CopyResource(transform_.Get(),source);
    return true;
}

float SunShadow::projectedOffset(float translation,UINT dimension) noexcept {
    // Source sample 2*i + phase + .5 has to land at reduced centre i + .5.
    // The matrices translate by whole original texels. Use the low bit of
    // that integer, including for negative origins. Keep the old mapping
    // for any projection that does not have this property.
    const float position=translation*dimension;
    if(!dimension || !(std::abs(position)<8388608.f)) return translation;
    const float whole=std::round(position);
    if(std::abs(position-whole)>.0625f) return translation;
    const int phase=int(whole)&1;
    return translation+(.5f-phase)/dimension;
}

ID3D11Texture2D* SunShadow::convert(ID3D11DeviceContext* c,ID3D11ShaderResourceView* atlas,
                                     ID3D11ShaderResourceView* distant,bool haveProjection,bool* aligned) noexcept {
    if(aligned) *aligned=false;
    if(!c || c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return nullptr;
    if(!usable(atlas)) atlas=nullptr;
    if(!usableFar(distant)) distant=nullptr;
    if(!atlas && !distant) return nullptr;
    Ptr<ID3D11Device> device,owner;
    c->GetDevice(&device);
    Ptr<ID3D11DeviceContext1> ctx;
    if(FAILED(c->QueryInterface(IID_PPV_ARGS(&ctx)))) return nullptr;
    D3D11_TEXTURE2D_DESC d{};
    d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    bool lock=false;
    if(atlas) {
        atlas->GetDevice(owner.GetAddressOf());
        if(device!=owner) return nullptr;
        Ptr<ID3D11Resource> r;
        Ptr<ID3D11Texture2D> t;
        atlas->GetResource(&r);
        if(FAILED(r.As(&t))) return nullptr;
        D3D11_TEXTURE2D_DESC src{};t->GetDesc(&src);
        const UINT smaller=part(src.Width);
        d.Width=src.Width/smaller;d.Height=src.Height/smaller;
        if(smaller==2 && haveProjection && aligned && transform_ && !(src.Height&1) &&
           src.Width%src.Height==0 && src.Width/src.Height<=4) {
            transform_->GetDevice(owner.ReleaseAndGetAddressOf());
            lock=device==owner;
        }
    }
    const UINT nearColumns=d.Width;
    if(distant) {
        distant->GetDevice(owner.ReleaseAndGetAddressOf());
        if(device!=owner) return nullptr;
        d.Width=(std::max)(d.Width,2*farSide);
    }
    d.Height+=farSide;
    if(output_)output_->GetDevice(owner.ReleaseAndGetAddressOf());
    if(!output_ || owner!=device || width_!=d.Width || height_!=d.Height) {
        auto matrix=std::move(transform_);
        *this=SunShadow{};
        transform_=std::move(matrix);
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
    nearColumns_=nearColumns;
    ComputeBindings restore(ctx.Get());
    c->CSSetShader(shader_.Get(),nullptr,0);
    ID3D11Buffer* projection=lock?transform_.Get():nullptr;
    c->CSSetConstantBuffers(1,1,&projection);
    if(aligned) *aligned=lock;
    ID3D11ShaderResourceView* maps[]{atlas,distant};
    c->CSSetShaderResources(0,2,maps);
    c->CSSetUnorderedAccessViews(0,1,write_.GetAddressOf(),nullptr);
    c->Dispatch((width_+15)/16,(height_+15)/16,1);
    return output_.Get();
}
} // namespace vr
