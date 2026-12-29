#pragma once
#if !defined(GW2VR_MOTION_AUDIT) || !defined(GW2VR_TEST_LIGHT_CARRY)
#error "For the opt-in motion host only"
#endif
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <cstdint>
#include <cstring>
#include <utility>
#include "MotionCarryShaders.h"
#include "MotionLayers.h"

namespace vr::audit::motion {
// One private allocation per renderer, reused in command order between
// the eyes. A fresh D16 clear and the writer's exact 1/3 code authorize
// reads in just that eye. No outstanding pixel depends on the next draw.
class LightCarry {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Programs {
        Ptr<ID3D11PixelShader> writer,combined,opaque;
        Ptr<IDXGIAdapter3> adapter;
        Ptr<ID3D11Query> finished;
    } programs_;
    Ptr<ID3D11ShaderResourceView> read_;
    Ptr<ID3D11UnorderedAccessView> write_;
    // The byte gauge belongs to this resource, including its retirement
    // period. Both LitStereo reset by move assignment and destruction of
    // the worker release the charge. A cursor-only renderer contributes 0.
    struct Charge {
        UINT bytes{};
        Charge()=default;
        Charge(Charge&& other) noexcept : bytes(std::exchange(other.bytes,0u)) {}
        Charge& operator=(Charge&& other) noexcept {
            if(this!=&other) {
                set(0);
                bytes=std::exchange(other.bytes,0u);
            }
            return *this;
        }
        void set(UINT value) noexcept {
            if(value>bytes)carryBytes.fetch_add(value-bytes,std::memory_order_relaxed);
            if(value<bytes)carryBytes.fetch_sub(bytes-value,std::memory_order_relaxed);
            bytes=value;
        }
        ~Charge(){set(0);}
    } charge_;
    UINT w_{},h_{},retry_{};
    bool draining_{},left_{},single_{};
    static constexpr uint64_t limit=160ull*1024*1024;
    static constexpr auto format=DXGI_FORMAT_R32G32B32A32_UINT;
    static bool load(ID3D11Device* device,const char* name,Ptr<ID3D11PixelShader>& ps) {
        auto blob=baked::motionCarry(name,"ps_5_0");
        return blob && blob->GetBufferSize() &&
               SUCCEEDED(device->CreatePixelShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&ps)) && ps;
    }
    bool programs(ID3D11Device* device) noexcept {
        if(programs_.writer)return true;
        // Publish only a complete shader family. A disabled bake returns
        // empty blobs, and the stock programs remain installed.
        try {
            Programs p;
            Ptr<IDXGIDevice> dx;
            Ptr<IDXGIAdapter> adapter;
            D3D11_QUERY_DESC query{D3D11_QUERY_EVENT};
            constexpr UINT needed=D3D11_FORMAT_SUPPORT_TEXTURE2D | D3D11_FORMAT_SUPPORT_SHADER_LOAD |
                                  D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW;
            UINT support{};
            D3D11_FEATURE_DATA_FORMAT_SUPPORT2 extra{format};
            if(device->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0 ||
               FAILED(device->CheckFormatSupport(format,&support)) || (support&needed)!=needed ||
               FAILED(device->CheckFeatureSupport(D3D11_FEATURE_FORMAT_SUPPORT2,&extra,sizeof extra)) ||
               !(extra.OutFormatSupport2&D3D11_FORMAT_SUPPORT2_UAV_TYPED_STORE) ||
               FAILED(device->QueryInterface(IID_PPV_ARGS(&dx))) || FAILED(dx->GetAdapter(&adapter)) ||
               FAILED(adapter.As(&p.adapter)) || FAILED(device->CreateQuery(&query,&p.finished)) ||
               !load(device,"writer",p.writer) || !load(device,"read",p.combined) || !load(device,"readOpaque",p.opaque))
                return false;
            programs_=std::move(p);
            return true;
        } catch(...) {return false;}
    }
    void retire(ID3D11DeviceContext* ctx) noexcept {
        if(!write_)return;
        // Drop both views immediately. Do not allocate a different size
        // while the prior allocation could still be in flight.
        ctx->End(programs_.finished.Get());
        draining_=true;
        write_.Reset();read_.Reset();
        w_=h_=0;
    }
    bool space(ID3D11Device* device,ID3D11DeviceContext* ctx,UINT w,UINT h) noexcept {
        if(draining_ || !w || !h || w>D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
           h>D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)return false;
        // Charge complete aligned rows and 64 KiB pages. DXGI supplies
        // the separate current process budget, including other work.
        const uint64_t row=(uint64_t(w)*16+255)&~255ull;
        const uint64_t bytes=(row*h+65535)&~65535ull;
        if(bytes>limit || !programs(device))return false;
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        constexpr uint64_t headroom=64ull*1024*1024;
        if(FAILED(programs_.adapter->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&info)) ||
           info.CurrentUsage>=info.Budget || info.Budget-info.CurrentUsage<headroom+(write_?0:bytes)) {
            retire(ctx);
            return false;
        }
        if(write_)return w_==w && h_==h;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=format;d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
        Ptr<ID3D11Texture2D> image;
        Ptr<ID3D11ShaderResourceView> view;
        Ptr<ID3D11UnorderedAccessView> output;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&image)) ||
           FAILED(device->CreateShaderResourceView(image.Get(),nullptr,&view)) ||
           FAILED(device->CreateUnorderedAccessView(image.Get(),nullptr,&output)))return false;
        read_=std::move(view);write_=std::move(output);
        w_=w;h_=h;charge_.set(UINT(bytes));
        return true;
    }
