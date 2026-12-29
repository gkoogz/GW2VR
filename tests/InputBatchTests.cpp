// Simulate independent vertex, pixel and page retries with no graphics API.
#ifndef GW2VR_TEST_INPUT_BATCH
#define GW2VR_TEST_INPUT_BATCH
#endif
#include "InputBatch.h"
#include <array>
#include <memory>

namespace {
using vr::audit::inputBatch;
void expect(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}
struct Draw {
    std::vector<unsigned> cb;
    std::shared_ptr<int> material;
};
struct Row {
    Draw draw;
    unsigned slice{},reads{},finalized{};
    std::shared_ptr<int> staged;
};
struct Lane {
    vr::audit::InputRows<Draw,unsigned> batch;
    std::array<Row,6> source{};
    std::vector<Draw> draws;
    std::vector<unsigned> slices;
    std::size_t cursor{};
    unsigned rejected=2; // other rejections before gathering
    explicit Lane(bool eligible=true,bool ready=true) {
        for(unsigned i=0;i<source.size();++i)source[i].slice=20+i;
        batch.begin(source.size(),eligible,ready);
    }
    static void take(Row& row) {
        expect(++row.finalized==1,"Took a material twice");
        row.draw.material=std::move(row.staged);
    }
    enum Stop { Vertex,Pixel,Geometry,None };
    bool poll(Stop stop) {
        const auto advance=[&] {batch.advance(cursor,source[cursor],take);};
        for(;cursor<source.size();advance()) {
            auto& row=source[cursor];
            if(row.draw.cb.empty()) {
                if(cursor==1 && stop==Vertex){batch.retry();return false;}
                ++row.reads;
                if(cursor==2)continue; // permanently rejected VS
                row.draw.cb={row.slice,3,7};
            }
            if(cursor==3)continue; // valid geometry without material
            if(cursor==4 && stop==Pixel){batch.retry();return false;}
            if(cursor!=5)row.staged=std::make_shared<int>(int(row.slice));
            // The final material was rejected while reading its PS.
        }
        if(stop==Geometry){batch.retry();return false;}
        if(!batch.finish(cursor,source.size(),draws,slices,rejected)) {
            for(auto& row:source) {
                if(row.draw.cb.empty()){++rejected;continue;}
                take(row);
                slices.push_back(row.slice);
                draws.push_back(std::move(row.draw));
            }
        }
        return true;
    }
    void verify() const {
        expect(slices==std::vector<unsigned>({20,21,23,24,25}) && draws.size()==slices.size() &&
               rejected==3,"Changed slice order or rejection accounting");
        for(std::size_t i=0;i<draws.size();++i) {
            const auto& d=draws[i];
            expect(d.cb==std::vector<unsigned>({slices[i],3,7}),"Changed constant payload");
            if(i==2 || i==4)expect(!d.material,"Invented missing material");
            else expect(d.material && *d.material==int(slices[i]),"Material moved to a different draw");
        }
        for(const auto& row:source)
            expect(row.reads==1 && row.finalized==unsigned(row.slice!=22),"Repeated or missed a source row");
    }
};
void retries() {
    inputBatch.arm(true);
    Lane a;
    expect(!a.poll(Lane::Vertex) && a.cursor==1 && a.source[0].finalized==1,"Lost completed prefix");
    expect(!a.poll(Lane::Pixel) && a.cursor==4 && a.source[4].reads && !a.source[4].finalized,
           "Consumed an incomplete pixel row");
    bool rejected=false;
    try {a.batch.finish(a.cursor,a.source.size(),a.draws,a.slices,a.rejected);}
    catch(const std::logic_error&) {rejected=true;}
    expect(rejected && a.draws.empty() && a.slices.empty(),"Published partial input");
    inputBatch.enabled=false; // the active lane keeps its decision
    expect(!a.poll(Lane::Geometry) && a.draws.empty() && a.slices.empty(),"Published before geometry");
    expect(a.poll(Lane::None),"Could not complete delayed inputs");
    a.verify();
    expect(inputBatch.fused==1 && inputBatch.rows==5 && inputBatch.retries==3,"Retry totals changed");
}
void controls() {
    inputBatch.arm(false);
    Lane off;
    inputBatch.enabled=true;
    Lane probe(false,true),image(true,false);
    for(auto* lane:{&off,&probe,&image}) {
        expect(!lane->poll(Lane::Pixel) && !lane->source[0].finalized,"Changed ordinary collection order");
        expect(lane->poll(Lane::None),"Ordinary collection did not complete");
        lane->verify();
    }
    expect(!inputBatch.fused && inputBatch.busy==1 && inputBatch.skipped==1,"Bad gate counters");
}
void cancel() {
    inputBatch.arm(true);
    Lane a,b;
    expect(!a.poll(Lane::Vertex) && !b.poll(Lane::Pixel),"Expected two partial lanes");
    expect(a.source[0].finalized && b.source[0].finalized,"Failed to advance two lanes");
    a.batch.cancel();
    a.batch.cancel();
    expect(b.poll(Lane::None),"Cancellation affected a peer");
    b.verify();
    a.batch.begin(1,true,true);
    Row fresh;
    fresh.draw.cb={42};fresh.slice=19;
    a.cursor=0;
    a.batch.advance(a.cursor,fresh,Lane::take);
    expect(a.batch.finish(a.cursor,1,a.draws,a.slices,a.rejected) && a.draws.size()==1 &&
           a.draws[0].cb==std::vector<unsigned>({42}) && a.slices[0]==19,"Stale data after lane reuse");
    expect(inputBatch.cancelled==1 && inputBatch.fused==2,"Bad retirement accounting");
}
} // namespace

int main() try {
    retries();
    controls();
    cancel();
    std::puts("PASS: input gathering preserves order, payloads, retries and cancellation.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Input batch failed: %s\n",e.what());
    return 1;
}
