// Deterministic pacing tests and optional replay of local motion-host timings.
#include "HeadPace.h"
#include "PressureStudy.h"
#include "DisplayRetirement.h"
#include "PairExchange.h"
#include "WorldInbox.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {
void require(bool good,const char* message) {
    if(!good)throw std::runtime_error(message);
}
struct Stream {
    vr::HeadPace p;
    double now=0,display=0;
    float period;
    unsigned tick=0;

    explicit Stream(unsigned rate):period(1000.f/rate){step();}
    void step(unsigned skip=0,bool mine=true) {
        require(p.shown(now,display,period,tick++%3==0,mine),"lost useful headset thread");
        now+=period*(1+skip);
        display+=period*(1+skip);
    }
    void window(unsigned gaps,unsigned level,bool mine=true) {
        const double end=now+vr::HeadPace::easeMs;
        unsigned i=0;
        // The first sample in each stream was at zero. Include the end of
        // this window even for rates that cannot represent a ms exactly.
        while(now<end+period*1.1) {
            step(i<gaps?1:0,mine);
            ++i;
        }
        require(p.ease()==level,"unexpected pacing state");
    }
};
void retire() {
    using Queue=vr::DisplayRetirement<3>;
    using Result=Queue::Result;
    Queue frames;
    vr::PairExchange<int> exchange;
    int old=-1;
    const auto draw=[&] {
        const int n=exchange.begin();
        require(n>=0 && exchange.sent(n) && exchange.ready(n) && exchange.take(old)==n,"could not take test pair");
        if(old>=0 && frames.replaced(unsigned(old)))require(exchange.rested(old),"immediate return failed");
        return unsigned(n);
    };
    unsigned ends{},released{},proof{};
    const auto end=[&](unsigned i) {require(i==++ends%Queue::capacity,"overwrote a live event");};
    const auto release=[&](unsigned i) {require(exchange.rested(i),"released an unowned slot");++released;};
    const auto poll=[&](uint64_t time,Result result=Result::Pending) {
        return frames.poll(time,[&](unsigned){if(!proof)return result;--proof;return Result::Complete;},end,release);
    };
    const auto a=draw();
    for(unsigned i=0;i<Queue::capacity+1;++i)frames.mark(a,end);
    const auto b=draw();
    frames.mark(b,end);
    draw(); // now hidden. No further draws and no way for the producer to start
    require(exchange.begin()==-1 && frames.missing() && ends==8,"missing ninth draw");
    require(poll(0)==Result::Pending && ends==8 && !released,"premature reuse");
    proof=1;
    require(poll(95)==Result::Pending && ends==9 && !frames.missing(),"no marker on a hidden display");
    proof=7;
    require(poll(96)==Result::Pending && !released && exchange.begin()==-1,"ninth event not proven");
    proof=1;
    require(poll(97)==Result::Complete && released==2 && !frames.outstanding(),"hidden slots stayed stuck");
    const auto next=draw();
    frames.mark(next,end);
    proof=1;
    require(poll(100)==Result::Complete && frames.replaced(next),"completed slot needed an extra refresh");
    frames.mark(next,end);
    require(!frames.replaced(next),"repeated draw ignored its own marker");
    require(poll(105)==Result::Pending && poll(2104)==Result::Pending,"premature timeout");
    require(poll(2105)==Result::Timeout && released==2,"stuck event released or waited forever");
    require(poll(2106,Result::Failed)==Result::Failed && released==2,"query failure counted as a completion");
}
void worldInbox() {
    struct Request { unsigned tick{},check{}; };
    using Inbox=vr::WorldInbox<Request>;
    std::mutex lock;
    std::condition_variable wake;
    Inbox inbox(lock,wake);
    Inbox::Commands commands;
    const auto& opening=inbox.take(commands);
    require(!opening.tick && !commands.serial,"spurious first frame");
    // Between taking the old pose and acquiring the publication lock to sleep.
    inbox.post({1,1});
    inbox.post({2,2});
    {
        std::unique_lock guard(lock);
        require(inbox.pendingLocked() && !opening.tick,"missed wake or overwrote the active pose");
    }
    const auto& active=inbox.take(commands);
    require(active.tick==2 && !commands.serial,"did not receive the newest pose");
    // The old pose may have been read while a pair was still in flight.
    // A pending pose from the same room cannot replace it after the cutoff.
    inbox.post({3,3});
    require(inbox.missingProjection(true,false)==1 && active.tick==2,"reset touched a running pair");
    require(!inbox.take(commands).tick && commands.missing && commands.serial==1 &&
            commands.screen && !commands.lock,"pending pose crossed a projection loss");
    require(!inbox.take(commands).tick && !commands.missing && commands.serial==1,
            "retried an old pose under the new serial");
    inbox.post({4,4});
    inbox.recenter();
    require(!inbox.take(commands).tick && commands.recenter && commands.serial==1,
            "recenter kept an old pending pose");
    // A pose posted after the last command must survive command coalescing.
    inbox.recenter();
    inbox.post({5,5});
    require(inbox.missingProjection(false,true)==2,"lost visit");
    inbox.post({6,6});
    inbox.post({7,7});
    const auto& fresh=inbox.take(commands);
    require(fresh.tick==7 && commands.serial==2 && commands.recenter && commands.missing &&
            !commands.screen && commands.lock,"pose replacement lost a command");
    require(&inbox.take(commands)==&fresh && !commands.recenter && !commands.missing &&
            commands.serial==2,"replayed a command in the next poll");
    // Prove that an actual sleeper gets a command even without a new pose.
    const auto wakes=[&](auto send) {
        std::unique_lock guard(lock);
        require(!inbox.pendingLocked(),"unexpected work at idle");
        std::thread sender(send);
        const bool signalled=wake.wait_for(guard,std::chrono::seconds(2),[&]{return inbox.pendingLocked();});
        guard.unlock();
        sender.join();
        return signalled;
    };
    require(wakes([&]{inbox.recenter();}) && !inbox.take(commands).tick &&
            commands.recenter && !commands.missing,"recenter did not wake idle thread");
    require(wakes([&]{inbox.post({8,8});}) && inbox.take(commands).tick==8,"new pose did not wake idle thread");
    require(wakes([&]{inbox.missingProjection(true,true);}) && !inbox.take(commands).tick &&
            commands.serial==3 && commands.missing,"lost transition without a new pose");
    // Many replacements while the consumer retains an immutable stereo pair.
    constexpr unsigned last=100008;
    std::thread producer([&]{
        for(unsigned i=9;i<=last;++i)inbox.post({i,i});
        inbox.stop();
    });
    bool intact=true;
    unsigned seen=0;
    while(!inbox.stopping()) {
        const auto& pose=inbox.take(commands);
        const unsigned tick=pose.tick;
        std::this_thread::yield();
        intact= intact && tick>=seen && tick==pose.tick && tick==pose.check;
        seen=tick;
    }
    producer.join();
    require(intact && inbox.take(commands).tick==last,"pose torn or newest request lost");
    Inbox second(lock,wake);
    {
        std::unique_lock guard(lock);
        std::thread sender([&]{second.stop();});
        const bool stopped=wake.wait_for(guard,std::chrono::seconds(2),[&]{return second.pendingLocked();});
        guard.unlock();
        sender.join();
        require(stopped && second.stopping(),"stop failed to wake idle worker");
    }
    require(Inbox::napMs(false,false,false,0)==50 && Inbox::napMs(true,false,false,0)==1 &&
            Inbox::napMs(false,true,false,0)==1 && Inbox::napMs(false,false,true,2.5)==2.5 &&
            Inbox::napMs(false,false,true,-2)==1,"idle sleep leaked into a draw or drain");
}
// Optional, off the timing-sensitive CTest path. Reproduce the idle wait
// only. Timer granularity and CPU contention vary by operating system.
// Counts below are wakeups in this isolated loop, not whole-game metrics.
void idleReport() {
    using Clock=std::chrono::steady_clock;
    using Ms=std::chrono::duration<double,std::milli>;
    using Inbox=vr::WorldInbox<Clock::time_point>;
    std::mutex lock;
    std::condition_variable wake,ready;
    Inbox inbox(lock,wake);
    const auto nap=Inbox::napMs(false,false,false,0);
    for(double delay:{1.,4.,nap}) {
        std::unique_lock guard(lock);
        const auto start=Clock::now();
        unsigned count=0;
        while(Clock::now() < start+std::chrono::seconds(1)) {
            wake.wait_for(guard,Ms(delay));
            ++count;
        }
        std::printf("Watchdog %.0f ms, %.2f wakeups/s\n",delay,1000*count/Ms(Clock::now()-start).count());
    }
    std::array<double,128> delays{};
    unsigned timeouts=0;
    size_t listening=0;
    std::thread receiver([&] {
        Inbox::Commands commands;
        for(auto& d:delays) {
            {
                std::unique_lock guard(lock);
                ++listening;
                ready.notify_one();
                while(!inbox.pendingLocked()) {
                    if(wake.wait_for(guard,Ms(nap))==std::cv_status::timeout)++timeouts;
                }
            }
            const auto sent=inbox.take(commands);
            d=Ms(Clock::now()-sent).count();
        }
    });
    for(size_t i=0;i<delays.size();++i) {
        std::unique_lock guard(lock);
        ready.wait(guard,[&]{return listening>i;});
        guard.unlock();
        // Let the consumer actually block. An immediate post can instead
        // test a condition variable that is still spinning in user space.
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        inbox.post(Clock::now());
    }
    receiver.join();
    std::sort(delays.begin(),delays.end());
    std::printf("%zu posts, median %.4f ms, p95 %.4f ms, max %.4f ms, %u watchdog expirations\n",
        delays.size(),delays[delays.size()/2],delays[(delays.size()*95-1)/100],delays.back(),timeouts);
}
void tests() {
    worldInbox();
    retire();
    for(unsigned hz:{60u,72u,80u,90u,120u,144u}) {
        Stream once(hz);
        once.window(0,0);
        once.window(hz/5,1);
        once.window(hz/5,2);
        once.window(hz/5,2);
        once.window(0,1);
        once.window(0,0);
        require(once.p.missed()==3*(hz/5),"display loss undercounted");

        Stream recurring(hz);
        for(unsigned quiet:{1u,2u,4u,5u,5u}) {
            recurring.window(hz/5,1);
            for(unsigned n=1;n<quiet;++n)recurring.window(0,1);
            recurring.window(0,0);
        }
        for(unsigned n=0;n<5;++n)recurring.window(0,0);
        recurring.window(hz/5,1);
        recurring.window(0,0);

        Stream busy(hz);
        busy.window(hz/5,1,false);
        for(unsigned n=0;n<20;++n)busy.window(hz/5,2,false);
        busy.window(0,1);
        busy.window(0,0);
    }
    Stream edge(80);
    edge.window(4,0);       // Under three percent lost.
    edge.window(6,1);
    edge.window(2,1);       // Not a clean enough window to recover.
    edge.window(0,0);
    edge.window(6,1);
    edge.window(0,1);
    edge.window(1,1);       // Interrupted streak resets recovery.
    edge.window(0,1);
    edge.window(0,0);
    edge.window(6,1);
    edge.now+=4000;edge.display+=4000;
    auto lost=edge.p.missed();
    edge.step();
    require(lost==edge.p.missed(),"loss counted across a pause");
    edge.window(0,0);
    edge.now=0;edge.display=0;
    edge.step();
    edge.window(0,0);
    vr::HeadPace insufficient;
    bool worthwhile=true;
    for(int i=0;i<801;++i)worthwhile=insufficient.shown(i*12.5,i*12.5,12.5f,true);
    require(!worthwhile,"one-to-one display kept an extra thread");
}

