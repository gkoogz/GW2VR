#pragma once
#include "Bridge.h"
#include <atomic>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <string>
#include <vector>

// A manually requested pair of render targets. No swapchain enumeration,
// input, desktop capture, tracking changes or dependency on a VR mirror.
// The journal thread owns all paths and writes. A request cannot name a
// path. The XR thread only copies explicitly supplied game textures.
namespace vr::study {
namespace fs=std::filesystem;
enum class State: unsigned { Empty, Requested, Drawing, Ready, Failed };

struct Plane {
    std::string name;
    unsigned width{},height{},stride{};
    bool color{},bgr{};
    std::vector<unsigned char> bytes;
    bool write(const fs::path& root) {
        if(bytes.size()!=size_t(height)*stride) return false;
        std::ofstream out(root/name,std::ios::binary);
        if(!out) return false;
        size_t count=bytes.size();
        if(color) {
            out<<"P6\n"<<width<<" "<<height<<"\n255\n";
            count=size_t(width)*height*3;
            for(size_t i=0;i<count/3;++i) {
                auto p=bytes.data()+4*i;
                const unsigned char rgb[]={p[bgr?2:0],p[1],p[bgr?0:2]};
                std::memcpy(bytes.data()+3*i,rgb,3);
            }
        }
        out.write(reinterpret_cast<const char*>(bytes.data()),count);
        out.close();
        return bool(out);
    }
};

struct Pair {
    FrameInfo info;
    std::array<Eye,2> eyes{};
    uint64_t start{};
    float slope{},offset{};
    // The effect image has already been converted to the eye convention.
    // The three inputs to separation still use the original clip planes.
    float sourceSlope{},sourceOffset{},sourceEnd{};
    unsigned path{};
    std::vector<Plane> planes;
    bool write(const fs::path& dir) {
        std::ofstream views(dir/"eyes.tsv"),camera(dir/"camera.tsv"),meta(dir/"pair.tsv");
        if(!views || !camera || !meta) return false;
        views<<std::setprecision(9);
        for(unsigned i=0;i<2;++i) {
            const auto& e=eyes[i];
            views<<0<<" "<<i<<" "<<info.sequence<<" "<<info.width<<" "<<info.height<<" "<<info.zFar
                 <<" "<<info.lens.tanX<<" "<<info.lens.tanY<<" "<<slope<<" "<<offset;
            for(auto a:e.orientation) views<<" "<<a;
            for(auto a:e.position) views<<" "<<a;
            views<<" "<<e.left<<" "<<e.right<<" "<<e.down<<" "<<e.up<<" "<<path<<"\n";
        }
        const auto& c=info.camera;
        camera<<std::setprecision(9)<<0<<" "<<c.position[1];
        for(auto a:c.front) camera<<" "<<a;
        for(auto a:c.up) camera<<" "<<a;
        camera<<" "<<c.position[0]<<" "<<c.position[2]<<" "<<info.capturedMs<<"\n";
        meta<<"eye_ms source_ms sequence generation planes\n"<<start<<" "<<info.capturedMs<<" "<<info.sequence
            <<" "<<info.generation<<" "<<planes.size()<<"\n";
        views.close();camera.close();meta.close();
        if(!views || !camera || !meta) return false;
        if(sourceEnd>0) {
            std::ofstream source(dir/"surface.tsv");
            source<<std::setprecision(9)<<sourceSlope<<" "<<sourceOffset<<" "<<sourceEnd<<"\n";
            source.close();
            if(!source) return false;
        }
        for(auto& p:planes) if(!p.write(dir)) return false;
        return true;
    }
};

// Single producer and consumer. The packet is moved across an acquire /
// release boundary. No D3D object, mapped pointer or HUD is part of it.
class Requests {
    const fs::path dir_;
    fs::path dest_;
    uint64_t nextCheck_{};
    unsigned issued_{};
    bool upward_{};
    void finish(bool ok) {
        std::ofstream file(dest_/(ok?"complete":"incomplete"));
        file<<(ok?"Both game eyes recorded":"Pair unavailable")<<"\n";
        packet={};
        state.store(State::Empty,std::memory_order_release);
    }
public:
    static constexpr size_t limit=size_t(384)<<20;
    std::atomic<State> state{State::Empty};
    uint64_t requestedAt{};
    Pair packet;
    explicit Requests(const fs::path& root):dir_(root) {}
    const fs::path& root() const noexcept {return dir_;}
    bool pending() const noexcept {return state.load(std::memory_order_acquire)==State::Requested;}
    bool take(uint64_t now,const FrameInfo& f) noexcept {
        auto s=State::Requested;
        if(!state.compare_exchange_strong(s,State::Drawing,std::memory_order_acq_rel)) return false;
        if(f.capturedMs>=requestedAt && now>=requestedAt && now-requestedAt<30000 &&
           (!upward_ || f.camera.front[1]>=.2f)) return true;
        state.store(State::Requested,std::memory_order_release);
        return false;
    }
    void serve(uint64_t now) noexcept {
        try {
            auto phase=state.load(std::memory_order_acquire);
            if(phase==State::Ready) {finish(packet.write(dest_));return;}
            if(phase==State::Failed) {finish(false);return;}
            if(phase==State::Requested && now>=requestedAt && now-requestedAt>=30000) {
                if(state.compare_exchange_strong(phase,State::Failed,std::memory_order_acq_rel)) finish(false);
                return;
            }
            if(phase!=State::Empty || now<nextCheck_ || issued_>=8) return;
            nextCheck_=now+250;
            auto name=dir_/"geometry.once";
            if(!fs::is_regular_file(name) || fs::file_size(name)>32 || fs::is_symlink(name)) return;
            std::string request;
            {std::ifstream in(name);if(!std::getline(in,request)) return;}
            if(request!="pair" && request!="up") return;
            if(fs::space(dir_).available<limit+(1ull<<30)) return;
            dest_=dir_/("pair-"+std::to_string(now));
            if(!fs::create_directory(dest_)) return;
            fs::rename(name,dest_/"request.txt");
            ++issued_;
            requestedAt=now;
            upward_=request=="up";
            state.store(State::Requested,std::memory_order_release);
        } catch(...) {
            // A diagnostic storage failure must not stop frame counters.
            if(state.load()==State::Ready || state.load()==State::Failed) {
                packet={};state.store(State::Empty,std::memory_order_release);
            }
        }
    }
};

// Only explicitly named pre-HUD views. Copy to private staging immediately
// to preserve the producing pass. After its GPU fence signals, move at most
// one plane per subsequent pair. A slow or failed readback is abandoned.
class Recorder {
    std::shared_ptr<Requests> owner_;
    std::vector<ComPtr<ID3D11Texture2D>> stage_;
    ComPtr<ID3D11Query> fence_;
    size_t total_{},read_{};
    unsigned index_{};
    bool leftDone_{};
    void release(State s) noexcept {
        stage_.clear();fence_.Reset();total_=read_=0;leftDone_=false;
        if(owner_) {owner_->state.store(s,std::memory_order_release);owner_.reset();}
    }
    void advance(ID3D11DeviceContext* ctx,uint64_t now) {
        auto& data=owner_->packet;
        if(now<data.start || now-data.start>4500 || !fence_) {abort();return;}
        BOOL signaled=FALSE;
        auto hr=ctx->GetData(fence_.Get(),&signaled,sizeof signaled,D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if(FAILED(hr)) {abort();return;}
        if(hr!=S_OK || !signaled) return;
        auto& plane=data.planes[read_];
        auto& image=stage_[read_];
        plane.bytes.resize(size_t(plane.stride)*plane.height);
        D3D11_MAPPED_SUBRESOURCE m{};
        hr=ctx->Map(image.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING) return;
        if(FAILED(hr)) {abort();return;}
        const bool valid=m.pData && m.RowPitch>=plane.stride;
        if(valid) for(unsigned row=0;row<plane.height;++row)
            std::memcpy(plane.bytes.data()+size_t(row)*plane.stride,static_cast<const unsigned char*>(m.pData)+size_t(row)*m.RowPitch,plane.stride);
        ctx->Unmap(image.Get(),0);
        image.Reset();
        if(!valid) {abort();return;}
        if(++read_==stage_.size()) release(State::Ready);
    }
public:
    Recorder()=default;
    Recorder(const Recorder&)=delete;
    Recorder& operator=(const Recorder&)=delete;
    ~Recorder() {abort();}
    void abort() noexcept {release(State::Failed);}
    bool active() const noexcept {return owner_ && !fence_;}
    void copy(ID3D11DeviceContext* ctx,ID3D11View* view,const char* name,bool required=false) noexcept {
        if(!active()) return;
        try {
            if(!view) {if(required) abort();return;}
            ComPtr<ID3D11Resource> r;
            ComPtr<ID3D11Texture2D> t;
            view->GetResource(&r);
            if(!r || FAILED(r.As(&t))) {abort();return;}
            D3D11_TEXTURE2D_DESC d{}; t->GetDesc(&d);
            const auto f=d.Format;
            const bool bgr=f==87 || f==90 || f==91;
            const bool color=bgr || f==27 || f==28 || f==29;
            const bool depth=f==39 || f==40 || f==41;
            const bool curve=d.Width==7 && d.Height==1 && f==DXGI_FORMAT_R32G32B32A32_FLOAT;
            if((!color && !depth && !curve) || d.SampleDesc.Count!=1 || d.ArraySize!=1 || d.MipLevels!=1) {
                if(required) abort();
                return;
            }
            const unsigned stride=d.Width*(curve?16:4);
            const size_t size=size_t(stride)*d.Height;
            if(size>Requests::limit-total_ || stage_.size()>=24) {abort();return;}
            d.Usage=D3D11_USAGE_STAGING;d.MiscFlags=d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            ComPtr<ID3D11Device> dev;ctx->GetDevice(&dev);
            ComPtr<ID3D11Texture2D> cpu;
            if(!dev || FAILED(dev->CreateTexture2D(&d,nullptr,&cpu))) {abort();return;}
            ctx->CopyResource(cpu.Get(),t.Get());
            stage_.push_back(std::move(cpu));total_+=size;
            owner_->packet.planes.push_back({std::string(index_?"00-1-":"00-0-")+name+(color?".ppm":".f32"),
                                              d.Width,d.Height,stride,color,bgr,{}});
        } catch(...) {abort();}
    }
#if defined(GW2VR_RIG) || defined(GW2VR_TEST_SKY_RECORDER)
    // Borrow the exact coverage inputs of the most recent separation.
    // They are rewritten in place on the next call to SurfaceReplay.
    // LabEyes clears this stamp before any such write. Never label a
    // rejected candidate scene as the one that reached the eyes.
    struct SurfaceInputs {
        FrameInfo info{};
        ComPtr<ID3D11ShaderResourceView> covered,native,reader;
        float slope{},offset{},end{};
        bool matches(const FrameInfo& f) const noexcept {
            return info.sequence && info.sequence==f.sequence && info.capturedMs==f.capturedMs &&
                info.generation==f.generation && info.map==f.map && info.width==f.width && info.height==f.height;
        }
    };
    void surfaces(ID3D11DeviceContext* ctx,const SurfaceInputs& in,unsigned width,unsigned height) noexcept {
        // Leave room for both eyes and the six small sky planes.
        if(!active() || index_ || !in.matches(owner_->packet.info) ||
            width>8192 || height>8192 || in.info.width>8192 || in.info.height>8192 ||
            total_+uint64_t(width)*height*4*8+uint64_t(in.info.width)*in.info.height*4*3+
                (1ull<<20)>Requests::limit) return;
        owner_->packet.sourceSlope=in.slope;
        owner_->packet.sourceOffset=in.offset;
        owner_->packet.sourceEnd=in.end;
        copy(ctx,in.covered.Get(),"coverage");
        copy(ctx,in.native.Get(),"linked");
        copy(ctx,in.reader.Get(),"readers");
    }
    // Rig only. Pack the six real faces of each coarse level into one
    // staging plane. These are the actual filtered weights, colour sums,
    // and moments used by angularSky, before any headset overlays.
    void sky(ID3D11DeviceContext* ctx,ID3D11ShaderResourceView* view,bool times) noexcept {
        if(!active() || index_ || !view || !ctx) return;
        try {
            ComPtr<ID3D11Resource> r;
            ComPtr<ID3D11Texture2D> t;
            view->GetResource(&r);
            if(!r || FAILED(r.As(&t)))return;
            D3D11_TEXTURE2D_DESC desc{};t->GetDesc(&desc);
            const auto format=times?DXGI_FORMAT_R32G32B32A32_FLOAT:DXGI_FORMAT_R16G16B16A16_FLOAT;
            if(desc.Format!=format || !(desc.MiscFlags&D3D11_RESOURCE_MISC_TEXTURECUBE) ||
               desc.Width!=256 || desc.Height!=256 || desc.MipLevels<=5 ||
               desc.ArraySize!=6 || desc.SampleDesc.Count!=1)return;
            ComPtr<ID3D11Device> dev;ctx->GetDevice(&dev);
            for(unsigned level:{3u,4u,5u}) {
                const UINT side=desc.Width>>level;
                const UINT stride=side*(times?16:8);
                const size_t bytes=size_t(stride)*side*6;
                if(bytes>Requests::limit-total_ || stage_.size()>=22) return;
                D3D11_TEXTURE2D_DESC d{};
                d.Width=side;d.Height=side*6;d.Format=format;
                d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
                d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                ComPtr<ID3D11Texture2D> cpu;
                if(!dev || FAILED(dev->CreateTexture2D(&d,nullptr,&cpu)))return;
                for(unsigned face=0;face<6;++face)
                    ctx->CopySubresourceRegion(cpu.Get(),0,0,face*side,0,t.Get(),
                        D3D11CalcSubresource(level,face,desc.MipLevels),nullptr);
                stage_.push_back(std::move(cpu));total_+=bytes;
                auto name=std::string(times?"sky-age-":"sky-light-")+std::to_string(level)+(times?".f32":".f16");
                owner_->packet.planes.push_back({name,d.Width,d.Height,stride,false,false,{}});
            }
        } catch(...) {abort();}
    }
#endif
    void begin(ID3D11DeviceContext* ctx,const std::shared_ptr<Requests>& requests,
               const Sample& light,const Eye& eye,unsigned i,bool eligible,unsigned path,uint64_t now) noexcept {
        if(!ctx || !requests || i>1) {abort();return;}
        if(fence_) {
            if(!i) try {advance(ctx,now);} catch(...) {abort();}
            return;
        }
        if(i==0) {
            if(owner_) abort(); // incomplete left of a previous pair
            if(!requests->pending() || !eligible || !light.auditSource || !light.separated ||
               !light.info.sequence || !requests->take(now,light.info)) return;
            owner_=requests;index_=0;
            auto& pair=owner_->packet;
            pair.info=light.info;pair.eyes[0]=eye;pair.start=now;
            pair.slope=light.effectSlope;pair.offset=light.effectOffset;pair.path=path;
            copy(ctx,light.auditSource.Get(),"world",true);
            copy(ctx,light.depth.Get(),"depth",true);
            copy(ctx,light.world.Get(),"clean",true);
            copy(ctx,light.opaqueColor.Get(),"before");
            copy(ctx,light.surfaceColor.Get(),"after");
            copy(ctx,light.displayCurve.Get(),"display");
            copy(ctx,light.effectDepth.Get(),"effect-depth");
        } else if(owner_) {
            const auto& a=owner_->packet.info;
            const auto& b=light.info;
            if(!leftDone_ || !eligible || owner_!=requests || a.sequence!=b.sequence ||
               a.generation!=b.generation || a.capturedMs!=b.capturedMs || index_!=0) {abort();return;}
            index_=1;owner_->packet.eyes[1]=eye;
        }
    }
    void end(ID3D11DeviceContext* ctx,ID3D11View* view,unsigned i) noexcept {
        if(!active()) return;
        if(i!=index_) {abort();return;}
        copy(ctx,view,"final",true);
        if(!active()) return;
        if(i==0) {leftDone_=true;return;}
        ComPtr<ID3D11Device> dev;ctx->GetDevice(&dev);
        const D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        if(!dev || FAILED(dev->CreateQuery(&q,&fence_))) {abort();return;}
        ctx->End(fence_.Get());
    }
};
} // namespace vr::study
