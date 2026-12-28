#pragma once
#include "WorldLedger.h"
#include "SceneRecord.h"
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
#include <objbase.h>
#include <unordered_set>

// Development instrumentation. Observe only the owner thread's world pass,
// including frames between stereo scene captures. Never read back pixels or
// enqueue a draw here. Both the queue and the rolling journal are bounded.
namespace vr::ledger {
namespace fs=std::filesystem;
class Programs {
    // Only the numeric family hash lives on the D3D object. In particular
    // the optional journal must not keep every game shader alive, or stop
    // recognizing draws once a session has created 8192 D3D objects.
    GUID id_{};
    bool valid_=SUCCEEDED(CoCreateGuid(&id_));
    struct Item {
        uint64_t hash{};
        unsigned size{};
        bool pixel{};
        std::unique_ptr<uint8_t[]> pending;
    };
    std::mutex lock_;
    std::unordered_set<uint64_t> described_;
    std::vector<Item> queue_;
    size_t pendingBytes_{};
    std::atomic<unsigned> missed_{};
public:
    void learn(ID3D11DeviceChild* object,const void* data,size_t len,bool pixel) {
        if(!valid_ || !object || !data || !len || len>1u<<20) {++missed_;return;}
        uint64_t h=14695981039346656037ull;
        auto src=static_cast<const uint8_t*>(data);
        for(size_t i=0;i<len;++i) {h^=src[i];h*=1099511628211ull;}
        if(!h) h=1;
        if(FAILED(object->SetPrivateData(id_,sizeof h,&h))) {++missed_;return;}
        std::lock_guard guard(lock_);
        if(described_.count(h)) return;
        // Bound disassembly separately. A busy writer can lose traits but
        // the current and subsequent draws still have the correct family.
        if(described_.size()>=65536 || queue_.size()>=8192 || pendingBytes_+len>32u<<20) {
            ++missed_;return;
        }
        auto bytes=std::unique_ptr<uint8_t[]>(new(std::nothrow) uint8_t[len]);
        if(!bytes) {++missed_;return;}
        std::memcpy(bytes.get(),data,len);
        queue_.push_back({h,unsigned(len),pixel,std::move(bytes)});
        pendingBytes_+=len;described_.insert(h);
    }
    unsigned write(std::ostream& out) {
        std::vector<Item> taken;
        {
            std::lock_guard guard(lock_);
            taken.swap(queue_);pendingBytes_=0;
        }
        unsigned emitted=0;
        for(auto& r:taken) {
            ProgramTraits traits;
            try {traits.read(r.pending.get(),r.size,r.pixel);}
            catch(...) {traits.flags|=ProgramTraits::Missing;}
            traits.write(out,r.hash,r.pixel,r.size);
            ++emitted;
        }
        if(auto n=missed_.exchange(0)) {out<<"Q\t"<<n<<'\n';++emitted;}
        return emitted;
    }
    uint64_t find(ID3D11DeviceChild* object) const noexcept {
        uint64_t h{};
        UINT n=sizeof h;
        return valid_ && object && SUCCEEDED(object->GetPrivateData(id_,&n,&h)) && n==sizeof h ? h : 0;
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
                if(recording) recording->serve(GetTickCount64());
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
        if(m.moment==good_render::MOMENT_SURFACE_END) frame().ended=true;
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
#ifdef GW2VR_PLAYER_RELEASE
// No configuration reader, I/O or worker. Fold draw-time checks away.
inline constexpr Observer* observer=nullptr;
inline void close() noexcept {}
#else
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
#endif
} // namespace vr::ledger
