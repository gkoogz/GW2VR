#pragma once
#include "SceneryTime.h"
#include "PlainView.h"
#include <d3dcompiler.h>
#include <atomic>
#include <cstring>
#include <string>
#include <stdexcept>
#ifdef GW2VR_FIXED_SHADERS
#include "FixedStereoShaders.h"
#endif

namespace vr::scenery {
struct LightCounts {
    std::atomic<unsigned> recorded{},reprojected{},paused{},bypassed{},residentMiB{};
    // Keep the numerator and count in one exchange. Render and menu
    // threads can otherwise split a sample between adjacent reports.
    std::atomic<uint64_t> probes{};
    static unsigned count(uint64_t word) noexcept {return unsigned(word>>32);}
    static int coverage(uint64_t word) noexcept {return count(word)?int(unsigned(word)/count(word)):-1;}
};
inline LightCounts lightCounts;

class SceneryLight {
public:
    // This cache is nested inside eye lighting. A rejected pixel immediately
    // runs the full shader without rebinding its patterns, directions or
    // optical inputs. Keep this range private. BakeStereo checks the compiled
    // eye programs as well as the cache programs against this contract.
    static constexpr UINT firstView=60,viewCount=3,bufferSlot=12;
    static_assert(firstView+viewCount<=D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT);
    struct Request {
        LightingRate rate=LightingRate::EveryFrame;
        uint64_t clock{},generation{};
        bool paused{};
    };
    struct Work {
        LightPlan plan{};
        LightKey key{};
        unsigned side{};
        bool record() const noexcept {return plan.action==LightPlan::Action::Record;}
    };
    static ComPtr<ID3DBlob> compile(const char* name,const char* profile) {
#ifdef GW2VR_FIXED_SHADERS
        return baked::sceneryLight(name,profile);
#else
        static constexpr char shader[]=
#include "SceneryLight.hlsli"
        ;
        const auto slot=[](const char* kind,UINT n){return std::string(kind)+std::to_string(n);};
        const auto colour=slot("t",firstView),depth=slot("t",firstView+1),plain=slot("t",firstView+2),
                   constants=slot("b",bufferSlot);
        const D3D_SHADER_MACRO bindings[]={{"OLD_COLOUR",colour.c_str()},{"OLD_RANGE",depth.c_str()},
            {"OLD_PLAIN",plain.c_str()},{"SCENERY_BUFFER",constants.c_str()},{nullptr,nullptr}};
        ComPtr<ID3DBlob> bytes,error;
        if(FAILED(D3DCompile(shader,sizeof(shader)-1,"SceneryLight",bindings,nullptr,name,profile,
                            D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&bytes,&error)))
            throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"Scenery light");
        return bytes;
#endif
    }
private:
    struct Parameters {
        float axes[3][4]{},lens[4]{},uv[4]{},size[4]{},rotation[4]{},eye[4]{},water[4]{};
        float nearest{};
        UINT recovery{},identical{},spare{};
    };
    static_assert(sizeof(Parameters)==10*16);
    struct Picture {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> view;
        ComPtr<ID3D11RenderTargetView> target;
        bool make(ID3D11Device* device,UINT w,UINT h,DXGI_FORMAT fmt,bool write) noexcept {
            if(write && (fmt==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || fmt==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB))
                return makeLightMaterial(device,w,h,fmt,texture,view,target);
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Format=fmt;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|(write?D3D11_BIND_RENDER_TARGET:0);
            return SUCCEEDED(device->CreateTexture2D(&d,nullptr,&texture)) &&
                   SUCCEEDED(device->CreateShaderResourceView(texture.Get(),nullptr,&view)) &&
                   (!write || SUCCEEDED(device->CreateRenderTargetView(texture.Get(),nullptr,&target)));
        }
    };
    struct Side {
        LightKey key{};
        Picture colour,depth,plain;
    } sides_[2];
    struct SampleCount {
        ComPtr<ID3D11Query> query;
        uint64_t size{},next{};
        bool pending{};
    } sample_;
    ComPtr<ID3D11PixelShader> record_,read_;
    ComPtr<ID3D11BlendState> live_,static_;
    ComPtr<ID3D11Buffer> constants_;
    UINT width_{},height_{};
    DXGI_FORMAT format_=DXGI_FORMAT_UNKNOWN;
    uint64_t retry_{};
    LightingRate rate_{};
    bool programs(ID3D11Device* device) noexcept {
        if(constants_) return true;
        try {
            auto make=[&](const char* name,ComPtr<ID3D11PixelShader>& ps) {
                auto code=compile(name,"ps_5_0");
                return SUCCEEDED(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,
                                                          ps.ReleaseAndGetAddressOf()));
            };
            if(!make("recordScenery",record_) || !make("readScenery",read_)) return false;
            // Opaque RGB is left intact. A moving fragment which passes the
            // shader's alpha test and the eye's depth test writes zero to
            // the private material's spare alpha, irrespective of pose ID.
            D3D11_BLEND_DESC blend{};
            auto& b=blend.RenderTarget[0];
            b.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED|D3D11_COLOR_WRITE_ENABLE_GREEN|
                                    D3D11_COLOR_WRITE_ENABLE_BLUE;
            if(FAILED(device->CreateBlendState(&blend,static_.ReleaseAndGetAddressOf()))) return false;
            b.BlendEnable=TRUE;b.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
            b.SrcBlend=D3D11_BLEND_ONE;b.DestBlend=D3D11_BLEND_ZERO;
            b.SrcBlendAlpha=b.DestBlendAlpha=D3D11_BLEND_ZERO;
            b.BlendOp=b.BlendOpAlpha=D3D11_BLEND_OP_ADD;
            if(FAILED(device->CreateBlendState(&blend,live_.ReleaseAndGetAddressOf()))) return false;
            D3D11_BUFFER_DESC d{};
            d.ByteWidth=sizeof(Parameters);d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            return SUCCEEDED(device->CreateBuffer(&d,nullptr,constants_.ReleaseAndGetAddressOf()));
        } catch(...) {return false;}
    }
    bool reserve(ID3D11Device* device,UINT w,UINT h,DXGI_FORMAT fmt,uint64_t now) noexcept {
        if(width_==w && height_==h && format_==fmt) return true;
        release();
        if(!LightSchedule::fits(w,h) || now<retry_ || (fmt!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB &&
           fmt!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)) return false;
        for(auto& s:sides_) {
            if(!s.colour.make(device,w,h,fmt,false) || !s.plain.make(device,w,h,fmt,true) ||
               !s.depth.make(device,w,h,DXGI_FORMAT_R32_FLOAT,true)) {
                release();retry_=now+10000;return false;
            }
        }
        width_=w;height_=h;format_=fmt;
        lightCounts.residentMiB.store(unsigned(LightSchedule::bytes(w,h)>>20),std::memory_order_relaxed);
        return true;
    }
    // Occlusion queries count accepted pixels, not attempted draws. Poll
    // a single old result, never flush or wait for the display device.
    ID3D11Query* sample(ID3D11DeviceContext* ctx,uint64_t now) noexcept {
        auto& q=sample_;
        if(q.pending) {
            UINT64 pixels{};
            const HRESULT hr=ctx->GetData(q.query.Get(),&pixels,sizeof pixels,D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if(hr==S_FALSE) return nullptr;
            q.pending=false;
            if(hr==S_OK && q.size && pixels<=q.size) {
                lightCounts.probes.fetch_add((1ull<<32)+1000*pixels/q.size,std::memory_order_relaxed);
            }
        }
        if(now<q.next) return nullptr;
        q.next=now+337+now%137; // vary phase against regularly spaced scenes
        if(!q.query) {
            ComPtr<ID3D11Device> device;
            ctx->GetDevice(&device);
            const D3D11_QUERY_DESC d{D3D11_QUERY_OCCLUSION};
            if(FAILED(device->CreateQuery(&d,&q.query))) return nullptr;
        }
        q.size=uint64_t(width_)*height_;q.pending=true;
        return q.query.Get();
    }
public:
    void invalidate() noexcept {
        for(auto& s:sides_) s.key={};
    }
    void release() noexcept {
        if(!width_ && !sides_[0].colour.texture) return;
        for(auto& s:sides_) s={};
        sample_={};
        width_=height_=0;format_=DXGI_FORMAT_UNKNOWN;
        lightCounts.residentMiB.store(0,std::memory_order_relaxed);
    }
    SurfaceMask begin(ID3D11Device* device,Request r,UINT w,UINT h) noexcept {
        if(r.rate!=rate_) {invalidate();sample_={};rate_=r.rate;}
        if(!device || r.rate==LightingRate::EveryFrame || !LightSchedule::fits(w,h)) {
            release();return {};
        }
        if(r.paused) {invalidate();return {};}
        if(r.clock<retry_) return {};
        if(!programs(device)) {retry_=r.clock+10000;return {};}
        return {static_.Get(),live_.Get()};
    }
    Work plan(ID3D11Device* device,ID3D11DeviceContext* ctx,const FrameInfo& f,const Eye& eye,
              unsigned side,Request r,UINT w,UINT h,DXGI_FORMAT format,unsigned path,
              const float* up,bool recovery) noexcept {
        if(side>1 || r.rate==LightingRate::EveryFrame || r.paused) return {};
        // A stereo pair shares an allocation policy. If the two eyes
        // disagree about size or format, don't reallocate on every eye.
        if(side==1 && width_ && (width_!=w || height_!=h || format_!=format)) {
            release();retry_=r.clock+10000;return {};
        }
        if(!begin(device,r,w,h) || !reserve(device,w,h,format,r.clock)) {
            if(!side) ++lightCounts.bypassed;
            return {};
        }
        auto& old=sides_[side].key;
        const auto key=LightKey::at(f,eye,r.clock,path,r.generation);
        const auto decision=LightSchedule::plan(r.rate,old,key);
        if(decision.action==LightPlan::Action::Direct) {
            old={};
            if(!side) ++lightCounts.bypassed;
            return {};
        }
        const float dx=eye.right-eye.left,dy=eye.down-eye.up;
        Parameters p{};
        std::memcpy(p.axes,decision.axes,sizeof p.axes);
        std::memcpy(p.rotation,eye.orientation,sizeof p.rotation);
        std::memcpy(p.eye,eye.position,sizeof eye.position);
        std::memcpy(p.water,up,sizeof(float)*3);
        p.water[3]=f.camera.position[1];
        p.lens[0]=eye.left;p.lens[1]=eye.up;p.lens[2]=dx;p.lens[3]=dy;
        p.uv[0]=1/dx;p.uv[1]=1/dy;p.uv[2]=-eye.left/dx;p.uv[3]=-eye.up/dy;
        p.size[0]=float(w);p.size[1]=float(h);p.size[2]=1.f/w;p.size[3]=1.f/h;
        p.recovery=recovery;p.identical=decision.identical;
        p.nearest=decision.nearest;
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&p,0,0);
        return {decision,key,side};
    }
    template<class Draw> void read(ID3D11DeviceContext* ctx,const Work& work,Draw&& draw) noexcept {
        const auto& s=sides_[work.side];
        ID3D11ShaderResourceView* views[viewCount]{s.colour.view.Get(),s.depth.view.Get(),s.plain.view.Get()};
        ctx->PSSetShaderResources(firstView,viewCount,views);
        ctx->PSSetConstantBuffers(bufferSlot,1,constants_.GetAddressOf());
        ctx->PSSetShader(read_.Get(),nullptr,0);
        auto* query=work.side?nullptr:sample(ctx,work.key.clock);
        if(query) ctx->Begin(query);
        draw();
        if(query) ctx->End(query);
        ID3D11ShaderResourceView* none[viewCount]{};
        ID3D11Buffer* blank=nullptr;
        ctx->PSSetShaderResources(firstView,viewCount,none);
        ctx->PSSetConstantBuffers(bufferSlot,1,&blank);
        if(!work.side) ++lightCounts.reprojected;
    }
    template<class Draw> void record(ID3D11DeviceContext* ctx,const Work& work,ID3D11Resource* colour,
                                     ComPtr<ID3D11Texture2D>& material,ComPtr<ID3D11ShaderResourceView>& view,
                                     ComPtr<ID3D11RenderTargetView>& target,bool cropped,Draw&& draw) noexcept {
        auto& s=sides_[work.side];
        // A cropped key must never advertise support in its untouched rim.
        constexpr float blank[4]{};
        if(cropped) ctx->ClearRenderTargetView(s.depth.target.Get(),blank);
        ctx->OMSetRenderTargets(1,s.depth.target.GetAddressOf(),nullptr);
        ctx->CopySubresourceRegion(s.colour.texture.Get(),0,0,0,0,colour,0,nullptr);
        ctx->PSSetShaderResources(firstView,1,s.colour.view.GetAddressOf());
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        ctx->PSSetConstantBuffers(bufferSlot,1,constants_.GetAddressOf());
        ctx->PSSetShader(record_.Get(),nullptr,0);
        draw();
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ID3D11Buffer* none=nullptr;
        ctx->PSSetConstantBuffers(bufferSlot,1,&none);
        ID3D11ShaderResourceView* unbound=nullptr;
        ctx->PSSetShaderResources(firstView,1,&unbound);
        // Donate the existing plain-material copy rather than reading or
        // duplicating it. t10 still points to that resource for pose repair.
        s.plain.texture.Swap(material);
        s.plain.view.Swap(view);
        s.plain.target.Swap(target);
        s.key=work.key;
        if(!work.side) ++lightCounts.recorded;
    }
};
} // namespace vr::scenery