// Compare only the pacing decision on the recorded input. Predicting a
// new pair rate from these old timings would assume zero GPU feedback.
void replay(const std::filesystem::path& path,unsigned hz) {
    std::ifstream input(path);
    std::string line;
    require(hz>=30 && hz<=300 && std::getline(input,line) &&
        line.find("s submit predict projected stage geometry thread scene source pair pairAge sceneAge fresh gpu warp wait begin prepare eyes flush acquire end ease failed ")==0,
        "wrong timing input");
    unsigned raw[3]{},estimated[3]{},prev=0;
    double last=0;
    std::ostringstream changes;
    vr::HeadPace current;
    while(std::getline(input,line)) {
        std::istringstream row(line);
        double v[24];
        for(double& value:v)require((row>>value) && std::isfinite(value),"invalid sample");
        if(!v[3] || !v[5] || !v[6] || !v[9])continue;
        require(!v[23] && v[22]>=0 && v[22]<=2,"failed host or invalid level");
        current.shown(v[1],v[2],1000.f/hz,v[12]!=0);
        if(v[0]<0)continue;
        last=v[0];
        ++raw[unsigned(v[22])];
        ++estimated[current.ease()];
        if(current.ease()!=prev) {
            prev=current.ease();
            changes<<" "<<std::lround(last*1000)<<":"<<prev;
        }
    }
    require(last>=29.9 && raw[0]+raw[1]+raw[2]>0,"incomplete recording");
    std::printf("%s shown %u/%u/%u replay %u/%u/%u missed %u changes%s\n",
        path.stem().string().c_str(),raw[0],raw[1],raw[2],estimated[0],estimated[1],estimated[2],
        current.missed(),changes.str().c_str());
}
}
int wmain(int argc,wchar_t** argv) {
    try {
        if(argc==1)tests();
        else if(argc==2 && std::wstring(argv[1])==L"--pressure")pressure::report();
        else if(argc==2 && std::wstring(argv[1])==L"--idle")idleReport();
        else {
            require(argc>=4 && std::wstring(argv[1])==L"--replay","expected --pressure, --idle or --replay hz pace-file ...");
            for(int i=3;i<argc;++i)replay(argv[i],std::stoul(argv[2]));
        }
        return 0;
    } catch(const std::exception& e) {
        std::fprintf(stderr,"FAIL %s\n",e.what());
        return 1;
    }
}
