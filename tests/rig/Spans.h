#pragma once
// Test rig only. Producers never write files or wait for a consumer. The
// rig's disk worker owns the CSVs. All times share the steady clock.
#ifdef GW2VR_RIG
#include "LiveSwitch.h"
#include "MaterialSources.h"
#include "ShaderLink.h"
#include "LocalFiles.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_set>

namespace vr::spans {
inline LiveSwitch enabled{"scene-times",false};
inline double now() noexcept {
    return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

template<typename T,unsigned Capacity=1024>
class Queue {
    std::array<T,Capacity> data{};
    std::atomic_flag writing=ATOMIC_FLAG_INIT;
    std::atomic<uint32_t> put{},read{};
    std::atomic<uint32_t> missed{};
public:
    void push(const T& item) noexcept {
        // A new builder can start on a different thread. Reject an overlapping
        // producer rather than imposing a wait on either one.
        if(writing.test_and_set(std::memory_order_acquire)) {++missed;return;}
        const auto index=put.load(std::memory_order_relaxed);
        if(index-read.load(std::memory_order_acquire)<Capacity) {
            data[index%Capacity]=item;
            put.store(index+1,std::memory_order_release);
        } else ++missed;
        writing.clear(std::memory_order_release);
    }
    bool pop(T& item) noexcept {
        const auto index=read.load(std::memory_order_relaxed);
        if(index==put.load(std::memory_order_acquire))return false;
        item=data[index%Capacity];
        read.store(index+1,std::memory_order_release);
        return true;
    }
    unsigned lost() const noexcept {return missed.load();}
};
struct Part {
    double total{},longest{};
    unsigned count{};
    void add(double ms) noexcept {++count;total+=ms;longest=std::max(longest,ms);}
};
struct Builder {
    unsigned scene{},draws{},links{},baked{};
    unsigned creates{},hits{},indexRows{},indexBytes{},indexReuse{},madeIndices{},madeVertices{},madeConstants{};
    unsigned placementRows{},placementBytes{},madePlacements{};
    size_t vertexSize{},instanceSize{},resident{},cacheRecords{},scratch{};
    double ibMs{},vbMs{},placementMs{},constantsMs{},surfaceMs{};
    unsigned examined{},attempted{},ready{},early{};
    size_t total{},lights{},blocks{},images{},stream{},packed{},later{},vertices{};
    double begin{},end{},program{},buffer{},image{},block{};
    Part prepare,lookup,gs,vs,ps;
};
struct Eye {
    uint64_t frame{};
    unsigned scene{},generation{},age{},programs{},width{};
    double end{},prediction{},wait{},start{},setup{},eyes{},submit{},flush{},acquire{},launch{},held{};
    double fence{},decode{},queue{},upload{},build{},adopt{};
};
inline LiveSwitch watchDrive{"steering-times",false};
// Source-camera feedback in the rig. Times are steady milliseconds,
// rotations in radians in the game's yaw convention. No cursor position,
// window title, button binding, character identity or location.
struct Steering {
    double at{},inputTime{},stamp{},prediction{},seq{},tick{},sample{},validRate{},grip{},moving{};
    double yaw{},pitch{},rate{},lift{},desk{},deskRate{},camera{},tilt{},body{},sweep{},sweepTilt{};
    double delay{},period{},smooth{},elapsed{},interval{},packet{},packetYaw{},packetPitch{},age{},filteredAge{};
    double secant{},lead{},pan{},horizon{},bound{},preparation{},error{},speed{},allowance{};
    double gain{},coast{},pending{},confirmed{},dx{},dy{},foreign{},failed{};
};
inline Queue<Steering> steered;
struct TimingMark {
    double at{};
    uint64_t sequence{};
    uint32_t tick{},phase{};
};
inline LiveSwitch samplePhases{"camera-phases",false};
inline Queue<TimingMark> phases;
struct Transfer {
    unsigned scene{},lane{},prefetched{};
    double began{},sealed{},gpu{},read{},sent{},received{},lights{},uploaded{},launch{};
};
inline Queue<Transfer> transfers;
inline Queue<Builder> built;
inline Queue<Eye> shown;
// Measure the handoff on the eye thread independently of the builder.
// Empty stages stay at zero so a skipped pass cannot inherit a duration.
struct Adoption {
    unsigned scene{};
    double start{},surface{},readers{},outline{},separate{},history{},casters{},swap{};
    size_t eligible{},distinct{},gross{},kept{},shared{},page{},light{},texture{},touched{},admitted{};
};
inline thread_local Adoption* onAdoption{};
inline Queue<Adoption> adopted;
struct AdoptionTrace {
    Adoption row;
    double last{};
    explicit AdoptionTrace(unsigned id) noexcept {
        if(enabled.on()) {row.scene=id;row.start=last=now();onAdoption=&row;}
    }
    ~AdoptionTrace(){if(onAdoption==&row) onAdoption=nullptr;}
    void split(double Adoption::* part) noexcept {
        if(!row.scene) return;
        const auto t=now();
        row.*part=t-last;last=t;
    }
    void finish() noexcept {
        if(!row.scene) return;
        split(&Adoption::swap);
        if(onAdoption==&row) onAdoption=nullptr;
        adopted.push(row);
        row.scene=0;
    }
};
inline thread_local Builder* active{};
// Interface only. Neither the program nor any game data is recorded.
struct Layout {char name[1024]{};unsigned scene{};};
inline Queue<Layout> interfaces,registrations;
inline LiveSwitch survey{"registered-layouts",false};
// A candidate is a supported output signature, not proof that the game
// uses the material in the world. Keep them in separate files.
inline void observeRegistrations(const std::shared_ptr<MaterialSources>& catalog) noexcept {
    if(!catalog || !active || !survey.on()) return;
    try {
        for(unsigned i=0;i<4;++i) {
            std::shared_ptr<const std::vector<uint8_t>> code;
            if(!catalog->poll(code)) break;
            if(!code) continue;
            const auto key=MaterialLinkCache::interfaceOf(code->data(),code->size());
            if(key.empty() || key.size()>=sizeof(Layout::name)) continue;
            Layout l;l.scene=active->scene;
            std::memcpy(l.name,key.data(),key.size());
            registrations.push(l);
        }
    } catch(...) {}
}
template<class Cache> void observe(const Cache& cache) noexcept {
    if(!active)return;
    try {
        thread_local std::unordered_set<std::string> seen;
        cache.layoutNames([&](const std::string& k){
            if(seen.size()>=512 || k.size()>=sizeof(Layout::name) || !seen.emplace(k).second)return;
            Layout l;l.scene=active->scene;
            std::memcpy(l.name,k.data(),k.size());
            interfaces.push(l);
        });
    } catch(...) {}
}
struct Scope {
    Builder row{};
    Scope(unsigned id,double begin) noexcept {
        if(!enabled.on())return;
        row.scene=id;row.begin=begin;active=&row;
    }
    Scope(const Scope&)=delete;
    Scope& operator=(const Scope&)=delete;
    ~Scope() {if(active==&row)active=nullptr;}
    template<class Scene> void finish(const Scene& renderer,double end) noexcept {
        if(active!=&row)return;
        row.end=end;row.draws=unsigned(renderer.count());
        row.program=renderer.programMs();row.buffer=renderer.bufferMs();
        row.image=renderer.imageMs();row.block=renderer.blockMs();
        built.push(row);
    }
};
struct Elapsed {
    double* sum;
    double begin;
    explicit Elapsed(double Builder::* field) noexcept:
        sum(active?&(active->*field):nullptr),begin(sum?now():0.) {}
    ~Elapsed() {if(sum)*sum+=now()-begin;}
    Elapsed(const Elapsed&)=delete;
    Elapsed& operator=(const Elapsed&)=delete;
};
struct Section {
    Part& part;
    double begin;
    explicit Section(Part& p):part(p),begin(now()){}
    ~Section(){part.add(now()-begin);}
};
template<class F>
auto measure(Part Builder::* field,F f) {
    if(!active)return f();
    Section timer(active->*field);
    return f();
}

// The cap is per file and per rig session. A short recording at 90 Hz
// should take under 2 MiB per minute. Include overflow counts in each row.
template<class T,class F>
void write(Queue<T>& q,unsigned& n,const char* file,const char* heading,F print) noexcept {
    T row{};
    if(!q.pop(row)) return;
    FILE* out=nullptr;
    if(n<120000) rigfiles::open(&out,file,L"a");
    if(out && !n)std::fprintf(out,"%s\n",heading);
    unsigned count=0;
    do {
        if(out && n<120000) {print(out,row,q.lost());++n;}
    } while(++count<1024 && q.pop(row));
    if(out)std::fclose(out);
}
inline void drain() noexcept {
    static unsigned a=0,b=0,c=0,d=0,e=0;
    static unsigned transferCount=0;
    write(transfers,transferCount,"transfers.csv","scene,lane,prefetched,began,sealed,gpu,read,sent,received,lights,uploaded,launch,lost",
        [](FILE* f,const Transfer& r,unsigned lost) {
            std::fprintf(f,"%u,%u,%u,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%u\n",
                r.scene,r.lane,r.prefetched,r.began,r.sealed,r.gpu,r.read,r.sent,r.received,
                r.lights,r.uploaded,r.launch,lost);
        });
    static unsigned phaseCount=0;
    write(phases,phaseCount,"camera-phases.csv","at,seq,tick,phase,lost",
        [](FILE* f,const TimingMark& r,unsigned lost) {
            std::fprintf(f,"%.4f,%llu,%u,%u,%u\n",r.at,r.sequence,r.tick,r.phase,lost);
        });
    static unsigned steeringCount=0;
    write(steered,steeringCount,"steering.csv",
        "at,inputTime,stamp,prediction,seq,tick,sample,validRate,grip,moving,yaw,pitch,rate,lift,desk,deskRate,camera,tilt,body,sweep,sweepTilt,delay,period,smooth,elapsed,interval,packet,packetYaw,packetPitch,age,filteredAge,secant,lead,pan,horizon,bound,preparation,error,speed,allowance,gain,coast,pending,confirmed,dx,dy,foreign,failed,lost",
        [](FILE* f,const Steering& r,unsigned lost) {
            for(double v:{r.at,r.inputTime,r.stamp,r.prediction,r.seq,r.tick,r.sample,r.validRate,r.grip,r.moving,
                r.yaw,r.pitch,r.rate,r.lift,r.desk,r.deskRate,r.camera,r.tilt,r.body,r.sweep,r.sweepTilt,
                r.delay,r.period,r.smooth,r.elapsed,r.interval,r.packet,r.packetYaw,r.packetPitch,r.age,r.filteredAge,
                r.secant,r.lead,r.pan,r.horizon,r.bound,r.preparation,r.error,r.speed,r.allowance,
                r.gain,r.coast,r.pending,r.confirmed,r.dx,r.dy,r.foreign,r.failed})
                std::fprintf(f,"%.12g,",v);
            std::fprintf(f,"%u\n",lost);
        });
    write(adopted,e,"adoptions.csv","scene,start,surface,readers,outline,separate,history,casters,swap,eligible,distinct,gross,kept,shared,page,light,texture,touched,admitted,lost",
        [](FILE* f,const Adoption& r,unsigned lost){
            std::fprintf(f,"%u,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%u\n",
                         r.scene,r.start,r.surface,r.readers,r.outline,r.separate,r.history,r.casters,r.swap,
                         r.eligible,r.distinct,r.gross,r.kept,r.shared,r.page,r.light,r.texture,r.touched,r.admitted,lost);
        });
    write(registrations,d,"registered.csv","scene,lost,layout",[](FILE* f,const Layout& l,unsigned lost){
        std::fprintf(f,"%u,%u,%s\n",l.scene,lost,l.name);
    });
    write(interfaces,c,"layouts.csv","scene,lost,layout",[](FILE* f,const Layout& l,unsigned lost){
        std::fprintf(f,"%u,%u,%s\n",l.scene,lost,l.name);
    });
    write(built,a,"builders.csv",
        "scene,draws,links,begin,end,program,buffer,image,block,prepareN,prepare,preparePeak,lookupN,lookup,lookupPeak,gsN,gs,gsPeak,vsN,vs,vsPeak,psN,ps,psPeak,baked,examined,attempted,ready,early,total,lights,blocks,images,stream,packed,later,vertices,creates,hits,indexRows,indexBytes,indexReuse,madeIndices,madeVertices,madeConstants,placementRows,placementBytes,madePlacements,vertexSize,instanceSize,resident,cacheRecords,scratch,ibMs,vbMs,placementMs,constantsMs,surfaceMs,lost",
        [](FILE* f,const Builder& r,unsigned lost){
            std::fprintf(f,"%u,%u,%u,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f",r.scene,r.draws,r.links,r.begin,r.end,r.program,r.buffer,r.image,r.block);
            for(auto& part:{r.prepare,r.lookup,r.gs,r.vs,r.ps})std::fprintf(f,",%u,%.4f,%.4f",part.count,part.total,part.longest);
            std::fprintf(f,",%u,%u,%u,%u,%u,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%zu,%zu,%zu,%zu,%zu,%.5f,%.5f,%.5f,%.5f,%.5f,%u\n",
                         r.baked,r.examined,r.attempted,r.ready,r.early,r.total,r.lights,r.blocks,
                         r.images,r.stream,r.packed,r.later,r.vertices,r.creates,r.hits,r.indexRows,r.indexBytes,
                         r.indexReuse,r.madeIndices,r.madeVertices,r.madeConstants,r.placementRows,
                         r.placementBytes,r.madePlacements,r.vertexSize,r.instanceSize,
                         r.resident,r.cacheRecords,r.scratch,r.ibMs,r.vbMs,r.placementMs,r.constantsMs,r.surfaceMs,lost);
        });
    write(shown,b,"pairs.csv",
        "frame,scene,generation,age,programs,width,end,prediction,wait,start,setup,eyes,submit,flush,acquire,launch,held,fence,decode,queue,upload,build,adopt,lost",
        [](FILE* f,const Eye& r,unsigned lost){
            std::fprintf(f,"%llu,%u,%u,%u,%u,%u",static_cast<unsigned long long>(r.frame),r.scene,r.generation,r.age,r.programs,r.width);
            for(double ms:{r.end,r.prediction,r.wait,r.start,r.setup,r.eyes,r.submit,r.flush,r.acquire,r.launch,r.held,r.fence,r.decode,r.queue,r.upload,r.build,r.adopt})
                std::fprintf(f,",%.4f",ms);
            std::fprintf(f,",%u\n",lost);
        });
}
}
#endif
