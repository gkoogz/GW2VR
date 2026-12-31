#pragma once
#ifndef GW2VR_TEST_COPY_TIME
#error "Motion host and the isolated copy test only"
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <mutex>
#include "PictureTimer.h"
#include "AdmissionShadow.h"

namespace vr::audit {
// GamePicture and the copies run on the same immediate context thread.
// The shadow-pass stamp can come after some copies, so clear the counters
// only at the end of a picture. No resource pointers or game data leave it.
struct CopyFrame {
    unsigned copies{},bytes{},vertices{},poses{},fallback{},duplicates{},pages{};
    unsigned known{},immutable{},immutableBytes{},aliases{},aliasBytes{};
    unsigned offers{},released{},lateUs{},flushUs{};
    bool twice{};
    AdmissionSample admission{};
};
inline thread_local CopyFrame copyFrame;
// The head thread has actually submitted both eyes. A single game-context
// draw within this small window can flush the commands accrued so far.
// Never wait for a slot and never carry debt over a display interval.
class DisplayRelease {
    std::atomic<double> after_{};
public:
    void signal(double when) noexcept {after_.store(when,std::memory_order_relaxed);}
    template<class Time,class Submit>
    void admit(CopyFrame& log,Time time,Submit submit) noexcept {
        if(!after_.load(std::memory_order_relaxed))return;
        const auto last=after_.exchange(0.,std::memory_order_relaxed);
        if(!(last>0.))return;
        ++log.offers;
        const double now=time(),dt=now-last;
        if(!(dt>=0. && dt<=1.5))return;
        submit();
        const double cost=time()-now;
        ++log.released;
        log.lateUs+=unsigned(dt*1000.);
        if(cost>=0. && cost<1000.)log.flushUs+=unsigned(cost*1000.);
    }
};
// For a census only. No address is ever dereferenced or compared across
// game submissions, and no source is kept alive by the census.
struct Bindings {
    std::array<const void*,8> seen{};
    unsigned count{};
    void note(const void* buffer,unsigned bytes,bool immutable) noexcept {
        ++copyFrame.known;
        if(immutable) {++copyFrame.immutable;copyFrame.immutableBytes+=bytes;}
        for(unsigned i=0;i<count;++i)if(buffer==seen[i]) {
            ++copyFrame.aliases;copyFrame.aliasBytes+=bytes;return;
        }
        if(count<seen.size())seen[count++]=buffer;
    }
};
inline thread_local Bindings copyBindings;

// Controller belongs to the simulator only. Work out one bounded sleep
// AFTER the game submitted its work. No debt across a late frame or a pause.
struct PictureDelay {
    // One test at the actual admission decision. Observe only existing
    // acknowledgements. Never map, drive another lane or wait on a lock.
    // Stop at the first opportunity, a changed state or the slice limit.
    template<class Clock,class Rest,class Blocked>
    static unsigned offer(unsigned budget,Clock time,Rest rest,Blocked blocked) {
        if(!budget || budget>5 || !blocked())return 0;
        const double start=time();
        if(!std::isfinite(start))return 0;
        unsigned slept=0;
        for(;slept<budget && blocked();++slept) {
            const double elapsed=time()-start;
            if(!(elapsed>=0 && elapsed<=budget-.9))break;
            rest(1u);
        }
        return slept;
    }
    // Keep an independent flush control. A one millisecond *code* always
    // returns zero, even for two callbacks inside the same millisecond.
    static constexpr unsigned flushOnly=1;
    // Marker for a precise 60 Hz interval. Never hold more than four
    // milliseconds or carry a deficit into the next game frame.
    static constexpr unsigned captureRate=17;
    static constexpr bool supported(unsigned ms) noexcept {
        return ms==flushOnly || ms==captureRate || ms==22 || ms==28 || ms==30 || ms==53 || ms==81;
    }
    unsigned run{},period{};
    double last{};
    // The current renderer polls only when a draw occurs. A waiting test
    // can collect a signalled earlier scene. Bound both the number of
    // calls and the wall interval, with no residual debt on the next post.
    template<class Clock,class Rest,class Collect>
    static void service(unsigned budget,Clock time,Rest rest,Collect collect) {
        if(!budget)return;
        const double begin=time(),until=begin+budget;
        if(!std::isfinite(until))return;
        for(unsigned tick=0;tick<budget;++tick) {
            const auto left=until-time();
            if(!(left>=.9 && left<=budget+.1))return;
            rest(1u);
            if(until-time()<.9)return;
            collect();
        }
    }
    double wait(unsigned id,unsigned ms,double now) noexcept {
        if(!std::isfinite(now)) {*this={};return 0;}
        if(!id || !supported(ms) || ms==flushOnly || id!=run || ms!=period || now<=last) {
            run=id;period=ms;last=now;
            return 0;
        }
        const auto elapsed=now-last;
        if(ms==captureRate)return std::clamp(1000./60.-elapsed,0.,4.);
        return elapsed>=ms?0u:unsigned(ms-elapsed);
    }
};
struct CopyIssue {
    double finished{},handed{},shift{};
    unsigned kind{},limit{}; // 0 other, 1 repeat, 2 fresh, 3 empty
    // Primary HUD dispatch inside this game stamp (0 absent, 1 stock,
    // 2 blank, 3 shadow proof). More than one is ambiguous. These are
    // the actual bound dimensions and shader flags, not a launch preset.
    unsigned hudN{},hudProgram{},hudW{},hudH{},hudSceneW{},hudSceneH{},hudFlags{},hudHistory{};
    // The worker really began the separate sample and issued this many
    // stage marks. No claim that a future read of those queries succeeded.
    unsigned stageSample{},stageMarks{};
};

// The existing nonblocking grid read may finish before OR after the
// card trace row. Match it only to the original run + game stamp number
// saved in its own staging slot. A busy, expired or replaced layout, a
// ring collision or a late result stays unknown. Never poll for one.
struct HudResult {
    std::atomic<uint64_t> value{};
    void put(unsigned run,unsigned serial,unsigned code) noexcept {
        if(run && run<=65535 && serial && code && code<=65535)
            value.store((uint64_t(serial)<<32)|(uint64_t(run)<<16)|code,std::memory_order_relaxed);
    }
    unsigned get(unsigned run,unsigned serial) const noexcept {
        const auto v=value.load(std::memory_order_relaxed);
        return (v>>32)==serial && ((v>>16)&65535)==run ? unsigned(v&65535) : 0;
    }
};

// Join the game's pictures and VR pairs on the same GPU timeline, after
// both queues have retired. Keep all I/O out of the draw and query paths.
class CopyTimeline {
    struct Row {
        unsigned stream{},serial{};
        double issued{},start{},end{},seen{};
        CopyFrame frame;
        CopyIssue issue;
    };
    // Game, display and worker entries share this bounded trace. Leave
    // space for a 144 Hz display plus a fast source for thirty seconds.
    static constexpr unsigned rows=12288;
    std::array<Row,rows> data_{};
    std::array<HudResult,rows> layouts_{};
    std::mutex lock_;
    unsigned count_{},dropped_{};
    FILE* file_{};
    std::atomic<unsigned> active_{};
    std::atomic<bool> twice_{};
    unsigned limit_{}; // display thread
    std::atomic<unsigned> period_{};
    std::atomic<bool> service_{};
    bool phase_{},permitted_{};
public:
    DisplayRelease release;
    AdmissionShadow shadow;
    // Low two bits 1 accepted nonmodal, 2 accepted modal, 3 rejected.
    // Bits 2/3/4 indicate a lower window, compass tiles and labels.
    void layout(unsigned run,unsigned serial,unsigned code) noexcept {
        if(run && active()==run)layouts_[serial%rows].put(run,serial,code);
    }
    void submitted(double when) noexcept {if(permitted_)release.signal(when);}
    static constexpr unsigned budget=4u<<20;
    unsigned active() const noexcept {return active_.load(std::memory_order_acquire);}
    bool twice() const noexcept {return active() && twice_.load(std::memory_order_relaxed);}
    unsigned period() const noexcept {return period_.load(std::memory_order_relaxed);}
    unsigned configured() const noexcept {return limit_;} // display thread only, including before warmup
    bool service() const noexcept {return service_.load(std::memory_order_relaxed);}
    void pace(bool ready) noexcept {
        permitted_=phase_ && ready;
        if(!permitted_)release.signal(0.);
        period_.store(ready?limit_:0,std::memory_order_relaxed);
    }
    bool begin(const char* name,unsigned run,bool duplicate,unsigned delay=0,bool service=false,bool phase=false) noexcept {
        const std::lock_guard guard(lock_);
        if(phase && (delay || duplicate || service))return false;
        if(delay && (duplicate || !PictureDelay::supported(delay)))return false;
        if(service && delay!=28 && delay!=30)return false;
        if(!run || file_ || !name || fopen_s(&file_,name,"wx") || !file_)return false;
        count_=dropped_=0;
        for(auto& slot:layouts_)slot.value.store(0,std::memory_order_relaxed);
        twice_=duplicate;
        phase_=phase;
        limit_=delay;
        service_=service;
        pace(false);
        active_.store(run,std::memory_order_release);
        return true;
    }
    void push(unsigned run,unsigned eyes,unsigned serial,double issued,double start,double end,
              double seen,const CopyFrame& frame,const CopyIssue& issue) noexcept {
        if(!run || active()!=run)return;
        const std::lock_guard guard(lock_);
        if(active()!=run)return;
        if(count_==data_.size()) {++dropped_;return;}
        data_[count_++]={eyes,serial,issued,start,end,seen,eyes?CopyFrame{}:frame,issue};
    }
    void close() noexcept {
        phase_=false;
        pace(false);
        const unsigned run=active_.exchange(0);
        const bool withAdmission=shadow.close(run);
        service_=false;
        const std::lock_guard guard(lock_);
        limit_=0;
        if(!file_)return;
        std::fputs("eye id issued start end seen copies bytes vertices poses fallback duplicates pages twice "
                   "known immutable immutableBytes aliases aliasBytes finished handed shift kind limit "
                   "offers released lateUs flushUs hudN hudProgram hudW hudH hudSceneW hudSceneH "
                   "hudFlags hudHistory hudLayout stageSample stageMarks",file_);
        if(withAdmission)
            std::fputs(" qaRun qaAtUs qaAdopted qaCaptured qaImported qaConsumed qaFlags",file_);
        std::fputc('\n',file_);
        unsigned remaining=budget-1024; // header, trailer and CRLF headroom
        for(unsigned i=0;i<count_;++i) {
            const auto& r=data_[i];
            const auto& f=r.frame;
            const auto& t=r.issue;
            const unsigned result=!r.stream && t.hudN==1 ? layouts_[r.serial%rows].get(run,r.serial) : 0;
            char line[640];
            int n=std::snprintf(line,sizeof line,
                "%u %u %.6f %.6f %.6f %.6f %u %u %u %u %u %u %u %u %u %u %u %u %u "
                "%.6f %.6f %.6f %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u\n",
                r.stream,r.serial,r.issued,r.start,r.end,r.seen,f.copies,f.bytes,f.vertices,
                f.poses,f.fallback,f.duplicates,f.pages,unsigned(f.twice),
                f.known,f.immutable,f.immutableBytes,f.aliases,f.aliasBytes,
                r.issue.finished,r.issue.handed,r.issue.shift,r.issue.kind,r.issue.limit,
                f.offers,f.released,f.lateUs,f.flushUs,t.hudN,t.hudProgram,t.hudW,t.hudH,t.hudSceneW,
                t.hudSceneH,t.hudFlags,t.hudHistory,result,t.stageSample,t.stageMarks);
            if(withAdmission && n>0 && unsigned(n)<sizeof line) {
                const auto& a=f.admission;
                const auto room=sizeof line-unsigned(n)+1;
                // Overwrite the original LF. Include the replacement LF in n.
                const int extra=std::snprintf(line+n-1,room," %u %llu %u %u %u %u %u\n",
                    a.run,static_cast<unsigned long long>(a.atUs),a.adopted,a.captured,
                    a.imported,a.consumed,a.flags);
                if(extra<=0 || unsigned(extra)>=room){dropped_+=count_-i;break;}
                n+=extra-1;
            }
            if(n<=0 || unsigned(n)>=sizeof line || unsigned(n)+1>remaining ||
               std::fputs(line,file_)==EOF) {dropped_+=count_-i;break;}
            remaining-=unsigned(n)+1;
        }
        std::fprintf(file_,"# dropped %u\n",dropped_);
        std::fclose(file_);file_=nullptr;
    }
};
inline CopyTimeline copyTimeline;
} // namespace vr::audit
