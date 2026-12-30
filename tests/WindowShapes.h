#pragma once
#ifndef GW2VR_TEST_WINDOW_SHAPES
#error "Shape observer is a local motion-host diagnostic"
#endif
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <mutex>
#include <d3d11.h>
#include <wrl/client.h>

namespace vr::audit {
// Sparse numeric samples from BEFORE_WINDOWS through UI_FINISHED. No screen,
// strings, atlas contents, texture bytes, pointer values or input events.
// Issue buffer copies into a fixed staging buffer. Never wait for the GPU.
class WindowShapes {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    static constexpr UINT capacity=768,step=512;
    static inline thread_local ID3D11DeviceContext* inside_{};
    struct Row {
        unsigned kind,n,stride,vb,cb,ps,prog,w,h,format,ink,rt,tw,th,scissor,blend;
        RECT rect{};
        D3D11_VIEWPORT port{};
    } rows_[capacity]{};
    std::atomic<bool> armed_{};
    std::mutex gate_;
    Ptr<ID3D11Buffer> staging_;
    Ptr<ID3D11DeviceContext> context_;
    FILE* file_{};
    unsigned left_{},count_{},lost_{},tick_{},serial_{},inflight_{};
    bool writing_{},closed_{};
    uintptr_t ids_[2048]{};
    unsigned token(const void* ref) noexcept {
        if(!ref)return 0;
        auto v=uintptr_t(ref);
        auto i=unsigned(v>>6)%2048;
        for(unsigned k=0;k<512;k++,i=(i+1)%2048)
            if(!ids_[i] || ids_[i]==v){ids_[i]=v;return i+1;}
        return 2049;
    }
    template<class... Args> void write(const char* fmt,Args... args) noexcept {
        if(!file_ || left_<560)return;
        char line[512]{};
        const int n=std::snprintf(line,sizeof(line),fmt,args...);
        if(n>0 && n<int(sizeof(line)) && std::fwrite(line,1,n,file_)==unsigned(n))left_-=unsigned(n)+1;
        else left_=0;
    }
    void submit() noexcept {
        if(!writing_)return;
        D3D11_MAPPED_SUBRESOURCE map{};
        if(count_ && FAILED(context_->Map(staging_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&map)))return;
        writing_=false;
        write("F %u %u %u %u %u\n",inflight_,tick_,count_,lost_,unsigned(closed_));
        for(unsigned i=0;i<count_ && left_>=560;++i) {
            const Row& r=rows_[i];
            auto v=reinterpret_cast<const float*>(static_cast<const char*>(map.pData)+i*step);
            auto at=[&](unsigned j)->double{return r.cb>=4*(j+1) && r.cb<=step &&
                std::isfinite(v[j]) && std::abs(v[j])<=100000 ? v[j]:0;};
            write("D %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %ld %ld %ld %ld "
                "%.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g "
                "%.7g %.7g %.7g %.7g\n",
                r.kind,r.n,r.stride,r.vb,r.cb,r.ps,r.prog,r.w,r.h,r.format,r.ink,r.rt,r.tw,r.th,r.scissor,r.blend,
                r.rect.left,r.rect.top,r.rect.right,r.rect.bottom,at(0),at(3),at(5),at(7),at(16),at(19),at(21),
                at(23),at(32),at(35),at(37),at(39),at(40),at(41),
                r.port.TopLeftX,r.port.TopLeftY,r.port.Width,r.port.Height);
        }
        if(count_)context_->Unmap(staging_.Get(),0);
        std::fflush(file_);
    }
public:
    static constexpr unsigned budget=12u<<20;
    bool begin(const char* name) noexcept {
        std::lock_guard<std::mutex> lock(gate_);
        if(file_ || fopen_s(&file_,name,"wbx") || !file_)return false;
        left_=budget;
        serial_=0;
        write("window-shapes-v1\n");
        armed_=true;
        return true;
    }
    void close() noexcept {
        armed_=false;
        std::lock_guard<std::mutex> lock(gate_);
        if(file_) {
            write("end %u %u\n",serial_,unsigned(writing_));
            std::fclose(file_);file_=nullptr;
        }
        context_.Reset();staging_.Reset();writing_=false;
    }
    void boundary(ID3D11DeviceContext* c,unsigned moment,bool map) noexcept {
        if(!armed_) {inside_=nullptr;return;}
        if(moment!=4 && moment!=5 && !inside_)return;
        std::lock_guard<std::mutex> lock(gate_);
        if(inside_ && c==inside_ && moment==5 && !map)closed_=true;
        inside_=nullptr;
        if(!file_ || !c || map || moment!=4 || left_<560)return;
        unsigned now=GetTickCount();
        if(serial_ && now-tick_<260)return;
        if(c!=context_.Get()){
            context_=c;staging_.Reset();writing_=false;
        }
        if(!staging_){
            Ptr<ID3D11Device> d;c->GetDevice(&d);
            D3D11_BUFFER_DESC b{};b.ByteWidth=step*capacity;b.Usage=D3D11_USAGE_STAGING;
            b.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(!d || FAILED(d->CreateBuffer(&b,nullptr,&staging_)))return;
        }
        submit();
        if(writing_ || left_<560 || serial_>=136)return;
        count_=lost_=0;
        std::fill_n(ids_,2048,uintptr_t{});
        inflight_=++serial_;tick_=now;
        closed_=false;writing_=true;inside_=c;
    }
    void draw(ID3D11DeviceContext* c,unsigned kind,unsigned n) noexcept {
        if(!inside_ || c!=inside_ || !armed_)return;
        std::lock_guard<std::mutex> lock(gate_);
        if(!writing_ || c!=context_.Get() || !file_)return;
        if(count_>=capacity){++lost_;return;}
        auto& r=rows_[count_];r={};r.kind=kind;r.n=n;
        UINT ports=1;c->RSGetViewports(&ports,&r.port);
        Ptr<ID3D11Buffer> vb,vs,pc;
        UINT offset=0;c->IAGetVertexBuffers(0,1,&vb,&r.stride,&offset);
        r.vb=token(vb.Get());
        D3D11_BUFFER_DESC b{};
        c->VSGetConstantBuffers(0,1,&vs);
        if(vs){
            vs->GetDesc(&b);r.cb=b.ByteWidth;
            if(b.ByteWidth<=step)c->CopySubresourceRegion(staging_.Get(),0,count_*step,0,0,vs.Get(),0,nullptr);
        }
        c->PSGetConstantBuffers(0,1,&pc);
        if(pc){pc->GetDesc(&b);r.ps=b.ByteWidth;}
        Ptr<ID3D11PixelShader> shader;c->PSGetShader(&shader,nullptr,nullptr);r.prog=token(shader.Get());
        Ptr<ID3D11ShaderResourceView> ink;c->PSGetShaderResources(0,1,&ink);
        if(ink) {
            Ptr<ID3D11Resource> resource;Ptr<ID3D11Texture2D> tex;
            ink->GetResource(&resource);r.ink=token(resource.Get());
            if(resource && SUCCEEDED(resource.As(&tex))){
                D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);r.w=d.Width;r.h=d.Height;r.format=unsigned(d.Format);
            }
        }
        Ptr<ID3D11RenderTargetView> rt;c->OMGetRenderTargets(1,&rt,nullptr);
        if(rt) {
            Ptr<ID3D11Resource> resource;Ptr<ID3D11Texture2D> tex;
            rt->GetResource(&resource);r.rt=token(resource.Get());
            if(resource && SUCCEEDED(resource.As(&tex))){
                D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);r.tw=d.Width;r.th=d.Height;
            }
        }
        Ptr<ID3D11RasterizerState> rs;c->RSGetState(&rs);
        if(rs){
            D3D11_RASTERIZER_DESC d{};rs->GetDesc(&d);
            if(d.ScissorEnable){r.scissor=1;c->RSGetScissorRects(&r.scissor,&r.rect);}
        }
        Ptr<ID3D11BlendState> blend;c->OMGetBlendState(&blend,nullptr,nullptr);
        if(blend){
            D3D11_BLEND_DESC d{};blend->GetDesc(&d);
            const auto& k=d.RenderTarget[0];
            if(k.BlendEnable)r.blend=unsigned(k.SrcBlend)*100+unsigned(k.DestBlend);
        }
        ++count_;
    }
};
inline WindowShapes windowShapes;
}
