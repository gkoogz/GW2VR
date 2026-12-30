#include "ConstantStorage.h"
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>

namespace {
using Bank=vr::capture::ConstantStorage;
using Bytes=std::vector<uint8_t>;
using Clock=std::chrono::steady_clock;
struct Row {Bytes cb;};
struct Scene {std::vector<Row> draws,surfaces;};
using Batch=std::shared_ptr<Scene>;
using Return=vr::capture::ReturningBatch<Scene>;
static_assert(!std::is_copy_constructible_v<Return>);
void expect(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}

void check() {
    auto bank=std::make_shared<Bank>();
    Bytes small,huge;
    expect(!bank->prepare(small,1024) && !small.capacity(),"Small rows should be ordinary");
    expect(!bank->prepare(huge,65537) && !huge.capacity(),"Oversize row reserved");
    auto scene=std::make_shared<Return>(bank);
    scene->draws.resize(3);scene->surfaces.resize(1);
    auto fill=[&](Bytes& b,size_t n,uint8_t v) {
        expect(!bank->prepare(b,n),"Borrowed a live row");
        b.assign(n,v);
    };
    auto& a=scene->draws[0].cb;auto& b=scene->surfaces[0].cb;
    fill(a,16688,3);fill(b,65536,4);fill(scene->draws[1].cb,16384,5);
    Bytes retained;
    scene->draws[1].cb.swap(retained);
    scene->draws[2].cb.assign(1536,7);
    const auto* ap=a.data();const auto* bp=b.data();
    Batch late=scene;scene.reset();
    expect(!bank->retained() && late->surfaces[0].cb.back()==4,"One eye lost data");
    std::thread release([last=std::move(late)]()mutable{last.reset();});
    release.join();
    expect(bank->retained()==17u*1024+65536,"Bad capacity accounting");
    Bytes x,y,z;
    expect(bank->prepare(x,16752) && x.empty() && x.data()==ap,"Cannot reuse neighbouring size");
    x.assign(16752,22);
    expect(!bank->prepare(x,65536) && x.front()==22 && x.size()==16752,"Live data overwritten");
    expect(bank->prepare(y,65536) && y.empty() && y.data()==bp,"No surface return");
    expect(!bank->retained() && !bank->prepare(z,16384) && retained.back()==5,"Moved buffer returned early");
    auto oversized=std::make_shared<Return>(bank);
    oversized->draws.resize(300);
    for(auto& r:oversized->draws)r.cb.resize(65536,3);
    oversized.reset();
    expect(bank->retained()==Bank::limit,"Did not enforce byte budget");
    unsigned released=0;
    for(auto i=0u;i<300;++i) {
        Bytes v;
        if(bank->prepare(v,65536))++released;
    }
    expect(!bank->retained() && released==256,"Missing or aliased slots");
    // The 1,024th small row exactly exhausts the number of slots.
    auto many=std::make_shared<Return>(bank);
    many->surfaces.resize(1050);
    for(auto& r:many->surfaces)r.cb.resize(16384,3);
    many.reset();
    expect(bank->retained()==Bank::limit,"Lost slot on second use");
    auto last=std::make_shared<Return>(bank);
    std::weak_ptr<Bank> weak=bank;bank.reset();
    expect(!weak.expired(),"Pool died before the last batch");
    last.reset();
    expect(weak.expired(),"Pool leaked");
}

// The same secondary thread retires each full scene. Exclude the
// hand-off from the timings. Both methods keep two older frames alive.
class Retire {
    std::mutex lock_;
    std::condition_variable change_;
    Batch queued_;
    bool finish_=false,pending_=false;
    double us_{};
    std::thread thread_;
    void run() {
        std::unique_lock lock(lock_);
        for(;;) {
            change_.wait(lock,[&]{return pending_ || finish_;});
            if(finish_)return;
            auto frame=std::move(queued_);
            lock.unlock();
            const auto begin=Clock::now();
            frame.reset();
            const auto elapsed=std::chrono::duration<double,std::micro>(Clock::now()-begin).count();
            lock.lock();
            us_=elapsed;pending_=false;
            change_.notify_one();
        }
    }
public:
    Retire():thread_([this]{run();}) {}
    ~Retire() {
        {std::lock_guard guard(lock_);finish_=true;}
        change_.notify_one();
        thread_.join();
    }
    double drop(Batch frame) {
        std::unique_lock guard(lock_);
        queued_=std::move(frame);pending_=true;
        change_.notify_one();
        change_.wait(guard,[&]{return !pending_;});
        return us_;
    }
};
void measure(unsigned n,unsigned rounds) {
    Retire lane;
    auto bank=std::make_shared<Bank>();
    struct Samples {
        std::deque<Batch> live;
        std::vector<double> begin,end;
        unsigned used{},tried{};
    } both[2];
    // Mix sizes under the low-weight rows and vary large palette counts.
    std::vector<Bytes> payload;
    const unsigned sizes[]={16688,16752,16688,16688,16448,16384,16752,16688,65536,16688};
    for(unsigned i=0;i<n+720;++i) {
        auto& block=payload.emplace_back(i<n?sizes[i%std::size(sizes)]:400+64*(i%3));
        for(size_t j=0;j<block.size();++j)block[j]=uint8_t(29*i+7*j);
    }
    for(unsigned t=0;t<rounds;++t)for(unsigned mode:{0,1,1,0}) {
        auto& stats=both[mode];
        unsigned hits=0;
        const auto start=Clock::now();
        Batch scene=mode?Batch(std::make_shared<Return>(bank)):std::make_shared<Scene>();
        auto& rows=scene->draws;
        rows.resize(payload.size());
        for(size_t i=0;i<payload.size();++i) {
            auto& cb=rows[i].cb;
            const auto& source=payload[i];
            if(mode && bank->prepare(cb,source.size()))++hits;
            cb.assign(source.begin(),source.end());
        }
        const auto us=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        for(unsigned i=0;i<rows.size();++i)
            expect(rows[i].cb==payload[i],"Producer failed byte comparison");
        stats.live.push_back(std::move(scene));
        if(stats.live.size()<=2)continue;
        const auto drop=lane.drop(std::move(stats.live.front()));
        stats.live.pop_front();
        for(size_t i=0;i<payload.size();++i)
            expect(stats.live.front()->draws[i].cb==payload[i],"Retirement changed active scene");
        if(t>=3) {
            stats.begin.push_back(us);stats.end.push_back(drop);
            stats.used+=hits;stats.tried+=n;
        }
    }
    if(rounds<=3)return;
    std::printf("%u palettes + 720 small rows, producer and retire median/p95 us",n);
    for(auto& stats:both) {
        std::printf(" %s",&stats==both?"plain":"pool");
        for(auto* group:{&stats.begin,&stats.end}) {
            auto& v=*group;
            std::sort(v.begin(),v.end());
            std::printf(" %.1f/%.1f",v[v.size()/2],v[95*v.size()/100]);
        }
    }
    std::printf(" hits %u/%u\n",both[1].used,both[1].tried);
}
} // namespace
int main(int argc,char** argv) try {
    check();
    if(argc==2 && std::string(argv[1])=="--timing")
        for(unsigned n:{0u,12u,90u,210u})measure(n,34);
    else measure(90,3);
    std::puts("PASS: constant row lifetime, cross-thread return, byte limits and isolation.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());return 1;
}