public:
    bool begin(ID3D11DeviceContext* ctx,UINT w,UINT h,UINT eye) noexcept {
        // A paired reference render must neither arm nor disturb a trial.
        // Keep the physical eye for all rendering. Only the allocation
        // and retry sequence uses the sequence of active trial eyes.
        if(controlEye)return false;
        const bool matched=matchedLight.load(std::memory_order_relaxed);
        if(matched && eye!=1)return false;
        single_=matched;
        const UINT activeEye=single_?0u:eye;
        const bool requested=carryLightPilot.load(std::memory_order_relaxed);
        if(!requested || w_!=w || h_!=h)retire(ctx);
        if(draining_ && ctx->GetData(programs_.finished.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK) {
            draining_=false;charge_.set(0);
        }
        if(!activeEye)left_=false;
        if(!requested) {
            left_=false;retry_=0;
            return false;
        }
        if(!activeEye && retry_)--retry_;
        return true;
    }
    // Call only at the usual first draw with the existing ALWAYS/write
    // D16 state, ordinary edge blend and full eye VS already bound.
    bool draw(ID3D11Device* device,ID3D11DeviceContext* ctx,const D3D11_VIEWPORT& viewport,
              ID3D11BlendState* blend,ID3D11DepthStencilState* equal,ID3D11PixelShader* usual,
              UINT w,UINT h,UINT eye,bool opaque) noexcept {
        carryEligible.fetch_add(1,std::memory_order_relaxed);
        const UINT activeEye=single_?0u:eye;
        const bool resume=activeEye==1 && left_ && w==w_ && h==h_;
        left_=false;
        if(retry_ || (activeEye && !resume) || !usual || !blend || !equal ||
           ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE || (!activeEye && !space(device,ctx,w,h))) {
            if(!activeEye && !retry_ && !draining_)retry_=120;
            carryFailed.fetch_add(1,std::memory_order_relaxed);
            return false;
        }
        // These are private, reflected shader slots. Respect another
        // observer if it already bound either one. Do all checks before
        // the first write. No allocation or compilation between draws.
        Ptr<ID3D11ShaderResourceView> oldRead;
        Ptr<ID3D11UnorderedAccessView> oldWrite;
        Ptr<ID3D11BlendState> actual;
        float factors[4]{};UINT samples{};
        ctx->OMGetBlendState(&actual,factors,&samples);
        ctx->OMGetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,4,1,&oldWrite);
        ctx->PSGetShaderResources(124,1,&oldRead);
        if(actual.Get()!=blend || samples!=~0u || oldWrite || oldRead || !read_ || !write_) {
            carryFailed.fetch_add(1,std::memory_order_relaxed);
            return false;
        }
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL,
                                  nullptr,nullptr,4,1,write_.GetAddressOf(),nullptr);
        ctx->PSSetShader(programs_.writer.Get(),nullptr,0);
        ctx->Draw(3,0);
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL,
                                  nullptr,nullptr,4,1,oldWrite.GetAddressOf(),nullptr);
        ctx->OMSetDepthStencilState(equal,0);
        auto part=viewport;
        part.MinDepth=21845.f/65535.f; // both fullscreen vertices and pixel centres keep xy
        ctx->RSSetViewports(1,&part);
        ctx->PSSetShaderResources(124,1,read_.GetAddressOf());
        ctx->PSSetShader(opaque?programs_.opaque.Get():programs_.combined.Get(),nullptr,0);
        ctx->Draw(3,0);
        ctx->PSSetShaderResources(124,1,oldRead.GetAddressOf());
        ctx->PSSetShader(usual,nullptr,0);
        ctx->RSSetViewports(1,&viewport);
        left_=!single_ && !activeEye;
        (opaque?carryOpaque:carryGeneral).fetch_add(1,std::memory_order_relaxed);
        return true;
    }
};
} // namespace vr::audit::motion
