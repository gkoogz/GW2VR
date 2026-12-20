#pragma once
// A draw family is a shader pair and a small amount of pipeline state.
// It deliberately has no object name, coordinates, pointers, or shader bytes.
// A submission measures work requested of a GPU, never pixel visibility.
#include <array>
#include <atomic>
#include <algorithm>
#include <cstdint>
#include <memory>
#include <ostream>
#include <string_view>
#include "SpatialRows.h"
#include "PairStats.h"

namespace vr::ledger {
enum Route : uint8_t {
    Between, Late, Disabled, State, Primitive, Shader, Layout, Streams,
    Ceiling, Allocation, Learning, Mesh, Overlay, Surface, Position, Pulse, Routes
};
enum Milestone : uint8_t {
    Resolved, Material, Prepared, Left, Right, Both,
    // Sparse source-camera samples in front of solid depth. These count
    // geometric associations, not ownership of an alpha-composited pixel.
    Tagged, Changed, Missing, Severe, TooBright, CentralError, Milestones
};
struct Counters {
    std::atomic<uint32_t> counts[Milestones]{};
    void add(Milestone i) noexcept {counts[i].fetch_add(1,std::memory_order_relaxed);}
};
struct Ticket {
    Counters* counters{}; // Owned by the session until after both workers join.
    void add(Milestone i) const noexcept {if(counters) counters->add(i);}
};
struct Submission {
    Ticket ticket;
    mutable uint8_t mask{};
    void issue(unsigned eye) const noexcept {
        if(!ticket.counters || eye>1 || (mask & (1u<<eye))) return;
        mask|=uint8_t(1u<<eye);
        ticket.add(eye?Right:Left);
        if(mask==3) ticket.add(Both);
    }
};
// Display callbacks can issue several passes, or reuse an older scene.
// One draw counts once for each eye, including a left/right split pass.
inline thread_local unsigned eyeIndex=2;
struct EyeScope {
    unsigned previous{eyeIndex};
    explicit EyeScope(unsigned index) noexcept {eyeIndex=index;}
    ~EyeScope() {eyeIndex=previous;}
};
inline thread_local Ticket current{};
inline thread_local Route drawRoute{State};
inline void mark(Route r) noexcept {
    if(current.counters && drawRoute!=Mesh && drawRoute!=Overlay) drawRoute=r;
}
struct Key {
    uint64_t vertex{},pixel{};
    uint32_t flags{}; // indexed, instanced, topology, depth, blend, stage
    bool operator==(const Key& k) const noexcept {
        return vertex==k.vertex && pixel==k.pixel && flags==k.flags;
    }
    uint32_t hash() const noexcept {
        auto h=vertex^((pixel<<23)|(pixel>>41))^(uint64_t(flags)*0x9e3779b97f4a7c15ull);
        h=(h^(h>>30))*0xbf58476d1ce4e5b9ull;
        h=(h^(h>>27))*0x94d049bb133111ebull;
        return uint32_t(h^(h>>31));
    }
};
struct Family {Key key{}; Counters counters;};
struct Index {
    static constexpr unsigned limit=4096;
    Family members[limit+1]{};
    uint16_t slot[limit*2]{};
    unsigned used{};
    // Single producer, append only. Readers never touch the hash table.
    uint16_t locate(const Key& k) noexcept {
        const auto start=k.hash();
        for(unsigned i=0;i<64;++i) {
            auto& at=slot[(start+i)%(limit*2)];
            if(!at) {
                if(used==limit) break;
                at=uint16_t(++used);
                members[at].key=k;
                return at;
            }
            if(members[at].key==k) return at;
        }
        return 0;
    }
};
struct Event {
    uint16_t id{};
    Route route{};
    bool armed{};
};
struct Frame {
    static constexpr unsigned capacity=8192;
    uint64_t serial{},tick{};
    uint32_t count{},overflow{},inspected{},rejected{},dispatches{};
    bool running{},captured{},color{},ended{},valid{};
    Event events[capacity];
    void clear() noexcept {
        count=overflow=inspected=rejected=dispatches=0;
        running=captured=color=ended=valid=false;
    }
    void add(uint16_t id,Route r,bool armed) noexcept {
        captured|=armed;
        if(id && count<capacity) events[count++]={id,r,armed};
        else ++overflow;
    }
};
struct Stats {
    uint32_t routes[Routes]{};
    uint32_t frames{},sampled{},stageFrames{},count{},peak{},armed{},between{};
    uint32_t runs{},brief{},blind{},unstaged{},rescued{},impulses{};
    uint32_t through[Milestones]{};
    uint64_t first{},last{};
};
struct Run {
    unsigned calls{},length{},prior{},before{};
    bool armed{},staged{},pulse{},any{},anyPulse{},anyArmed{};
    bool cut{},priorCaptured{};
    // Only closed, uninterrupted runs bounded by two good frames qualify.
    // A simultaneous second emitter can share a key. Count brief call-count
    // peaks separately, never equate a peak with a specific particle.
    void advance(Stats& s,uint64_t tick,bool boundary) noexcept {
        if(boundary) {
            length=prior=before=0;
            cut=true;
        }
        if(!boundary && prior>calls && prior>before && !priorCaptured) ++s.impulses;
        before=prior; prior=calls; priorCaptured=armed;
        if(calls) {
            if(!s.frames) s.first=tick;
            s.last=tick;
            ++s.frames;
            s.sampled+=armed;
            s.stageFrames+=staged;
            s.count+=calls;
            s.peak=std::max(s.peak,calls);
            if(!length) {any=anyPulse=anyArmed=false;}
            ++length;
            any|=staged; anyPulse|=pulse; anyArmed|=armed;
        } else {
            if(length && !cut) {
                ++s.runs;
                if(length<=3) {
                    ++s.brief;
                    s.blind+=!anyArmed;
                    s.unstaged+=!any;
                    s.rescued+=anyPulse && !anyArmed;
                }
            }
            cut=false; length=0;
        }
        calls=0; armed=staged=pulse=false;
    }
};
struct Window {
    uint64_t first{},last{},frames{},observed{},armed{},incomplete{},dropped{},overflow{},desktop{},
        rejected{},calls{},noMarker{},noEnd{},stereo{},pulsed{};
    uint64_t maxGap{},gap{};
};
// Keep the original, flat game's population independent of the stereo
// denominator. An unpaired desktop appearance says nothing about VR success.
struct DesktopCatalog {
    struct Group {
        uint32_t count{},frames{},peak{},runs{},brief{},peaks{};
        unsigned calls{},last{},before{},length{};
        bool cut{};
        void advance(bool boundary) noexcept {
            if(boundary) {length=last=before=0;cut=true;}
            if(last>before && last>calls) ++peaks;
            before=last;
            last=calls;
            if(calls) {
                ++frames; count+=calls;
                peak=std::max(peak,calls);
                ++length;
            } else {
                if(length && !cut) {++runs;brief+=length<=3;}
                cut=false;
                length=0;
            }
            calls=0;
        }
    };
    Group groups[Index::limit+1]{};
    unsigned high{};
    bool boundary{true};
    void accept(const Frame& f) noexcept {
        for(unsigned i=0;i<f.count;++i) {
            unsigned id=f.events[i].id;
            high=std::max(high,id);
            ++groups[id].calls;
        }
        for(unsigned i=1;i<=high;++i) groups[i].advance(boundary);
        boundary=false;
    }
    unsigned write(std::ostream& out,const Index& table) {
        unsigned rows=0;
        for(unsigned i=1;i<=high;++i) {
            auto& g=groups[i];
            if(!g.count && !g.runs && !g.peaks) continue;
            const auto& k=table.members[i].key;
            out<<"C\t"<<std::hex<<k.vertex<<'\t'<<k.pixel<<std::dec<<'\t'<<k.flags
               <<'\t'<<g.frames<<'\t'<<g.count<<'\t'<<g.peak<<'\t'<<g.runs
               <<'\t'<<g.brief<<'\t'<<g.peaks<<'\n';
            g.count=g.frames=g.peak=g.runs=g.brief=g.peaks=0;
            ++rows;
        }
        return rows;
    }
};
struct Totals {
    DesktopCatalog catalog;
    Window window;
    Run run[Index::limit+1]{};
    Stats report[Index::limit+1]{};
    unsigned high{};
    bool boundary{true};
    uint64_t lastSerial{};
    void accept(const Frame& f) noexcept {
        auto& w=window;
        if(!w.frames) w.first=f.tick;
        ++w.frames;
        w.last=f.tick;
        w.observed+=f.inspected;
        w.calls+=f.count;
        w.rejected+=f.rejected;
        w.overflow+=f.overflow;
        if(lastSerial && f.serial!=lastSerial+1) {
            const auto expected=lastSerial+1;
            if(f.serial>expected) w.dropped+=f.serial-expected;
            boundary=catalog.boundary=true;
        }
        lastSerial=f.serial;
        if(!f.valid || !f.color || f.overflow) {
            if(!f.valid) ++w.incomplete;
            else if(!f.color) ++w.noMarker;
            boundary=catalog.boundary=true;
            w.gap=0;
            return;
        }
        if(!f.running) {
            ++w.desktop;
            w.noEnd+=!f.ended;
            catalog.accept(f);
            boundary=true;
            w.gap=0;
            return;
        }
        catalog.boundary=true;
        ++w.stereo;
        w.noEnd+=!f.ended;
        w.armed+=f.captured;
        w.pulsed+=f.dispatches!=0;
        if(f.captured || boundary) w.gap=0;
        if(!f.captured) ++w.gap;
        w.maxGap=std::max(w.maxGap,w.gap);
        for(unsigned i=0;i<f.count;++i) {
            const auto& e=f.events[i];
            high=std::max(high,unsigned(e.id));
            auto& s=report[e.id];
            auto& r=run[e.id];
            ++s.routes[e.route];
            s.armed+=e.armed;
            s.between+=!e.armed;
            ++r.calls;
            r.armed|=e.armed;
            r.staged|=e.route>=Mesh;
            r.pulse|=e.route==Pulse;
        }
        for(unsigned i=1;i<=high;++i) run[i].advance(report[i],f.tick,boundary);
        boundary=false;
    }
    // Writes independent deltas. A preparation or display can land one or
    // more windows after staging. Preserve the burst state between windows.
    unsigned write(std::ostream& out,const Index& table,uint64_t session,uint32_t part,
                   SpatialRows* spatial=nullptr,PairStats* pairs=nullptr,
                   std::string_view appendix={},unsigned extraRows=0) {
        auto& w=window;
        out<<"W\t1\t"<<session<<'\t'<<part<<'\t'<<w.first<<'\t'<<w.last<<'\t'<<w.frames
           <<'\t'<<w.stereo<<'\t'<<w.armed<<'\t'<<w.maxGap<<'\t'<<w.desktop<<'\t'<<w.incomplete
           <<'\t'<<w.noMarker<<'\t'<<w.noEnd<<'\t'<<w.dropped<<'\t'<<w.overflow
           <<'\t'<<w.observed<<'\t'<<w.rejected<<'\t'<<w.calls<<'\t'<<w.pulsed<<'\n';
        unsigned rows=0;
        for(unsigned i=1;i<=high;++i) {
            auto& s=report[i];
            auto& item=table.members[i];
            bool present=s.frames || s.runs || s.impulses;
            for(unsigned j=0;j<Milestones;++j) {
                auto value=item.counters.counts[j].load(std::memory_order_relaxed);
                const auto delta=value-s.through[j];
                s.through[j]=value;
                present|=delta!=0;
                // Stage deltas are written below. Reuse a local row since
                // a scene may be submitted in both eyes while flushing.
                deltas_[j]=delta;
            }
            if(!present) continue;
            ++rows;
            out<<"D\t"<<std::hex<<item.key.vertex<<'\t'<<item.key.pixel<<std::dec<<'\t'<<item.key.flags
               <<'\t'<<s.first<<'\t'<<s.last<<'\t'<<s.frames<<'\t'<<s.sampled<<'\t'<<s.stageFrames
               <<'\t'<<s.count<<'\t'<<s.peak<<'\t'<<s.armed<<'\t'<<s.between<<'\t'<<s.runs<<'\t'<<s.brief
               <<'\t'<<s.blind<<'\t'<<s.unstaged<<'\t'<<s.rescued<<'\t'<<s.impulses;
            for(auto v:s.routes) out<<'\t'<<v;
            for(auto v:deltas_) out<<'\t'<<v;
            out<<'\n';
            Stats fresh{};
            std::copy_n(s.through,Milestones,fresh.through);
            s=fresh;
        }
        if(extraRows) {out<<appendix; rows+=extraRows;}
        rows+=catalog.write(out,table);
        if(spatial) rows+=spatial->write(out);
        if(pairs) rows+=pairs->write(out);
        out<<"E\t"<<session<<'\t'<<part<<'\t'<<rows<<'\n';
        const auto gap=window.gap;
        window={};
        window.gap=gap;
        return rows;
    }
private:
    uint32_t deltas_[Milestones]{};
};
} // namespace vr::ledger
