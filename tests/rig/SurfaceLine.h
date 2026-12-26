#pragma once
#include "../SceneRecord.h"
#include "../WorldLedger.h"
#include <charconv>

// Manually requested investigation of a single horizontal row of the game
// scene. Sample the original colour target just before each classified draw
// and once at SURFACE_END. No extra draws, shader substitutions or HUD.
// Filesystem and packing stay on the journal worker. The game never waits
// for a readback. Neither a game address nor shader bytes leave this class.
namespace vr::study {
class SurfaceLine {
    static constexpr UINT capacity=2048;
    struct Row {
        ledger::Key key{};
        unsigned count{},route{};
    };
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    std::atomic<State> state_{State::Empty};
    fs::path dir_;
    uint64_t check_{},requestedAt_{};
    unsigned issued_{},permille_{};
    std::vector<Row> log_;
    Plane plane_;
    unsigned row_{},height_{},resets_{};
    Ptr<ID3D11Texture2D> target_,staging_;
    ID3D11DeviceContext* ctx_{};
    bool writing_{},overflow_{};
    bool write() {
        std::ofstream meta(dir_/"draws.tsv");
        if(!meta || log_.empty() || plane_.height!=log_.size()+1) return false;
        meta<<"index y height count route vertex pixel flags\n";
        unsigned i=0;
        for(const auto& r:log_)
            meta<<i++<<" "<<row_<<" "<<height_<<" "<<r.count<<" "<<r.route<<" "
                <<r.key.vertex<<" "<<r.key.pixel<<" "<<r.key.flags<<"\n";
        meta.close();
        return meta && plane_.write(dir_);
    }
    void finish(bool ok) {
        std::ofstream meta(dir_/(ok?"complete":"incomplete"));
        meta<<(ok?"Scene colour row and draw boundaries":"No usable scene colour row")<<"\n"
            <<"Earlier intervals retired "<<resets_<<"\n";
        plane_={};
        log_.clear();
        state_.store(State::Empty,std::memory_order_release);
    }
    void done(State status) noexcept {
        target_.Reset();staging_.Reset();ctx_=nullptr;
        writing_=false;
        state_.store(status,std::memory_order_release);
    }
    bool start(ID3D11DeviceContext* c,ID3D11Resource* target,UINT w,UINT h) {
        if(!target || !c || c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE || !w || !h || w>4096 ||
           h>4096 || FAILED(target->QueryInterface(IID_PPV_ARGS(target_.ReleaseAndGetAddressOf())))) return false;
        D3D11_TEXTURE2D_DESC d{};
        target_->GetDesc(&d);
        if(d.Width!=w || d.Height!=h || d.MipLevels!=1 || d.ArraySize!=1 || d.SampleDesc.Count!=1)
            return false;
        const bool bgr=d.Format==DXGI_FORMAT_B8G8R8A8_UNORM || d.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
                       d.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS;
        if(!bgr && d.Format!=DXGI_FORMAT_R8G8B8A8_UNORM && d.Format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB &&
           d.Format!=DXGI_FORMAT_R8G8B8A8_TYPELESS) return false;
        d.Height=capacity+1;d.BindFlags=d.MiscFlags=0;
        d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        Ptr<ID3D11Device> device;
        c->GetDevice(&device);
        if(FAILED(device->CreateTexture2D(&d,nullptr,staging_.ReleaseAndGetAddressOf()))) return false;
        height_=h;row_=h*permille_/1000;
        plane_={"surface.ppm",w,0,w*4,true,bgr,{}};
        log_.reserve(capacity);
        ctx_=c;overflow_=false;resets_=0;
        return true;
    }
    void capture() noexcept {
        D3D11_BOX src{0,row_,0,plane_.width,row_+1,1};
        ctx_->CopySubresourceRegion(staging_.Get(),0,0,plane_.height++,0,target_.Get(),0,&src);
    }
public:
    void serve(const fs::path& root,uint64_t now) noexcept {
        try {
            auto state=state_.load(std::memory_order_acquire);
            if(state==State::Ready) {finish(write());return;}
            if(state==State::Failed) {finish(false);return;}
            if(state==State::Requested && now>=requestedAt_ && now-requestedAt_>=30000) {
                if(state_.compare_exchange_strong(state,State::Failed,std::memory_order_acq_rel)) finish(false);
                return;
            }
            if(state!=State::Empty || now<check_ || issued_>=6) return;
            check_=now+250;
            auto name=root/"surface-line.once";
            if(!fs::is_regular_file(name) || fs::is_symlink(name) || fs::file_size(name)>12) return;
            std::string request;
            {std::ifstream in(name);if(!std::getline(in,request)) return;}
            const auto end=request.data()+request.size();
            auto n=std::from_chars(request.data(),end,permille_);
            if(n.ec!=std::errc{} || n.ptr!=end || permille_>=1000 || fs::space(root).available<(2ull<<30)) return;
            dir_=root/("line-"+std::to_string(now));
            if(!fs::create_directory(dir_)) return;
            fs::rename(name,dir_/"request.txt");
            requestedAt_=now;++issued_;
            state_.store(State::Requested,std::memory_order_release);
        } catch(...) {
            auto s=state_.load();
            if(s==State::Ready || s==State::Failed) {
                plane_={};log_.clear();state_.store(State::Empty,std::memory_order_release);
            }
        }
    }
    bool interested() const noexcept {
        return writing_ || state_.load(std::memory_order_relaxed)==State::Requested;
    }
    void before(ID3D11DeviceContext* c,UINT w,UINT h,uintptr_t color,
                ledger::Key key,unsigned count,unsigned route) noexcept {
        if(!c || !color || !interested()) return;
        Ptr<ID3D11RenderTargetView> rt;
        c->OMGetRenderTargets(1,&rt,nullptr);
        if(!rt || reinterpret_cast<uintptr_t>(rt.Get())!=color) return;
        Ptr<ID3D11Resource> target;
        rt->GetResource(&target);
        if(!writing_) {
            auto s=State::Requested;
            if(!state_.compare_exchange_strong(s,State::Drawing,std::memory_order_acq_rel)) return;
            try {
                if(!start(c,target.Get(),w,h)) return done(State::Failed);
            } catch(...) {return done(State::Failed);}
            writing_=true;
        }
        if(c!=ctx_ || target_.Get()!=target.Get()) return done(State::Failed);
        if(log_.size()>=capacity) {overflow_=true;return;}
        capture();
        log_.push_back({key,count,route});
    }
    void retire() noexcept {
        // When solid drawing resumes, the earlier blend interval belongs
        // to the next opaque image. Never attribute the unobserved gap
        // to the last draw in that retired interval. Reuse the staging
        // rows in command order, without waiting on the game thread.
        if(!writing_ || log_.empty()) return;
        plane_.height=0;
        log_.clear();
        overflow_=false;
        ++resets_;
    }
    void seal(ID3D11DeviceContext* c) noexcept {
        if(!writing_) return;
        if(log_.empty() || overflow_ || c!=ctx_) return done(State::Failed);
        capture();
        target_.Reset();writing_=false;
    }
    void poll(ID3D11DeviceContext* c) noexcept {
        if(!staging_) return;
        // An unfinished surface interval or a new device is never a sample.
        if(writing_ || c!=ctx_) return done(State::Failed);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        auto hr=c->Map(staging_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING) return;
        if(FAILED(hr)) return done(State::Failed);
        bool valid=mapped.pData && mapped.RowPitch>=plane_.stride;
        if(valid) try {
            plane_.bytes.resize(size_t(plane_.stride)*plane_.height);
            for(UINT r=0;r<plane_.height;++r)
                std::memcpy(plane_.bytes.data()+size_t(r)*plane_.stride,
                    static_cast<unsigned char*>(mapped.pData)+size_t(r)*mapped.RowPitch,plane_.stride);
        } catch(...) {valid=false;}
        c->Unmap(staging_.Get(),0);
        done(valid?State::Ready:State::Failed);
    }
};
} // namespace vr::study
