#pragma once
#include "WorldLedger.h"
#include "SceneRecord.h"
#ifdef GW2VR_RIG
#include "rig/SurfaceLine.h"
#endif
#include <d3d11.h>
#include <wrl/client.h>
#include <condition_variable>
#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include "good_render.h"
#include "ProgramTraits.h"

// Development instrumentation. Observe only the owner thread's world pass,
// including frames between stereo scene captures. Never read back pixels or
// enqueue a draw here. Both the queue and the rolling journal are bounded.
namespace vr::ledger {
namespace fs=std::filesystem;
class Programs {
    struct Item {
        std::atomic<ID3D11DeviceChild*> key{};
        uint64_t hash{};
        unsigned size{};
        bool pixel{};
        std::unique_ptr<uint8_t[]> pending;
        Microsoft::WRL::ComPtr<ID3D11DeviceChild> keep;
    };
    static constexpr size_t capacity=8192;
    Item items_[capacity]{};
    std::mutex lock_;
    size_t bytes_{};
    // Creation may occur on several threads. Publish each slot once under
    // the existing creation lock. Only the writer consumes the copy.
    Item* ordered_[capacity]{};
    std::atomic<unsigned> count_{},missed_{};
    unsigned through_{};
    static size_t first(ID3D11DeviceChild* object) noexcept {
        return ((reinterpret_cast<uintptr_t>(object)>>4)*0x9e3779b97f4a7c15ull)>>51;
    }
public:
    void learn(ID3D11DeviceChild* object,const void* data,size_t len,bool pixel) {
        if(!object || !data || !len || len>1u<<20) {++missed_;return;}
        uint64_t h=14695981039346656037ull;
        auto src=static_cast<const uint8_t*>(data);
        for(size_t i=0;i<len;++i) {h^=src[i];h*=1099511628211ull;}
        std::lock_guard guard(lock_);
        if(bytes_+len>32u<<20) {++missed_;return;}
        auto slot=first(object);
        for(unsigned i=0;i<64;++i) {
            auto& r=items_[(slot+i)%capacity];
            auto k=r.key.load(std::memory_order_relaxed);
            if(k==object) return;
            if(k) continue;
            // The same address must never be attributed to a later object.
            r.keep=object; r.hash=h?h:1;
            r.size=unsigned(len);
            r.pixel=pixel;
            r.pending.reset(new(std::nothrow) uint8_t[len]);
            if(r.pending) std::memcpy(r.pending.get(),data,len);
            r.key.store(object,std::memory_order_release);
            bytes_+=len;
            unsigned n=count_.load(std::memory_order_relaxed);
            ordered_[n]=&r;
            count_.store(n+1,std::memory_order_release);
            return;
        }
        ++missed_;
    }
    unsigned write(std::ostream& out) {
        unsigned emitted=0;
        const auto until=count_.load(std::memory_order_acquire);
        while(through_<until) {
            auto& r=*ordered_[through_++];
            auto bytes=std::move(r.pending);
            ProgramTraits traits;
            try {traits.read(bytes.get(),r.size,r.pixel);}
            catch(...) {traits.flags|=ProgramTraits::Missing;}
            traits.write(out,r.hash,r.pixel,r.size);
            ++emitted;
        }
        if(auto n=missed_.exchange(0)) {out<<"Q\t"<<n<<'\n';++emitted;}
        return emitted;
    }
    uint64_t find(ID3D11DeviceChild* object) const noexcept {
        if(!object) return 0;
        auto slot=first(object);
        for(unsigned i=0;i<64;++i) {
            const auto& r=items_[(slot+i)%capacity];
            auto k=r.key.load(std::memory_order_acquire);
            if(!k) break;
            if(k==object) return r.hash;
        }
        return 0;
    }
};
class Journal {
    fs::path path_;
    static constexpr unsigned files=8;
    static constexpr uintmax_t limit=16u<<20;
    unsigned slot_{};
    fs::path file(unsigned i) const {return path_/("world-v1-"+std::to_string(i)+".tsv");}
public:
    explicit Journal(const fs::path& folder) : path_(folder) {
        // Never follow a missing drive, a relative path or a network share.
        if(!folder.is_absolute() || folder.root_name().native().size()!=2 ||
            GetDriveTypeW(folder.root_path().c_str())!=DRIVE_FIXED || !fs::is_directory(folder))
            throw std::runtime_error("Missing local measurement directory");
        auto last=fs::file_time_type::min();
        for(unsigned i=0;i<files;++i) {
            auto p=file(i);
            if(!fs::exists(p)) continue;
            if(!fs::is_regular_file(fs::symlink_status(p)) || fs::hard_link_count(p)!=1)
                throw std::runtime_error("Invalid measurement ring");
            if(fs::file_size(p)) {
                std::ifstream in(p,std::ios::binary);
                char header[4]{};
                if(!in.read(header,4) || std::memcmp(header,"W\t1\t",4))
                    throw std::runtime_error("Foreign file in measurement ring");
            }
            auto time=fs::last_write_time(p);
            if(time>last) {last=time;slot_=i;}
        }
    }
    void append(const std::string& text) {
        auto p=file(slot_);
        if(text.empty() || text.size()+1>limit) throw std::runtime_error("Oversize record");
        bool rotate=false;
        if(fs::exists(p) && fs::file_size(p)+text.size()+1>limit) {
            slot_=(slot_+1)%files;
            rotate=true;
            p=file(slot_);
        }
        // Deny redirected writes and cross-process appends. Recheck the
        // header after opening, before truncating our oldest segment.
        HANDLE h=CreateFileW(p.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(h==INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot append measurement");
        struct Guard {HANDLE handle; ~Guard(){CloseHandle(handle);}} guard{h};
        BY_HANDLE_FILE_INFORMATION info{};
        if(!GetFileInformationByHandle(h,&info) || (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) ||
            info.nNumberOfLinks!=1) throw std::runtime_error("Invalid measurement file");
        DWORD n=0;
        char header[4]{};
        bool existing=info.nFileSizeLow || info.nFileSizeHigh;
        if(existing && (!ReadFile(h,header,4,&n,nullptr) || n!=4 || std::memcmp(header,"W\t1\t",4)))
            throw std::runtime_error("Measurement file changed");
        if(!SetFilePointerEx(h,{},nullptr,rotate?FILE_BEGIN:FILE_END) || (rotate && !SetEndOfFile(h)))
            throw std::runtime_error("Cannot rotate measurement");
        if(existing && !rotate && (!WriteFile(h,"\n",1,&n,nullptr) || n!=1))
            throw std::runtime_error("Cannot frame measurement");
        if(!WriteFile(h,text.data(),DWORD(text.size()),&n,nullptr) || n!=text.size())
            throw std::runtime_error("Incomplete measurement");
    }
};
class Observer {
    static constexpr unsigned capacity=64;
    Journal journal_;
    Totals totals_;
    Index index_;
    Programs programs_;
    Frame queue_[capacity];
    std::atomic<unsigned> head_{},tail_{};
    std::atomic<bool> shutdown_{},failed_{};
    std::mutex eventLock_;
    std::condition_variable wake_;
    const uint64_t start_{GetTickCount64()};
    const uint64_t session_{uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count())};
    std::thread writer_;
    uint32_t part_{};
    uint64_t sequence_{};
    ID3D11DeviceContext* context_{};
    UINT width_{},height_{};
    DWORD thread_{};
    bool active_{},finalized_{};
    const bool desktopEnabled_{};
    // A dormant stereo renderer has no armed context. Permit read-only
    // classification on the verified Good Render thread for desktop studies.
    std::atomic<DWORD> desktopThread_{};
    const unsigned cap_{};
    std::chrono::steady_clock::time_point lastPost_{};
#ifdef GW2VR_RIG
    study::SurfaceLine line_;
#endif
    Frame& frame() noexcept {return queue_[head_.load(std::memory_order_relaxed)%capacity];}
    void flush() {
        // A final eye or delayed GPU result can arrive after the last
        // game interval. Record its deltas with zero new frames. An empty
        // timer tick must never advance the sequence or grow the journal.
        const auto frames=totals_.window.frames;
        if(!frames) totals_.window.first=totals_.window.last=elapsed();
        std::ostringstream output,appendix;
        const auto traits=programs_.write(appendix);
        const auto rows=totals_.write(output,index_,session_,part_+1,&spatial,&pairs,appendix.str(),traits);
        if(!frames && !rows) return;
        journal_.append(output.str());
        ++part_;
    }
    void worker() noexcept {
        try {
            uint64_t idleAt=elapsed()+500;
            for(;;) {
                if(recording) {
                    recording->serve(GetTickCount64());
#ifdef GW2VR_RIG
                    line_.serve(recording->root(),GetTickCount64());
#endif
                }
                unsigned next=tail_.load(std::memory_order_relaxed);
                if(next==head_.load(std::memory_order_acquire)) {
                    std::unique_lock lock(eventLock_);
                    const bool signaled=wake_.wait_for(lock,std::chrono::milliseconds(100),[&] {
                        return shutdown_.load() || next!=head_.load(std::memory_order_acquire);
                    });
                    lock.unlock();
                    if(shutdown_.load() && next==head_.load(std::memory_order_acquire)) break;
                    // Entering a map or stopping Geometry can leave a
                    // partial window indefinitely. Write it off the render
                    // thread. A slow disk never holds the producer's lock.
                    if(!signaled && elapsed()>=idleAt) {flush();idleAt=elapsed()+500;}
                    continue;
                }
                totals_.accept(queue_[next%capacity]);
                idleAt=totals_.window.last+500;
                tail_.store(next+1,std::memory_order_release);
                auto& w=totals_.window;
                if(w.frames>=(part_?600u:60u) || w.last-w.first>=10000) flush();
            }
            if(recording && recording->state.load()==study::State::Ready) recording->serve(GetTickCount64());
#ifdef GW2VR_RIG
            if(recording) line_.serve(recording->root(),GetTickCount64());
#endif
            flush();
        } catch(...) {failed_.store(true);}
    }
public:
    SpatialRows spatial;
    PairStats pairs;
    const std::shared_ptr<study::Requests> recording;
    uint64_t elapsed() const noexcept {return GetTickCount64()-start_;}
    explicit Observer(const fs::path& dir,bool desktop=false,unsigned limit=0,bool allowPair=false) :
        journal_(dir),desktopEnabled_(desktop),cap_(desktop && limit>=10 && limit<=60?limit:0),
        recording(allowPair?std::make_shared<study::Requests>(dir):nullptr) {
        writer_=std::thread([this]{worker();});
    }
    Observer(const Observer&)=delete;
    ~Observer(){stop();}
    bool stopped() const noexcept {return failed_.load(std::memory_order_relaxed);}
    unsigned backlog() const noexcept {
        const auto read=tail_.load(std::memory_order_acquire);
        return head_.load(std::memory_order_acquire)-read;
    }
    void stop() {
        if(!writer_.joinable()) return;
        {
            std::lock_guard guard(eventLock_);
            shutdown_.store(true);
        }
        wake_.notify_one();
        writer_.join();
    }
    void program(ID3D11VertexShader* object,const void* data,size_t bytes) {
        programs_.learn(object,data,bytes,false);
    }
    void program(ID3D11PixelShader* object,const void* data,size_t bytes) {
        programs_.learn(object,data,bytes,true);
    }
    // A fresh, valid world authorizes observing the following frame on
    // this exact context. Do not infer anything from a loading or UI frame.
    void start(ID3D11DeviceContext* ctx,UINT width,UINT height,bool running,bool desktop=false) noexcept {
        context_=ctx;
        width_=width;
        height_=height;
        thread_=GetCurrentThreadId();
        active_=ctx && width && height && (running || (desktopEnabled_ && desktop)) && !stopped();
        desktopThread_.store(active_ && !running?thread_:0,std::memory_order_release);
        finalized_=false;
        if(!active_) return;
        auto& f=frame();
        f.clear();
        f.running=running;
    }
    void end(bool valid) noexcept {
        if(!active_ || thread_!=GetCurrentThreadId()) return;
#ifdef GW2VR_RIG
        line_.poll(valid?context_:nullptr);
#endif
        active_=false;
        desktopThread_.store(0,std::memory_order_release);
        auto at=head_.load(std::memory_order_relaxed);
        auto& f=frame();
        f.serial=++sequence_; f.tick=GetTickCount64()-start_; f.valid=valid;
        // The producer always owns one slot, including when the writer stalls.
        if(at-tail_.load(std::memory_order_acquire)>=capacity-1) return;
        head_.store(at+1,std::memory_order_release);
        wake_.notify_one();
    }
    void moment(const good_render::Moment& m,bool valid,bool running) noexcept {
        if(active_ && GetCurrentThreadId()!=thread_) return;
        if(!valid || m.map || !m.context || (!running && !desktopEnabled_)) {
            end(false); finalized_=false; return;
        }
        if(m.moment==good_render::MOMENT_WORLD_FINISHED) {
            end(context_==m.context && width_==m.width && height_==m.height &&
                (!active_ || frame().running==running));
            // Do not arm the HUD. PostRender explicitly opens the next
            // eligible interval, and only on the validated owner thread.
            context_=m.context; width_=m.width; height_=m.height; thread_=GetCurrentThreadId();
            finalized_=true;
            return;
        }
        if(!active_ || context_!=m.context) return;
        if(m.moment==good_render::MOMENT_SURFACE_END) {
            frame().ended=true;
#ifdef GW2VR_RIG
            line_.seal(context_);
#endif
        }
        if(m.moment==good_render::MOMENT_AFTER_OPAQUE || m.moment==good_render::MOMENT_AFTER_DECALS)
            frame().color=true;
    }
    void post(bool running,bool desktop=false) noexcept {
        if(GetCurrentThreadId()!=thread_) return;
        end(false);
        if(finalized_ && (running || desktop)) start(context_,width_,height_,running,desktop);
        else finalized_=false;
    }
    bool desktopThread() const noexcept {
        return desktopEnabled_ && desktopThread_.load(std::memory_order_acquire)==GetCurrentThreadId();
    }
    bool desktopEnabled() const noexcept {return desktopEnabled_;}
    void pace(bool idleXR) {
        // Only an explicit time-limited diagnostic launch requests a lower
        // desktop rate. Never gate the VR worker or any tracking submission.
        if(!cap_ || !idleXR) return;
        using namespace std::chrono;
        const auto due=lastPost_+microseconds(1000000/cap_);
        if(auto now=steady_clock::now();now<due) std::this_thread::sleep_until(due);
        lastPost_=steady_clock::now();
    }
    bool watching(ID3D11DeviceContext* ctx) const noexcept {
        return active_ && context_==ctx && GetCurrentThreadId()==thread_;
    }
    UINT sceneWidth() const noexcept {return width_;}
    UINT sceneHeight() const noexcept {return height_;}
    void marker() noexcept {frame().color=true;}
    uint16_t classify(ID3D11DeviceContext* ctx,bool indexed,bool instanced,bool sampled) noexcept {
        auto& f=frame();
        if(!f.color) return 0;
        ++f.inspected;
        f.captured|=sampled;
        D3D11_VIEWPORT viewport{};
        UINT count=1;
        ctx->RSGetViewports(&count,&viewport);
        if(count!=1 || viewport.Width!=float(width_) || viewport.Height!=float(height_) ||
            viewport.TopLeftX || viewport.TopLeftY) {++f.rejected;return 0;}
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rt;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView> depthView;
        ctx->OMGetRenderTargets(1,&rt,&depthView);
        if(!rt) {++f.rejected;return 0;}
        D3D11_RENDER_TARGET_VIEW_DESC view{};
        rt->GetDesc(&view);
        if(view.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && view.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB &&
           view.Format!=DXGI_FORMAT_R8G8B8A8_UNORM && view.Format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) {
            ++f.rejected;return 0;
        }
        Microsoft::WRL::ComPtr<ID3D11DepthStencilState> ds;
        ctx->OMGetDepthStencilState(&ds,nullptr);
        D3D11_DEPTH_STENCIL_DESC d{};
        d.DepthEnable=true;d.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;d.DepthFunc=D3D11_COMPARISON_LESS;
        if(ds) ds->GetDesc(&d);
        Microsoft::WRL::ComPtr<ID3D11BlendState> bs;
        UINT mask{};
        ctx->OMGetBlendState(&bs,nullptr,&mask);
        D3D11_BLEND_DESC b{};
        if(bs) bs->GetDesc(&b);
        const auto& blend=b.RenderTarget[0];
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        ctx->IAGetPrimitiveTopology(&topology);
        Microsoft::WRL::ComPtr<ID3D11VertexShader> vs;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> ps;
        ctx->VSGetShader(&vs,nullptr,nullptr);
        ctx->PSGetShader(&ps,nullptr,nullptr);
        auto id=index_.locate({programs_.find(vs.Get()),programs_.find(ps.Get()),
            UINT(indexed) | (UINT(instanced)<<1) | ((topology&63u)<<2) |
            (UINT(depthView && d.DepthEnable)<<8) | (UINT(d.DepthWriteMask==D3D11_DEPTH_WRITE_MASK_ALL)<<9) |
            (UINT(d.StencilEnable!=0)<<10) | ((d.DepthFunc&15u)<<11) |
            (UINT(blend.BlendEnable!=0)<<15) | ((blend.SrcBlend&31u)<<16) | ((blend.DestBlend&31u)<<21) |
            ((blend.BlendOp&7u)<<26) | (UINT(f.ended)<<29) | (UINT(!ps)<<30) |
            (UINT(!(mask&1) || (bs && !(blend.RenderTargetWriteMask&7)))<<31)});
        if(!id) {++f.overflow;return 0;}
        current={&index_.members[id].counters};
        drawRoute=f.ended?Late:sampled?State:Between;
        return id;
    }
#ifdef GW2VR_RIG
    bool needsLine() const noexcept {return line_.interested();}
    void retireLine() noexcept {line_.retire();}
    void lineDraw(uint16_t id,UINT count,uintptr_t target) noexcept {
        if(active_ && id && !frame().ended)
            line_.before(context_,width_,height_,target,index_.members[id].key,count,drawRoute);
    }
#endif
    void record(uint16_t id,bool sampled) noexcept {
        if(!id) return;
        if(active_) {
            auto& f=frame();
            f.add(id,drawRoute,sampled);
            f.dispatches+=drawRoute==Pulse;
        }
        current={};
    }
};
inline Observer* observer{}; // Serialized with hook installation/removal.
inline bool configure(const fs::path& dir) noexcept {
    try {
        if(observer || dir.empty()) return false;
        auto config=dir/"observe-world.txt";
        if(!fs::is_regular_file(config) || fs::file_size(config)>1024) return false;
        std::ifstream in(config);
        std::string line;
        if(!std::getline(in,line) || line.empty()) return false;
        std::string mode;
        std::getline(in,mode);
        const bool desktop=mode=="desktop" || mode=="desktop-study";
        std::string opt;
        std::getline(in,opt);
        observer=new Observer(fs::u8path(line),desktop,mode=="desktop-study"?15u:0u,opt=="scene-pairs");
        return true;
    } catch(...) {return false;}
}
inline void close() noexcept {delete observer;observer=nullptr;}
} // namespace vr::ledger
