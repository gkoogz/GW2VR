#pragma once
#include "OverlayCapture.h"
#include "MatchedFrame.h"
#include <array>
#include <d3d11_1.h>

namespace vr {
// Multithreaded devices can record a separate command list. Single-threaded
// devices use an isolated context state on the game's own render thread.
// Bind the two private targets once in PostRender. Never issue an OM target
// change in the middle of the world pass, which can end scene capture.
class EffectLayer {
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext1> recorder_;
    ComPtr<ID3DDeviceContextState> privateState_[2];
    ComPtr<ID3D11Texture2D> color_,depth_;
    ComPtr<ID3D11RenderTargetView> linear_,srgb_;
    ComPtr<ID3D11DepthStencilView> dsv_;
    ComPtr<ID3D11DepthStencilState> depthWrite_;
    std::array<ComPtr<ID3D11BlendState>,5> blends_;
    FramePublisher publish_;
    UINT w_{},h_{};
    bool ready_{};
    template<class T,size_t N>
    static void release(T* (&items)[N]) noexcept {
        for(auto* p:items) if(p) p->Release();
    }
    struct Stage {
        static constexpr UINT cb=D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT;
        static constexpr UINT tex=D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT;
        static constexpr UINT sam=D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT;
        ID3D11Buffer* buffers[cb]{};
        UINT start[cb]{},size[cb]{};
        ID3D11ShaderResourceView* views[tex]{};
        ID3D11SamplerState* samplers[sam]{};
        void read(ID3D11DeviceContext1* src,bool pixel) {
            if(pixel) {
                src->PSGetConstantBuffers1(0,cb,buffers,start,size);
                src->PSGetShaderResources(0,tex,views);
                src->PSGetSamplers(0,sam,samplers);
            } else {
                src->VSGetConstantBuffers1(0,cb,buffers,start,size);
                src->VSGetShaderResources(0,tex,views);
                src->VSGetSamplers(0,sam,samplers);
            }
        }
        void bind(ID3D11DeviceContext1* dst,bool pixel) const {
            if(pixel) {
                dst->PSSetConstantBuffers1(0,cb,buffers,start,size);
                dst->PSSetShaderResources(0,tex,views);
                dst->PSSetSamplers(0,sam,samplers);
            } else {
                dst->VSSetConstantBuffers1(0,cb,buffers,start,size);
                dst->VSSetShaderResources(0,tex,views);
                dst->VSSetSamplers(0,sam,samplers);
            }
        }
        ~Stage(){release(buffers);release(views);release(samplers);}
    };
    struct Restore {
        ID3D11DeviceContext1* ctx;
        ComPtr<ID3DDeviceContextState> game;
        ~Restore() {
            if(!game) return;
            // Keep the private outputs bound, drop every reference to
            // game inputs before returning its original context state.
            constexpr UINT n=D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;
            ID3D11Buffer* none[n]{};UINT zero[n]{};
            ctx->IASetVertexBuffers(0,n,none,zero,zero);
            ctx->IASetIndexBuffer(nullptr,DXGI_FORMAT_UNKNOWN,0);
            ctx->IASetInputLayout(nullptr);
            ctx->VSSetShader(nullptr,nullptr,0);ctx->PSSetShader(nullptr,nullptr,0);
            Stage empty;
            empty.bind(ctx,false);empty.bind(ctx,true);
            ctx->RSSetState(nullptr);
            ctx->SwapDeviceContextState(game.Get(),nullptr);
        }
    };
    template<class Submit>
    bool mirror(ID3D11DeviceContext* c,const D3D11_VIEWPORT& vp,bool gamma,
                ID3D11BlendState* blend,Submit& draw) {
        ComPtr<ID3D11DeviceContext1> src;
        if(FAILED(c->QueryInterface(IID_PPV_ARGS(&src)))) return false;
        ComPtr<ID3D11VertexShader> vs;
        ComPtr<ID3D11PixelShader> ps;
        ComPtr<ID3D11GeometryShader> gs;
        ComPtr<ID3D11HullShader> hs;
        ComPtr<ID3D11DomainShader> ds;
        ComPtr<ID3D11Predicate> predicate;
        BOOL expected{};
        UINT v{},p{};
        c->VSGetShader(&vs,nullptr,&v);c->PSGetShader(&ps,nullptr,&p);
        c->GSGetShader(&gs,nullptr,nullptr);c->HSGetShader(&hs,nullptr,nullptr);
        c->DSGetShader(&ds,nullptr,nullptr);c->GetPredication(&predicate,&expected);
        if(!vs || !ps || gs || hs || ds || predicate || v || p) return false;
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        c->IAGetPrimitiveTopology(&topology);
        if(topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST &&
           topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP) return false;
        ComPtr<ID3D11InputLayout> layout;c->IAGetInputLayout(&layout);
        ComPtr<ID3D11Buffer> index;DXGI_FORMAT format{};UINT offset{};
        c->IAGetIndexBuffer(&index,&format,&offset);
        constexpr UINT n=D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;
        ID3D11Buffer* vertices[n]{};UINT strides[n]{},offsets[n]{};
        c->IAGetVertexBuffers(0,n,vertices,strides,offsets);
        Stage vertex,pixel;
        vertex.read(src.Get(),false);pixel.read(src.Get(),true);
        ComPtr<ID3D11RasterizerState> raster;c->RSGetState(&raster);
        UINT count=D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        D3D11_RECT rects[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
        c->RSGetScissorRects(&count,rects);
        Restore restore{src.Get(),{}};
        auto* dst=recorder_.Get();
        if(!dst) {
            dst=src.Get();
            dst->SwapDeviceContextState(privateState_[gamma].Get(),&restore.game);
            if(!restore.game) {release(vertices);return false;}
        }
        dst->IASetPrimitiveTopology(topology);dst->IASetInputLayout(layout.Get());
        dst->IASetVertexBuffers(0,n,vertices,strides,offsets);
        release(vertices);
        if(index) dst->IASetIndexBuffer(index.Get(),format,offset);
        dst->VSSetShader(vs.Get(),nullptr,0);dst->PSSetShader(ps.Get(),nullptr,0);
        vertex.bind(dst,false);pixel.bind(dst,true);
        dst->RSSetState(raster.Get());dst->RSSetViewports(1,&vp);
        if(count) dst->RSSetScissorRects(count,rects);
        if(recorder_) {
            auto* out=gamma?srgb_.Get():linear_.Get();
            dst->OMSetRenderTargets(1,&out,dsv_.Get());
            dst->OMSetDepthStencilState(depthWrite_.Get(),0);
        }
        dst->OMSetBlendState(blend,nullptr,~0u);
        draw(recorder_?static_cast<ID3D11DeviceContext*>(dst):c);
        return true;
    }
    bool init(ID3D11DeviceContext* ctx,ID3D11Device* dev,UINT w,UINT h) {
        if(device_.Get()==dev && w==w_ && h==h_) return ready_;
        *this={}; device_=dev;w_=w;h_=h;
        single=(dev->GetCreationFlags()&D3D11_CREATE_DEVICE_SINGLETHREADED)!=0;
        if(!single) {
            ComPtr<ID3D11DeviceContext> deferred;
            if(FAILED(result=dev->CreateDeferredContext(0,&deferred)) ||
               FAILED(result=deferred.As(&recorder_))) return false;
        }
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_B8G8R8A8_TYPELESS;d.BindFlags=D3D11_BIND_RENDER_TARGET;
        D3D11_RENDER_TARGET_VIEW_DESC r{};
        r.Format=DXGI_FORMAT_B8G8R8A8_UNORM;r.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
        if(FAILED(result=dev->CreateTexture2D(&d,nullptr,&color_)) ||
           FAILED(result=dev->CreateRenderTargetView(color_.Get(),&r,&linear_))) return false;
        r.Format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        if(FAILED(result=dev->CreateRenderTargetView(color_.Get(),&r,&srgb_))) return false;
        d.Format=DXGI_FORMAT_R32_TYPELESS;d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        D3D11_DEPTH_STENCIL_VIEW_DESC z{};
        z.Format=DXGI_FORMAT_D32_FLOAT;z.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
        D3D11_DEPTH_STENCIL_DESC test{};
        test.DepthEnable=TRUE;test.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
        test.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
        if(FAILED(result=dev->CreateTexture2D(&d,nullptr,&depth_)) ||
           FAILED(result=dev->CreateDepthStencilView(depth_.Get(),&z,&dsv_)) ||
           FAILED(result=dev->CreateDepthStencilState(&test,&depthWrite_))) return false;
        if(single) {
            ComPtr<ID3D11Device1> device;
            ComPtr<ID3D11DeviceContext1> dc;
            if(FAILED(result=dev->QueryInterface(IID_PPV_ARGS(&device))) ||
               FAILED(result=ctx->QueryInterface(IID_PPV_ARGS(&dc)))) return false;
            const auto level=dev->GetFeatureLevel();
            for(unsigned i=0;i<2;++i) {
                if(FAILED(result=device->CreateDeviceContextState(D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED,
                    &level,1,D3D11_SDK_VERSION,__uuidof(ID3D11Device),nullptr,&privateState_[i]))) return false;
                ComPtr<ID3DDeviceContextState> game;
                dc->SwapDeviceContextState(privateState_[i].Get(),&game);
                if(!game) {result=E_FAIL;return false;}
                auto* out=i?srgb_.Get():linear_.Get();
                dc->OMSetRenderTargets(1,&out,dsv_.Get());
                dc->OMSetDepthStencilState(depthWrite_.Get(),0);
                dc->SwapDeviceContextState(game.Get(),nullptr);
            }
        }
        ready_=true;return true;
    }
public:
    static bool readyForScene(size_t staged,unsigned transparent) {
        return staged>=transparent && staged-transparent>=32;
    }
    // The first blend can be interleaved with opaque terrain. Apply the
    // same scene qualification to a new run of depth-writing draws on
    // that colour target. Small interleaved batches do not split the pass.
    struct Background {
        uintptr_t target{};
        unsigned solids{};
        void begin(uintptr_t rt) noexcept {target=rt;solids=0;}
        void blended() noexcept {solids=0;}
        bool resumed(uintptr_t rt) noexcept {
            if(!target || target!=rt || !readyForScene(++solids,0)) return false;
            *this={};
            return true;
        }
    };
    unsigned seen{},draws{},solid{},added{},elements{};
    unsigned readOnly{},blendable{},eligible{};
    bool active{},single{};
    HRESULT result{};
    bool prepare(ID3D11DeviceContext* c,UINT w,UINT h) {
        if(!c || !w || !h || w>4096 || h>4096 || c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
        ComPtr<ID3D11Device> dev;c->GetDevice(&dev);
        return dev && init(c,dev.Get(),w,h);
    }
    void reset() noexcept {active=false;seen=draws=solid=added=elements=readOnly=blendable=eligible=0;}
    bool begin(ID3D11DeviceContext* c,UINT w,UINT h) {
        reset();
        if(!c || !w || !h || w>4096 || h>4096 || c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
        ComPtr<ID3D11Device> dev;c->GetDevice(&dev);
        if(!ready_ || dev!=device_ || w!=w_ || h!=h_) return false;
        const float clear[4]{};
        c->ClearRenderTargetView(linear_.Get(),clear);
        c->ClearDepthStencilView(dsv_.Get(),D3D11_CLEAR_DEPTH,1,0);
        active=true;return true;
    }
    bool publish(ID3D11DeviceContext* c,FrameInfo f,MatchedFrame& m) {
        active=false;
        return draws && publish_.capture(c,color_.Get(),depth_.Get(),f,m);
    }
    template<class Submit>
    bool copy(ID3D11DeviceContext* c,uint64_t count,Submit draw) {
        if(!active || count<3 || count>900000 || ++seen>2048 || draws>=96 || elements+count>1200000) return false;
        UINT n=1;
        D3D11_VIEWPORT v{};
        c->RSGetViewports(&n,&v);
        if(n!=1 || v.TopLeftX || v.TopLeftY || v.Width!=w_ || v.Height!=h_ || v.MinDepth!=0 || v.MaxDepth!=1) return false;
        ComPtr<ID3D11DepthStencilState> ds;
        UINT ref{};
        c->OMGetDepthStencilState(&ds,&ref);
        D3D11_DEPTH_STENCIL_DESC z{};
        if(ds) ds->GetDesc(&z);
        else {z.DepthEnable=TRUE;z.DepthFunc=D3D11_COMPARISON_LESS;z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;}
        if(!z.DepthEnable || z.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO ||
           (z.DepthFunc!=D3D11_COMPARISON_LESS_EQUAL && z.DepthFunc!=D3D11_COMPARISON_LESS)) return false;
        ++readOnly;
        if(z.StencilEnable && (z.FrontFace.StencilFunc!=D3D11_COMPARISON_ALWAYS ||
                              z.BackFace.StencilFunc!=D3D11_COMPARISON_ALWAYS)) return false;
        ComPtr<ID3D11BlendState> bs;
        UINT mask{};float factors[4]{};
        c->OMGetBlendState(&bs,factors,&mask);
        D3D11_BLEND_DESC b{};
        if(bs) bs->GetDesc(&b);
        else b.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        const auto& t=b.RenderTarget[0];
        unsigned layerKind=unsigned(OverlayCapture::mode(b,mask));
        if(!layerKind || layerKind>=blends_.size()) return false;
        ++blendable;
        ComPtr<ID3D11RenderTargetView> rt;
        ComPtr<ID3D11DepthStencilView> depth;
        c->OMGetRenderTargets(1,&rt,&depth);
        if(!rt || !depth) return false;
        D3D11_RENDER_TARGET_VIEW_DESC r{};rt->GetDesc(&r);
        const bool gamma=r.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || r.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        if(!gamma && r.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && r.Format!=DXGI_FORMAT_R8G8B8A8_UNORM) return false;
        if(r.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D || r.Texture2D.MipSlice) return false;
        // Exclude stream output, MRT and unordered writes. Never duplicate
        // a draw with side effects outside the two substituted targets.
        bool skip=false;
        ID3D11Buffer* streams[4]{}; c->SOGetTargets(4,streams);
        for(auto* s:streams) if(s){s->Release();skip=true;}
        ID3D11RenderTargetView* targets[8]{};c->OMGetRenderTargets(8,targets,nullptr);
        for(unsigned i=0;i<8;++i) if(targets[i]) {targets[i]->Release();skip|=i!=0;}
        ID3D11UnorderedAccessView* uav[8]{};
        c->OMGetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,0,8,uav);
        for(auto* u:uav) if(u){u->Release();skip=true;}
        if(skip) return false;
        ++eligible;
        if(!blends_[layerKind]) {
            D3D11_BLEND_DESC spec{};
            auto& a=spec.RenderTarget[0];
            a.BlendEnable=TRUE;
            a.SrcBlend=t.SrcBlend;
            a.DestBlend=t.DestBlend;
            const bool add=layerKind==3 || layerKind==4;
            a.SrcBlendAlpha=add?D3D11_BLEND_ZERO:D3D11_BLEND_ONE;
            a.DestBlendAlpha=add?D3D11_BLEND_ONE:D3D11_BLEND_INV_SRC_ALPHA;
            a.BlendOp=a.BlendOpAlpha=D3D11_BLEND_OP_ADD;
            a.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
            if(FAILED(result=device_->CreateBlendState(&spec,&blends_[layerKind]))) return false;
        }
        if(!mirror(c,v,gamma,blends_[layerKind].Get(),draw)) return false;
        if(recorder_) {
            ComPtr<ID3D11CommandList> effectCommands;
            if(FAILED(result=recorder_->FinishCommandList(FALSE,&effectCommands)) || !effectCommands) {
                recorder_.Reset();ready_=active=false;return false;
            }
            c->ExecuteCommandList(effectCommands.Get(),TRUE);
        }
        ++draws;elements+=unsigned(count);added+=layerKind==3 || layerKind==4;
        return true;
    }
};
}
