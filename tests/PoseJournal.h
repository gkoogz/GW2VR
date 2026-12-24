#pragma once
#include "RigidScene.h"
#include <atomic>
#include <cstdio>
#include <mutex>

namespace vr {
// What became of the player's pose in each game frame. The game thread
// opens one record per world frame and the presentation thread marks what
// it showed. Every frame ends up in exactly one row of the report, so the
// rows add up to the number of game frames. Observation only.
class PoseJournal {
public:
    enum Fate : unsigned { Shown, Overtaken, Held, Withheld, Incomplete, Expired, NoSlot, CutOff, fates };
    enum Motion : unsigned { Still, Turning, Moving, motions };
    enum Mark : uint16_t { Copied=1, Waited=2, Offered=4, Refused=8, Partial=16, Whole=32, Late=64, Seen=128, Cut=256, Ahead=512, Disputed=1024,
        Overtook=Offered|Whole|Ahead }; // a newer one of his was there first
    // Why the camera of a pose could not be explained, see ViewRegistration.
    struct Dispute {
        unsigned count{},reason[scenery::Registration::refusals]{},witnesses{};
        // Which report the draws agree with. The four before this frame,
        // its own, the next one, a place between two of them, or none.
        unsigned report[6]{},between{},none{};
        float metres{},degrees{},step{},gap{};
    };
    struct Report {
        unsigned frames[motions][fates]{};
        float age{}; // of a pose when it was first shown, summed
        Dispute dispute;
        unsigned count(unsigned fate) const noexcept {
            unsigned n=0;
            for(const auto& m:frames) n+=m[fate];
            return n;
        }
        unsigned all(unsigned motion) const noexcept {
            unsigned n=0;
            for(auto v:frames[motion]) n+=v;
            return n;
        }
        unsigned total() const noexcept {return all(Still)+all(Turning)+all(Moving);}
        void describe(char* out,size_t bytes) const noexcept {
            const auto n=std::max(1u,total());
            std::snprintf(out,bytes,"Game frames %u. Pose shown %u (%.0f%%), first at %.0f ms. Overtaken %u, held for a scene %u, withheld %u, incomplete %u, expired %u, not copied %u, cut off %u. Shown of moving %u/%u, turning %u/%u, still %u/%u.",
                total(),count(Shown),100.f*count(Shown)/n,age/std::max(1u,count(Shown)),count(Overtaken),count(Held),count(Withheld),
                count(Incomplete),count(Expired),count(NoSlot),count(CutOff),frames[Moving][Shown],all(Moving),
                frames[Turning][Shown],all(Turning),frames[Still][Shown],all(Still));
        }
        void explain(char* out,size_t bytes) const noexcept {
            const auto& d=dispute;
            const float n=float(std::max(1u,d.count));
            std::snprintf(out,bytes,"Withheld poses %u. Not near %u, tilted %u, no step %u, off the step %u, arm %u. Witnesses %.0f, off by %.3f m %.3f deg, step %.3f m after %.0f ms. Draws agree with report -4/-3/-2/-1/own/next %u/%u/%u/%u/%u/%u, between two %u, none %u.",
                d.count,d.reason[1],d.reason[2],d.reason[3],d.reason[4],d.reason[5],d.witnesses/n,d.metres/n,d.degrees/n,d.step/n,d.gap/n,
                d.report[0],d.report[1],d.report[2],d.report[3],d.report[4],d.report[5],d.between,d.none);
        }
    };
private:
    static constexpr unsigned size=1024,looks=32;
    struct Row {
        std::atomic<unsigned> id{};
        std::atomic<uint16_t> marks{};
        std::atomic<float> age{};
        uint8_t motion{};
        double clock{};
    };
    struct Look {unsigned id{};scenery::Rigid pose;scenery::Point feet;float step{},gap{};};
    std::array<Row,size> rows_{};
    std::array<Look,looks> looks_{}; // game thread only
    unsigned newest_{},next_{1};
    double last_{};
    std::atomic<unsigned> cut_{};
    std::mutex guard_;
    Dispute dispute_;
    Row* row(unsigned id) noexcept {
        auto& r=rows_[id%size];
        return id && r.id.load(std::memory_order_acquire)==id ? &r : nullptr;
    }
    static Fate settle(unsigned m) noexcept {
        if(m&Seen) return Shown;
        if((m&Refused) && !(m&Offered)) return Withheld;
        if(m&Cut) return CutOff;
        if((m&Partial) && !(m&Whole)) return Incomplete;
        if((m&Waited) && !(m&Ahead)) return Held; // his part may have gone ahead
        if(m&Offered) return Overtaken;
        return m&Copied ? Expired : NoSlot;
    }
public:
    // Game thread, once per finished world frame.
    unsigned open(const good_render::Camera& camera,const WalkAvatar& player,double clock) noexcept {
        const auto pose=scenery::Rigid::from(camera);
        const auto& before=looks_[newest_%looks];
        const bool turned=newest_ && !scenery::nearPoint(before.pose.z,pose.z,.0035f);
        const auto step=scenery::Point::read(player.step);
        ++newest_;
        looks_[newest_%looks]={newest_,pose,scenery::Point::read(player.position),std::sqrt(step.norm2()),last_>0?float(clock-last_):0.f};
        last_=clock;
        auto& r=rows_[newest_%size];
        r.id.store(0,std::memory_order_relaxed);
        r.marks.store(0,std::memory_order_relaxed);r.age.store(0,std::memory_order_relaxed);
        r.motion=uint8_t(player.moving || step.norm2()>0 ? Moving : turned ? Turning : Still);
        r.clock=clock;
        r.id.store(newest_,std::memory_order_release);
        return newest_;
    }
    void mark(unsigned id,unsigned marks) noexcept {
        if(auto* r=row(id)) r->marks.fetch_or(uint16_t(marks),std::memory_order_relaxed);
    }
    // Presentation thread. Only the first pair that shows it counts.
    void shown(unsigned id,double age) noexcept {
        if(auto* r=row(id)) if(!(r->marks.fetch_or(Seen,std::memory_order_relaxed)&Seen))
            r->age.store(float(std::clamp(age,0.,2000.)),std::memory_order_relaxed);
    }
    // A complete scene stayed off the display. Poses up to the next one
    // that is adopted had nowhere to go.
    void cut(unsigned id) noexcept {
        unsigned none=0;
        if(id) cut_.compare_exchange_strong(none,id);
    }
    void adopted(unsigned id) noexcept {
        for(unsigned i=cut_.exchange(0);i && i<id && id-i<size;++i) mark(i,Cut);
    }
    // Game thread. The view is what the draws themselves agree on. One
    // frame can be refused in several packets and is counted once.
    void dispute(unsigned id,const scenery::Rigid& view,const scenery::Registration& fit) noexcept {
        const auto& own=looks_[id%looks];
        auto* r=row(id);
        if(!r || own.id!=id || (r->marks.fetch_or(Disputed,std::memory_order_relaxed)&Disputed)) return;
        std::lock_guard lock(guard_);
        auto& d=dispute_;
        ++d.count;++d.reason[std::min(fit.refusal,scenery::Registration::refusals-1)];
        d.witnesses+=fit.inliers;
        d.metres+=std::sqrt((view.p-own.pose.p).norm2());
        d.degrees+=2*std::asin(std::min(1.f,.5f*std::sqrt((view.z-own.pose.z).norm2())))*57.29578f;
        d.step+=own.step;d.gap+=own.gap;
        const auto at=[&](unsigned i)->const Look* {
            if(id+i<5) return nullptr;
            const auto& l=looks_[(id+i-4)%looks];
            return l.id==id+i-4 ? &l : nullptr;
        };
        for(unsigned i:{4u,3u,5u,2u,1u,0u}) if(const auto* l=at(i);l && view.agrees(l->pose,.0003f,.012f)) {++d.report[i];return;}
        for(unsigned i=0;i<5;++i) if(const auto *a=at(i),*b=at(i+1);a && b) {
            const auto way=b->pose.p-a->pose.p,turn=b->pose.z-a->pose.z;
            const bool walks=way.norm2()>turn.norm2();
            const float t=walks ? (view.p-a->pose.p).dot(way)/way.norm2() :
                          turn.norm2()>0 ? (view.z-a->pose.z).dot(turn)/turn.norm2() : -1;
            if(t>0 && t<1 && scenery::nearPoint(a->pose.p+way*t,view.p,.02f) &&
               scenery::nearPoint(a->pose.z+turn*t,view.z,.002f)) {++d.between;return;}
        }
        ++d.none;
    }
    // Game thread. Frames too young to be decided stay for the next call.
    Report take(double now,double wait=500) noexcept {
        Report out;
        // After a pause every frame has been counted and next_ is one ahead.
        if(next_+size<=newest_) next_=newest_-size+1;
        for(;next_<=newest_;++next_) {
            const auto& r=rows_[next_%size];
            if(now-r.clock<wait) break;
            const auto fate=settle(r.marks.load(std::memory_order_relaxed));
            ++out.frames[r.motion][fate];
            if(fate==Shown) out.age+=r.age.load(std::memory_order_relaxed);
        }
        std::lock_guard lock(guard_);
        out.dispute=std::exchange(dispute_,{});
        return out;
    }
};
} // namespace vr
