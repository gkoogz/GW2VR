#include "MaterialTiming.h"
#include <map>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
using T=vr::MaterialTiming;
using Pair=std::pair<unsigned long long,unsigned long long>;
void check(bool ok,const char* why) {
    if(!ok)throw std::runtime_error(why);
}
auto counters() {
    std::map<std::string,Pair> result;
    T::intervals([&](const char* label,const char* suffix,const auto& n,const auto& ns) {
        check(result.emplace(std::string(label)+suffix,Pair{n.load(),ns.load()}).second,"duplicate label");
    });
    return result;
}
void run() {
    T::Lane lane,unrelated;
    std::shared_ptr<vr::Material> result;
    const auto ordinary=[] {return true;};
    T::arm(false);
    {T::Draw disabled(lane,true,result,ordinary);}
    T::arm(true);
    {T::Draw excluded(lane,false,result,ordinary);}
    {T::Draw mixed(lane,true,result,[] {return false;});}
    check(!lane.batch.offered,"ineligible calls");
    unsigned detailed=0,dropped=0;
    for(unsigned i=0;i<8192;++i) {
        T::Draw draw(lane,true,result,ordinary);
        if(lane.active) {
            if(i%5==0) {lane.refractive=true;++dropped;}
            else ++detailed;
            // Threshold is strict. A batch sum must never create a slow event.
            lane.active->add(T::Block,100000);
            lane.active->add(T::Block,100001);
        }
        T::Span stage(lane,T::Stage);
        T::Span fresh(lane,T::Fresh);
        {
            T::Publication light(lane,T::Light);
            {T::Publication other(unrelated,T::Atlas);auto ignored=T::Span::transport();}
            auto transfer=T::Span::transport();
            transfer.next(T::Copy);
            transfer.next(T::Release);
            transfer.finish();
        }
        {T::Publication normal(lane,T::Normal);auto failedAcquire=T::Span::transport();}
        {auto outside=T::Span::transport();}
    }
    lane.flush();
    const auto data=counters();
    check(data.size()==33 && dropped && detailed && data.at("Bare").first,"sample sizes");
    check(data.at("Empty").first==4*detailed,"empty calibration");
    for(auto name:{"Full","Stage","Fresh","Light","Normal","Copy","Release"})
        check(data.at(name).first==detailed,name);
    check(data.at("Acquire").first==2*detailed && !data.at("Atlas").first,"publication scope");
    check(data.at("Block")==Pair{2*detailed,200001ull*detailed},"block totals");
    check(data.at("BlockSlow")==Pair{detailed,100001ull*detailed},"block threshold");
    // A take ending before this batch is flushed cannot leak into the next.
    {T::Draw pending(lane,true,result,ordinary);lane.batch.times.add(T::Read,700000);}
    T::arm(false);
    lane.flush();
    check(data==counters(),"stale batch");
}
}

int main() {
    try {run();return 0;}
    catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
}
