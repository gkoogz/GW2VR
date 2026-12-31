#pragma once
#if !defined(GW2VR_TEST_ORBIT_CLOCK) || !(defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_OFFLINE_HEAD_TEST))
#error "Only for the simulated motion lab and the in-memory camera test"
#endif
#include <array>
#include <chrono>
#include <cmath>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>

namespace vr::audit {
// Observe the existing handoff. Never issue, postpone or repeat an input.
// The game owns delivery. A threshold crossing need not have been caused
// by the first movement. In particular the original press nudges the camera.
class OrbitClock {
public:
    enum class End : unsigned {
        Open, AnswerSignal, Refused, CaptureLost, Unanswered, Recovered, Interrupted,
        Manual, NewEstimate, Replaced, Stopped, SendFailed
    };
    enum Evidence : unsigned { BeforeCapture=1, BeforeSend=2, Foreign=4, SameTick=8, Unwatched=16 };
    using Tick=long long;
    static constexpr unsigned capacity=256, budget=64u<<10;
    struct Row {
        Tick press{},returned{},captured{},move{},sent{},finish{};
        unsigned retries{},flags{};
        End end{};
    };
    struct Ticket {uint64_t serial{};unsigned id{};};
private:
    static Tick stamp() noexcept {
        // Same epoch as CameraTrack::now() at submission. Keep integer
        // nanoseconds in storage and convert once in the reader.
        using namespace std::chrono;
        return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
    }
    std::array<Row,capacity> rows_{};
    std::mutex mutex_;
    std::atomic<uint64_t> active_{};
    uint64_t generation_{};
    unsigned n_{},lost_{},take_{};
    FILE* stream_{};
    template<class Write>
    void edit(Ticket t,Write write) noexcept {
        if(!t.id || active_.load()!=t.serial)return;
        const std::lock_guard hold(mutex_);
        if(active_.load()!=t.serial || t.id>n_)return;
        auto& r=rows_[t.id-1];
        if(r.end==End::Open)write(r);
    }
public:
    // Six signed 64-bit fields, four unsigned fields, spaces and LF.
    static_assert(capacity*180+256<=budget);
    bool begin(const char* path,unsigned run) noexcept {
        const std::lock_guard hold(mutex_);
        if(stream_ || !path || !*path || !run || fopen_s(&stream_,path,"wbx") || !stream_)return false;
        n_=lost_=0;
        take_=run;
        active_.store(++generation_);
        return true;
    }
    void close() noexcept {
        const std::lock_guard hold(mutex_);
        if(!stream_)return;
        active_.store(0);
        const auto at=stamp();
        std::fprintf(stream_,"orbit-clock-v1 %u 1000000000\n",take_);
        for(unsigned i=0;i<n_;++i){
            auto& r=rows_[i];
            if(r.end==End::Open){r.end=End::Stopped;r.finish=at;}
            std::fprintf(stream_,"%u %lld %lld %lld %lld %lld %lld %u %u %u\n",
                i+1,r.press,r.returned,r.captured,r.move,r.sent,r.finish,
                r.retries,r.flags,unsigned(r.end));
        }
        std::fprintf(stream_,"end %u %u\n",n_,lost_);
        std::fclose(stream_);
        stream_=nullptr;
    }
    Ticket enter() noexcept {
        const auto epoch=active_.load();
        if(!epoch)return {};
        const std::lock_guard hold(mutex_);
        if(active_.load()!=epoch)return {};
        if(n_==capacity){++lost_;return {};}
        auto& row=rows_[n_++];
        row={};row.press=stamp();
        return {epoch,n_};
    }
    void returned(Ticket t,bool ok) noexcept {
        if(!t.id)return;
        const auto at=stamp();
        edit(t,[&](Row& r){
            r.returned=at;
            if(!ok){r.end=End::Refused;r.finish=at;}
        });
    }
    void ready(Ticket t,bool drift) noexcept {
        if(!t.id)return;
        const auto at=stamp();
        edit(t,[&](Row& r){r.captured=at;if(drift)r.flags|=BeforeCapture;});
    }
    void repeated(Ticket t) noexcept {edit(t,[](Row& r){++r.retries;});}
    void flag(Ticket t,Evidence why) noexcept {edit(t,[&](Row& r){r.flags|=why;});}
    static Tick beforeMove(Ticket t) noexcept {return t.id?stamp():0;}
    void moved(Ticket t,Tick start,bool ok) noexcept {
        if(!t.id)return;
        const auto at=stamp();
        edit(t,[&](Row& r){
            if(!r.move){r.move=start;if(ok)r.sent=at;}
            if(!ok){r.end=End::SendFailed;r.finish=at;}
        });
    }
    void finish(Ticket& t,End why) noexcept {
        if(!t.id)return;
        const auto at=stamp();
        edit(t,[&](Row& r){r.end=why;r.finish=at;});
        t={};
    }
};
inline OrbitClock orbitClock;

// One object per input controller. Angles never leave the controller.
// Keep only a contamination flag if observed movement predates the offer.
struct OrbitAttempt {
    using End=OrbitClock::End;
    OrbitClock::Ticket ticket{};
    float yaw{},pitch{};
    uint32_t capturedTick{},firstTick{};
    bool changed(float y,float p) const noexcept {
        constexpr float cutoff=.18f*.01745329252f;
        return std::abs(std::remainder(y-yaw,6.28318530718f))>cutoff || std::abs(p-pitch)>cutoff;
    }
    void finish(End why) noexcept {orbitClock.finish(ticket,why);}
    template<class Operation>
    bool press(float y,float p,Operation invoke) {
        finish(End::Replaced);
        yaw=y;pitch=p;
        ticket=orbitClock.enter();
        const bool ok=invoke();
        orbitClock.returned(ticket,ok);
        if(!ok)ticket={};
        return ok;
    }
    void ready(float y,float p,uint32_t tick) noexcept {
        if(ticket.id)orbitClock.ready(ticket,changed(y,p));
        capturedTick=tick;
        yaw=y;pitch=p;
    }
    template<class Operation>
    bool move(float y,float p,uint32_t tick,Operation invoke) {
        if(!ticket.id)return invoke();
        // The press itself contains a small motion. A same-reading offer
        // gives us no observation between capture and that first offer.
        if(tick==capturedTick)orbitClock.flag(ticket,OrbitClock::Unwatched);
        if(changed(y,p))orbitClock.flag(ticket,OrbitClock::BeforeSend);
        firstTick=tick;
        const auto start=OrbitClock::beforeMove(ticket);
        const bool ok=invoke();
        orbitClock.moved(ticket,start,ok);
        if(!ok)ticket={};
        return ok;
    }
    void signal(uint32_t tick) noexcept {
        if(firstTick==tick)orbitClock.flag(ticket,OrbitClock::SameTick);
        finish(End::AnswerSignal);
    }
};
} // namespace vr::audit
