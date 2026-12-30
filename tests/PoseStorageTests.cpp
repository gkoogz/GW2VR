#include "AnimationFrame.h"
#include <chrono>
#include <cstdio>
#include <deque>
#include <stdexcept>
#include <string>
#include <thread>

using namespace vr;
using Mode=audit::PoseStorageTrial;
using Frame=AnimationFrame;
using Handle=std::shared_ptr<AnimationFrame>;
using Bytes=std::vector<uint8_t>;
namespace {
void need(bool ok,const char* error){if(!ok)throw std::runtime_error(error);}
struct Sample {
    const unsigned rows;
    std::vector<Bytes> payload;
    Bytes stream;
    size_t bytes{};
    explicit Sample(unsigned n):rows(n),stream(59680) {
        constexpr unsigned lengths[]={16688,16688,16688,400,16688,16688,16752,16384,5648,65536,16688,512};
        for(unsigned i=0;i<rows;++i) {
            auto& v=payload.emplace_back(lengths[i%std::size(lengths)]);
            for(unsigned j=0;j<v.size();++j)v[j]=uint8_t(7*i+19*j+41);
            bytes+=Frame::rounded(unsigned(v.size()));
        }
        for(unsigned i=0;i<stream.size();++i)stream[i]=uint8_t(i*13+55);
        need(bytes<=Frame::maxBytes,"Fixture exceeds pose budget");
    }
    Handle make(const AnimationFeed& feed) const {
        auto f=feed.packet();
        feed.reservePacket(*f,bytes,stream.size());
        for(unsigned i=0;i<rows;++i) {
            const auto& v=payload[i];
            const bool cloth=i==3;
            need(f->place(i+1,v.data(),unsigned(v.size()),cloth ? stream.data():nullptr,
                          cloth ? unsigned(stream.size()):0),"Unusable row");
        }
        return f;
    }
    void verify(const Frame& f) const {
        need(f.count==rows && f.data.size()==bytes && f.vertices==stream,"Changed payload");
        size_t offset=0;
        for(unsigned i=0;i<rows;++i) {
            const auto& v=payload[i];
            const auto& r=f.rows[i+1];
            need(r.first==offset && r.bytes==v.size() && r.valid(f.data.size(),unsigned(v.size())),
                 "Changed row boundary");
            need(r.verticesFit(f.vertices.size()) && (i==3 ? r.vertexOffset==0 && r.vertexBytes==stream.size():
                 r.vertexBytes==0),"Changed streamed garment");
            const auto* at=f.data.data()+r.first;
            need(!std::memcmp(at,v.data(),v.size()),"Constant row changed");
            for(unsigned j=r.bytes;j<Frame::rounded(r.bytes);++j)need(!at[j],"Stale palette padding");
            offset+=Frame::rounded(r.bytes);
        }
    }
};
void verify() {
    Sample base(90),tiny(6),large(280);
    AnimationFeed feed;
    feed.storage=std::make_shared<pose::Storage>();
    auto& trial=audit::poseStorage;
    trial.arm(false,true);
    auto initial=base.make(feed);
    const auto* at=initial->data.data();
    const auto* streamed=initial->vertices.data();
    base.verify(*initial);
    auto otherEye=initial;
    initial.reset();
    need(!feed.storage->retained(),"Borrowed frame returned early");
    otherEye.reset();
    need(feed.storage->retained()>=base.bytes,"Last release was not recycled");
    auto next=tiny.make(feed);
    need(next->data.data()==at && next->vertices.data()==streamed,"Smaller row did not reuse storage");
    tiny.verify(*next);
    auto inUse=base.make(feed);
    need(inUse->data.data()!=next->data.data(),"Overlapping leases");
    next.reset();
    base.verify(*inUse);
    // Retire from another thread while the producer makes distinct poses.
    std::vector<Handle> held;
    for(unsigned i=0;i<10;++i)held.push_back(large.make(feed));
    std::thread retire([list=std::move(held)]() mutable {for(auto& f:list)f.reset();});
    for(unsigned i=0;i<48;++i) {
        auto f=base.make(feed);
        base.verify(*f);
    }
    retire.join();
    need(feed.storage->retained()<=pose::Storage::limit,"Unbounded retention");
    std::weak_ptr<pose::Storage> weak=feed.storage;
    feed.storage.reset();
    base.verify(*inUse);
    inUse.reset();
    need(weak.expired(),"Retired storage outlived last frame");
    trial.arm(true);
    auto single=base.make(feed);
    trial.arm();
    auto ordinary=base.make(feed);
    need(single->data==ordinary->data && single->vertices==ordinary->vertices,"Single write changed bytes");
    for(auto& f:{single,ordinary}) {
        const uint8_t* p=f->data.data();
        need(!f->place(1,p,32) && !f->place(0,p,32) && !f->place(200,p,33) &&
             !f->place(200,p,65552) && !f->place(200,nullptr,16),"Bad row appended");
        f->rows[10]={};--f->count;
        f->repack();
    }
    need(single->data==ordinary->data && single->vertices==ordinary->vertices,"Repacking changed data");
}
void timing(unsigned rows) {
    using Clock=std::chrono::steady_clock;
    Sample s(rows);
    AnimationFeed feed;
    feed.storage=std::make_shared<pose::Storage>();
    std::array<std::vector<double>,3> times;
    std::array<std::deque<Handle>,3> frames;
    const unsigned ord[]{0,1,2,2,1,0,1,2,0,0,2,1};
    const auto begin=audit::poseStorage.hits.load();
    for(unsigned i=0;i<31;++i)for(unsigned mode:ord) {
        audit::poseStorage.arm(mode==1,mode==2);
        auto& live=frames[mode];
        const auto start=Clock::now();
        auto f=s.make(feed);
        live.push_back(f);
        if(live.size()>3)live.pop_front();
        const auto us=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        if(i>0)times[mode].push_back(us);
        s.verify(*f);
    }
    std::printf("%u parts %zu bytes, median/p95 us per packet",rows,s.bytes+s.stream.size());
    unsigned k=0;
    const char* labels[]{"ordinary","single","recycled"};
    for(auto& t:times) {
        std::sort(t.begin(),t.end());
        std::printf(" %s %.1f/%.1f",labels[k++],t[t.size()/2],t[t.size()*95/100]);
    }
    std::printf(", recycled %llu of %zu\n",audit::poseStorage.hits.load()-begin,times.back().size()+4);
    audit::poseStorage.arm();
}
} // namespace
int main(int argc,char** argv) try {
    verify();
    if(argc==2 && std::string(argv[1])=="--timing")
        for(unsigned n:{12u,40u,90u,210u})timing(n);
    std::puts("PASS: pose constants, padding, vertex layout, bounded retirement and independent lifetimes.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());return 1;
}
