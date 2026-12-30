#pragma once
#include "HudScanTrial.h"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace vr::hud {
// One opportunity between the previous frame's GPU work completing and
// the next UI_FINISHED. Only the normal collect path may publish a frame.
// A worker gets copies of the tiny grid and decoded quads, no D3D objects,
// mapped pointers, or mutable source frame. Never wait for the result.
struct AheadTrial {
    using Count=std::atomic<unsigned long long>;
    using Clock=std::chrono::steady_clock;
    std::atomic<unsigned> mode{};
    Count tried{},queued{},busy{},noView{},used{},late{},miss{},checked{},wrong{},cpuNs{},submitNs{},leadNs{};
    void arm(bool enabled=false,bool compare=false) noexcept {
        // Carry an epoch so a job cannot cross a recording boundary.
        mode.store((mode.load()&~3u)+4u+(compare?2u:enabled?1u:0u));
    }
    void header(FILE* f) const noexcept {
        std::fputs(" haTried haQueued haBusy haNoView haUsed haLate haMiss haChecked haWrong haCpuNs haSubmitNs haLeadNs",f);
    }
    void record(FILE* f) const noexcept {
        for(const auto* p:{&tried,&queued,&busy,&noView,&used,&late,&miss,&checked,&wrong,&cpuNs,&submitNs,&leadNs})
            std::fprintf(f," %llu",p->load(std::memory_order_relaxed));
    }
    static unsigned long long since(Clock::time_point start) noexcept {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
    }
};
inline AheadTrial aheadTrial;

class Ahead {
    using Layout=std::shared_ptr<const HudFrame>;
    enum class State { Free, Waiting, Computing, Done };
    struct Job {
        // Keep the source alive as an identity token only. previous was
        // already published and is immutable. Read only our own copy of f.
        Layout ticket,previous;
        HudFrame f;
        std::vector<uint32_t> cells;
        std::vector<WorldCaption> quads;
        unsigned width{},height{},epoch{},cover{};
        good_render::Camera camera{};
        AheadTrial::Clock::time_point submitted{};
        bool accepted{},computed{};
    } job_;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool stop_{};
    State state_{};
    std::thread worker_;
    void run() {
        std::unique_lock lock(mutex_);
        for(;;) {
            wake_.wait(lock,[&]{return stop_ || state_==State::Waiting;});
            if(stop_)return;
            state_=State::Computing;
            lock.unlock();
            const auto start=AheadTrial::Clock::now();
            auto& j=job_;
            try {
                auto* names=j.f.namePass || j.f.tileStats ? j.cells.data()+size_t(j.width)*j.height:nullptr;
                j.accepted=separateSnapshot(j.f,j.cells.data(),j.width,j.previous.get(),j.quads,names,
                                            j.cover==lab::eyeAllSubmitted);
                j.computed=true;
            } catch(...) {j.computed=false;}
            aheadTrial.cpuNs+=AheadTrial::since(start);
            lock.lock();
            state_=State::Done;
        }
    }
public:
    Ahead():worker_([this]{run();}) {}
    ~Ahead() {
        {std::lock_guard lock(mutex_);stop_=true;}
        wake_.notify_one();
        worker_.join();
    }

    // One producer. The worker only touches a job after offer returns
    // ownership with the mutex. A later game frame may retire a result
    // it never needed, but cannot overwrite a job still in flight.
    bool available(const HudFrame* ticket,unsigned mode) {
        std::lock_guard lock(mutex_);
        if(state_==State::Free)return true;
        return state_==State::Done && (job_.ticket.get()!=ticket || job_.epoch!=mode);
    }
    bool offer(const Layout& ticket,const Layout& previous,const good_render::Camera& camera,bool known,
               const uint32_t* data,unsigned pitch,const std::vector<WorldCaption>& labels,unsigned mode) {
        if(!ticket || !(mode&3) || !data || !ticket->width || !ticket->height ||
           ticket->width>8192 || ticket->height>8192 || uint64_t(ticket->width)*ticket->height>12u*1024*1024)
            return false;
        const unsigned w=(ticket->width+3)/4,h=(ticket->height+3)/4;
        if(pitch<w)return false;
        std::unique_lock lock(mutex_);
        if(state_==State::Computing || state_==State::Waiting)return false;
        state_=State::Free;
        auto& j=job_;
        j.ticket=ticket;j.previous=previous;j.f=*ticket;
        j.camera=j.f.camera=camera;j.f.viewKnown=known;
        j.epoch=mode;j.cover=lab::nameCover.load();
        j.width=w;j.height=h;j.quads=labels;
        const auto rows=h*(ticket->namePass || ticket->tileStats ? 2u:1u);
        j.cells.resize(size_t(w)*rows);
        if(w==pitch)std::memcpy(j.cells.data(),data,j.cells.size()*sizeof(uint32_t));
        else for(unsigned y=0;y<rows;++y)
            std::memcpy(j.cells.data()+size_t(y)*w,data+size_t(y)*pitch,w*sizeof(uint32_t));
        j.submitted=AheadTrial::Clock::now();
        state_=State::Waiting;
        lock.unlock();
        wake_.notify_one();
        ++aheadTrial.queued;
        return true;
    }

    // The caller already checked source sequence, age, dimensions, device,
    // generation, GPU readiness, camera ticket and previous-frame lifetime.
    // Returning false asks for the ordinary synchronous implementation.
    bool take(const std::shared_ptr<HudFrame>& ticket,const Layout& previous,unsigned mode,
              bool& accepted,const uint32_t* cells,unsigned pitch,
              const std::vector<WorldCaption>& labels,const uint32_t* names) {
        std::lock_guard lock(mutex_);
        if(state_==State::Computing || state_==State::Waiting) {++aheadTrial.late;return false;}
        auto& j=job_;
        if(state_!=State::Done || !j.computed || j.ticket!=ticket || j.previous!=previous ||
           j.epoch!=mode || j.cover!=lab::nameCover.load() || ticket->viewKnown!=j.f.viewKnown ||
           std::memcmp(&ticket->camera,&j.camera,sizeof(j.camera))) {++aheadTrial.miss;return false;}
        state_=State::Free;
        j.ticket.reset();j.previous.reset();
        aheadTrial.leadNs+=AheadTrial::since(j.submitted);
        if((mode&3)==2) {
            accepted=HudLabels::separate(*ticket,cells,pitch,previous.get(),labels,names);
            ++aheadTrial.checked;
            if(accepted!=j.accepted || !equivalent(*ticket,j.f)) {
                ++aheadTrial.wrong;
                aheadTrial.arm();
            }
            return true;
        }
        *ticket=std::move(j.f);accepted=j.accepted;
        ++aheadTrial.used;
        return true;
    }
};
} // namespace vr::hud
