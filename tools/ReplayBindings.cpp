// Replay the binding decisions from a pre-continuity animation-eyes.tsv
// trace. It records slots and times, not game assets or constant contents.
// Use small tagged uniforms and check the bytes and camera of each result.
#include "PoseContinuity.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace {
using namespace vr;
using Values=std::vector<uint64_t>;
void require(bool value,const char* why) {if(!value) throw std::runtime_error(why);}
Values values(const std::string& line) {
    std::istringstream input(line);
    Values row;
    uint64_t n;
    while(input>>n) row.push_back(n);
    require(input.eof() && row.size()>=10 && row.size()<=1034,"Bad columns");
    return row;
}
struct Stamp {uint64_t time;unsigned slot,ordinal;};
struct Stats {
    uint64_t pairs{},draws{},before{},after{},badBefore{},badAfter{},held{},resets{};
};
struct Replay {
    AnimationFeed feed;
    std::unordered_map<unsigned,unsigned> slots;
    std::unordered_map<unsigned,std::pair<uint64_t,uint64_t>> last;
    std::shared_ptr<AnimationFrame> active;
    std::shared_ptr<const PoseContinuity> kept;
    std::vector<uint8_t> upload;
    CameraDelta camera{};
    uint64_t start{},tick{};
    void consume(const Values& a,Stats& stats) {
        const auto base=unsigned(a[2]);
        require(a[0]>=a[1] && tick<=a[0] && base>=feed.scene &&
                a.size()==10+a[6] && a[7]<=a[6],"Need one continuous extended trace");
        tick=a[0];
        if(base!=feed.scene || start!=a[1]) {
            feed.scene=base;feed.ready=true;feed.selected={};
            start=a[1];last.clear();active.reset();kept.reset();slots.clear();
        }
        auto frame=std::make_shared<AnimationFrame>();
        frame->time=a[9];frame->scene=unsigned(a[8]);frame->ordinal=unsigned(a[4]);
        for(size_t j=10;j<a.size();++j) {
            require(a[j]<65536,"Use an original trace without retained samples");
            const auto draw=unsigned(a[j]>>1);
            const unsigned slot=slots.try_emplace(draw,unsigned(slots.size()+1)).first->second;
            require(slot<AnimationFrame::maxSlots,"Too many distinct draws");
            if(!(a[j]&1)) continue;
            require(frame->time>=start && frame->time<=tick &&
                    (frame->scene==base || frame->scene==base+1),"Invalid timestamp or scene");
            feed.selected[slot]=1;
            const unsigned mapped=frame->scene==base ? slot : AnimationFrame::maxSlots+1-slot;
            if(mapped!=slot) frame->fromPrevious[slot]=uint16_t(mapped);
            const Stamp data{frame->time,slot,frame->ordinal};
            require(frame->place(mapped,&data,sizeof data),"Bad slot or capacity");
        }
        require(frame->count==a[7],"Skin count differs");
        // A recorded non-skinned update can supply a valid new camera
        // even when every skinned row is absent. No tagged skin data is
        // needed to model that event. With no refresh at all, reset.
        if(!frame->count && a[5]) {
            require(frame->ordinal && frame->time>=start && frame->time<=tick &&
                    (frame->scene==base || frame->scene==base+1),"Invalid rigid-only sample");
            const Stamp dummy{frame->time,AnimationFrame::maxSlots,frame->ordinal};
            require(frame->place(frame->scene==base?AnimationFrame::maxSlots:1,&dummy,sizeof dummy),
                    "Invalid rigid-only binding");
        }
        if(!a[5]) {
            require(!frame->count,"Skinned update without a pose");
            if(active) ++stats.resets;
            active.reset();kept.reset();
        } else if(!active || frame->newerThan(*active)) {
            if(active) kept=PoseContinuity::prepare(feed,*frame,*active,camera,kept.get());
            active=frame;
            camera.translation[0]=float(active->time-start);
            upload=active->data;
            if(kept) {
                upload.resize(upload.size()+kept->bytes());
                kept->append(upload.data());
            }
        }
        bool back=false,stillBack=false;
        std::unordered_map<unsigned,std::pair<uint64_t,uint64_t>> current;
        for(size_t j=10;j<a.size();++j) {
            const auto slot=slots.at(unsigned(a[j]>>1));
            const auto old=(a[j]&1)?a[9]:start;
            auto now=start;
            if(active) {
                const auto binding=PoseContinuity::lookup(*active,camera,kept.get(),base,slot,sizeof(Stamp));
                if(binding) {
                    require(binding.slice->valid(upload.size(),sizeof(Stamp)),"Invalid GPU range");
                    Stamp data{};
                    std::memcpy(&data,upload.data()+binding.slice->first,sizeof data);
                    require(data.slot==slot && data.time==binding.time && data.ordinal==binding.ordinal &&
                            float(data.time-start)==binding.camera->translation[0],"Wrong row or camera");
                    now=data.time;
                    stats.held+=binding.retained;
                }
            }
            if(auto it=last.find(slot);it!=last.end()) {
                if(it->second.first>old) {++stats.before;back=true;}
                if(it->second.second>now) {++stats.after;stillBack=true;}
            }
            require(current.emplace(slot,std::make_pair(old,now)).second,"Duplicate draw");
            ++stats.draws;
        }
        last=std::move(current);
        ++stats.pairs;stats.badBefore+=back;stats.badAfter+=stillBack;
    }
};
void run(const char* file,Stats& stats) {
    std::ifstream input(file);
    std::string l,r;
    auto replay=std::make_unique<Replay>();
    require(bool(input),"Cannot open trace");
    const auto before=stats.pairs;
    while(std::getline(input,l)) {
        require(bool(std::getline(input,r)),"Missing eye");
        auto a=values(l),b=values(r);
        require(a[3]==0 && b[3]==1,"Invalid eye order");
        b[3]=0;
        require(a==b,"Mismatched eyes");
        replay->consume(a,stats);
    }
    require(stats.pairs>before,"Empty trace");
}
}
int main(int argc,char** argv) try {
    require(argc>1,"Usage: ReplayBindings path/to/animation-eyes.tsv ...");
    Stats stats;
    for(int i=1;i<argc;++i) {
        try {run(argv[i],stats);}
        catch(...) {std::fprintf(stderr,"%s\n",argv[i]);throw;}
    }
    std::printf("%d runs, %llu pairs, %llu draw samples. Older bindings %llu -> %llu. "
                "Affected pairs %llu -> %llu. Held %llu, sample resets %llu.\n",
                argc-1,stats.pairs,stats.draws,stats.before,stats.after,
                stats.badBefore,stats.badAfter,stats.held,stats.resets);
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
