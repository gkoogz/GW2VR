#pragma once
#include "View.h"
#include <algorithm>
#include <cmath>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdexcept>
#include <wrl/client.h>
#ifdef GW2VR_FIXED_SHADERS
#include "FixedStereoShaders.h"
#endif

namespace vr {
// A source-space glow belongs to the optics of the display, not to the
// wall behind a leaf. Each scene carries just one measured response texel.
// No spatial image, visibility decision or previous eye crosses that boundary.
class EyeBloom {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Target {
        Ptr<ID3D11UnorderedAccessView> out;
        Ptr<ID3D11ShaderResourceView> in;
        bool create(ID3D11Device* device,UINT w,UINT h,DXGI_FORMAT format) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.Format=format;d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
            Ptr<ID3D11Texture2D> texture;
            return SUCCEEDED(device->CreateTexture2D(&d,nullptr,&texture)) &&
                   SUCCEEDED(device->CreateUnorderedAccessView(texture.Get(),nullptr,&out)) &&
                   SUCCEEDED(device->CreateShaderResourceView(texture.Get(),nullptr,&in));
        }
    };
    struct Grid {
        Target energy,spread;
        UINT width{},height{};
        bool ensure(ID3D11Device* device,UINT w,UINT h) {
            if(w==width && h==height) return true;
            Grid next;
            if(!next.energy.create(device,w,h,DXGI_FORMAT_R16G16B16A16_FLOAT) ||
               !next.spread.create(device,w,h,DXGI_FORMAT_R16G16B16A16_FLOAT)) return false;
            next.width=w;next.height=h;
            *this=std::move(next);
            return true;
        }
    } game_,eye_[2];
    unsigned recent_{};
    Ptr<ID3D11ComputeShader> source_,emitter_,spread_,survey_,estimate_;
    Target counts_;
    static void dispatch(ID3D11DeviceContext* c,ID3D11ComputeShader* shader,ID3D11ShaderResourceView* src,
                         Target& dst,UINT x,UINT y) {
        c->CSSetShader(shader,nullptr,0);
        c->CSSetShaderResources(0,1,&src);
        c->CSSetUnorderedAccessViews(0,1,dst.out.GetAddressOf(),nullptr);
        c->Dispatch(x,y,1);
        ID3D11UnorderedAccessView* none=nullptr;
        c->CSSetUnorderedAccessViews(0,1,&none,nullptr);
    }
    void field(ID3D11DeviceContext* c,ID3D11SamplerState* linear,ID3D11ShaderResourceView* src,
               Grid& grid,ID3D11ShaderResourceView* gain) {
        c->CSSetSamplers(0,1,&linear);
        if(gain) c->CSSetShaderResources(4,1,&gain);
        dispatch(c,gain?emitter_.Get():source_.Get(),src,grid.energy,(grid.width+7)/8,(grid.height+7)/8);
        dispatch(c,spread_.Get(),grid.energy.in.Get(),grid.spread,(grid.width+15)/16,(grid.height+15)/16);
    }
    static void release(ID3D11DeviceContext* c) {
        ID3D11ShaderResourceView* none[5]{};
        ID3D11SamplerState* empty=nullptr;
        c->CSSetSamplers(0,1,&empty);
        c->CSSetShaderResources(0,5,none);
        c->CSSetShader(nullptr,nullptr,0);
    }
    // The reduced field has a standard deviation of about 1.58 cells,
    // including the integration and reconstruction footprints. Fix that
    // footprint in tangent space as the headset resolution changes.
    static UINT cells(float n) {
        return UINT(std::clamp(n+.5f,48.f,512.f));
    }
public:
    static Ptr<ID3DBlob> compile(const char* entry,const char* target) {
#ifdef GW2VR_FIXED_SHADERS
        return baked::eyeBloom(entry,target);
#else
        static constexpr char code[]=
#include "EyeBloom.hlsli"
        ;
        Ptr<ID3DBlob> shader,error;
        if(FAILED(D3DCompile(code,sizeof(code)-1,"EyeBloom",nullptr,nullptr,entry,target,
                D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&shader,&error)))
            throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"Optical light");
        return shader;
#endif
    }
    void init(ID3D11Device* device) noexcept {
        *this={};
        if(!device) return;
        auto build=[&](const char* entry,Ptr<ID3D11ComputeShader>& dest) {
            auto code=compile(entry,"cs_5_0");
            return SUCCEEDED(device->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&dest));
        };
        try {
            if(build("gameLight",source_) && build("eyeLight",emitter_) &&
               build("spreadLight",spread_) && build("surveySpread",survey_) &&
               build("detectSpread",estimate_) && counts_.create(device,768,6,DXGI_FORMAT_R32_SINT)) return;
        } catch(...) {}
        *this={};
    }
    ID3D11ShaderResourceView* measure(ID3D11Device* device,ID3D11DeviceContext* c,ID3D11SamplerState* linear,
                                     UINT w,UINT h,ID3D11ShaderResourceView* before,ID3D11ShaderResourceView* after,
                                     ID3D11ShaderResourceView* world,Ptr<ID3D11ShaderResourceView>& gain) {
        gain.Reset();
        if(!estimate_ || !before || !after || !world || w<96 || h<64) return nullptr;
        Target measured;
        const auto width=cells(180.f*w/h);
        if(!game_.ensure(device,width,180) ||
           !measured.create(device,1,1,DXGI_FORMAT_R32G32B32A32_FLOAT)) return nullptr;
        field(c,linear,after,game_,nullptr);
        ID3D11ShaderResourceView* views[]{after,world,before};
        c->CSSetShaderResources(1,3,views);
        const UINT zero[4]{};
        c->ClearUnorderedAccessViewUint(counts_.out.Get(),zero);
        dispatch(c,survey_.Get(),game_.spread.in.Get(),counts_,1,96);
        dispatch(c,estimate_.Get(),counts_.in.Get(),measured,1,1);
        release(c);
        gain=std::move(measured.in);
        return game_.spread.in.Get();
    }
    ID3D11ShaderResourceView* render(ID3D11Device* device,ID3D11DeviceContext* c,ID3D11SamplerState* linear,
                                    const Eye& eye,Lens lens,ID3D11ShaderResourceView* scene,
                                    ID3D11ShaderResourceView* gain) {
        if(!estimate_ || !gain || !scene) return nullptr;
        const float x=eye.right-eye.left,y=eye.up-eye.down;
        if(!std::isfinite(x) || !std::isfinite(y) || !(x>0 && y>0)) return nullptr;
        float density=lens.valid() && std::isfinite(lens.tanY) ? 90.f/lens.tanY : 128.f;
        UINT w=cells(density*x),h=cells(density*y);
        // Use either eye's reusable field. A headset with asymmetric
        // view extents never oscillates between two allocations per pair.
        unsigned i=recent_;
        if(eye_[i].width!=w || eye_[i].height!=h) i^=1;
        auto& grid=eye_[i];
        if(!grid.ensure(device,w,h)) return nullptr;
        recent_=i;
        field(c,linear,scene,grid,gain);
        release(c);
        return grid.spread.in.Get();
    }
};
} // namespace vr
