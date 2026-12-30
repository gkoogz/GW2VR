#include "PairExchange.h"
#include <atomic>
#include <cstdio>
#include <deque>
#include <random>
#include <thread>
#include <vector>

namespace {
using Exchange=vr::PairExchange<int>;
using State=Exchange::State;
#define NEED(x) do {if(!(x)) {std::printf("Line %d failed: %s\n",__LINE__,#x);return false;}} while(0)

bool order() {
    Exchange e;int old;
    NEED(e.take(old)<0 && old<0);
    const int a=e.begin();
    NEED(a>=0 && e.sent(a));
    // Sent is not finished. It must never be shown.
    NEED(e.take(old)<0);
    NEED(e.ready(a) && e.take(old)==a && old<0);
    NEED(e.take(old)==a && old<0);
    const int b=e.begin();
    NEED(b>=0 && b!=a && e.sent(b) && e.ready(b));
    const int c=e.begin();
    NEED(c>=0 && c!=a && c!=b && e.sent(c));
    NEED(e.begin()<0 && e.counts().refused==1);
    NEED(e.ready(c));
    // The newest wins, the unseen one is free at once, the old one rests.
    NEED(e.take(old)==c && old==a);
    NEED(e.state(b)==State::Free && e.state(a)==State::Resting && e.counts().skipped==1);
    NEED(e.begin()==b);
    NEED(e.begin()<0);
    NEED(e.rested(a) && !e.rested(a) && e.begin()==a);
    // Wrong calls change nothing.
    NEED(!e.ready(c) && !e.sent(c) && !e.rested(c) && !e.ready(9) && e.state(c)==State::Shown);
    e.drop(c);
    NEED(e.state(c)==State::Shown);
    NEED(e.retire()==c && e.retire()<0 && e.take(old)<0 && e.rested(c));
    e.sent(b);e.close();
    NEED(e.ready(b) && e.take(old)<0 && e.state(b)==State::Free && e.begin()<0);
    return true;
}

bool lateProof() {
    Exchange e;
    int old;
    const auto first=e.begin(),second=e.begin();
    NEED(e.sent(first) && e.sent(second) && e.ready(second));
    NEED(e.take(old)==second && old<0);
    NEED(e.ready(first) && e.take(old)==second && old<0 && e.state(first)==State::Free);
    const auto late=e.begin(),drawing=e.begin();
    NEED(e.sent(late) && e.retire()==second && e.rested(second));
    NEED(e.sent(drawing) && e.ready(drawing) && e.ready(late) && e.take(old)<0);
    const auto dropped=e.begin();
    NEED(e.sent(dropped));
    e.drop(dropped);
    NEED(e.state(dropped)==State::Sent && e.ready(dropped) && e.state(dropped)==State::Free);
    NEED(e.counts().skipped==4 && e.counts().shown==1);
    const auto fresh=e.begin();
    NEED(e.sent(fresh) && e.ready(fresh) && e.take(old)==fresh);
    return true;
}

// Every order in which the steps of both threads and both GPUs can follow
// each other, to a fixed depth. The model GPU finishes work in order at any
// later moment, so a slot reused too early is always seen.
struct World {
    Exchange e;
    int drawing=-1;
    std::deque<int> gpuDraws,gpuShows; // submitted, not finished
    std::deque<std::pair<int,bool>> watched; // slot whose pair was sent, done
    struct Rest {int slot;unsigned after;};
    std::vector<Rest> rests;
    unsigned submitted{},finished{};
    int shown=-1;
    std::array<bool,3> written{};
};
}
// The exchange holds a mutex, so replay each path from the start instead of
// copying the state.
static bool path(const std::vector<unsigned char>& steps,unsigned& used) {
    World w;
    used=0;
    for(const auto step:steps) {
        ++used;
        int old;
        switch(step) {
        case 0: { // world thread records a pair
            if(w.drawing>=0)break;
            const int i=w.e.begin();
            if(i<0)break;
            // Nothing may still read or write this slot.
            for(int s:w.gpuDraws)if(s==i)return false;
            for(int s:w.gpuShows)if(s==i)return false;
            w.drawing=i;w.written[i]=false;
            break;
        }
        case 1: // submits it
            if(w.drawing<0)break;
            w.gpuDraws.push_back(w.drawing);w.e.sent(w.drawing);w.drawing=-1;
            break;
        case 2: // world GPU completes one, the thread's query sees it
            if(w.gpuDraws.empty())break;
            w.written[w.gpuDraws.front()]=true;
            if(!w.e.ready(w.gpuDraws.front()))return false;
            w.gpuDraws.pop_front();
            break;
        case 3: { // headset thread shows a refresh
            const int i=w.e.take(old);
            if(old>=0)w.rests.push_back({old,w.submitted});
            if(i>=0) {
                if(!w.written[i])return false;
                w.gpuShows.push_back(i);++w.submitted;
            }
            break;
        }
        case 4: // headset GPU completes one
            if(w.gpuShows.empty())break;
            w.gpuShows.pop_front();++w.finished;
            break;
        case 5: // headset thread polls its own queries
            for(size_t i=0;i<w.rests.size();)
                if(w.finished>=w.rests[i].after) {if(!w.e.rested(w.rests[i].slot))return false;w.rests.erase(w.rests.begin()+i);}
                else ++i;
            break;
        }
    }
    return true;
}
static bool interleavings() {
    unsigned used,paths=0;
    std::vector<unsigned char> steps(8);
    for(unsigned n=0;n<1679616;++n) { // 6^8
        unsigned v=n;
        for(auto& s:steps) {s=(unsigned char)(v%6);v/=6;}
        if(!path(steps,used)) {std::printf("Path %u broke at step %u\n",n,used);return false;}
        ++paths;
    }
    std::mt19937 random(7);
    steps.resize(400);
    for(unsigned n=0;n<4000;++n) {
        for(auto& s:steps)s=(unsigned char)(random()%6);
        if(!path(steps,used)) {std::printf("Random path %u broke at step %u\n",n,used);return false;}
    }
    std::printf("%u short and 4000 long orders.\n",paths);
    return true;
}
// Two real threads. The payload is written without a lock, so any overlap of
// ownership shows as a torn or backwards number.
static bool threads() {
    struct Data {uint64_t a[32]{};};
    vr::PairExchange<Data> e;
    std::atomic<bool> stop{},bad{};
    std::thread world([&]{
        std::mt19937 random(1);
        uint64_t n=0;
        while(!stop) {
            const int i=e.begin();
            if(i<0) {std::this_thread::yield();continue;}
            ++n;
            for(auto& v:e[i].a)v=n;
            if(random()%8==0) {e.drop(i);continue;}
            e.sent(i);
            if(random()%3==0)std::this_thread::yield();
            if(!e.ready(i))bad=true;
        }
    });
    uint64_t last=0,seen=0;
    int old,resting=-1;
    for(int n=0;n<400000 && !bad;++n) {
        const int i=e.take(old);
        if(old>=0) {if(resting>=0 && !e.rested(resting))bad=true;resting=old;}
        if(i<0)continue;
        const auto& d=e[i];
        const auto v=d.a[0];
        for(auto x:d.a)if(x!=v)bad=true;
        if(v<last)bad=true;
        seen+=v!=last;last=v;
        if(n%5==0 && resting>=0) {if(!e.rested(resting))bad=true;resting=-1;}
    }
    stop=true;world.join();
    std::printf("%llu different pairs seen.\n",(unsigned long long)seen);
    return !bad && seen>100;
}
int main() {
    if(!order() || !lateProof())return 1;
    if(!interleavings())return 2;
    if(!threads())return 3;
    std::printf("PASS: pair exchange.\n");
    return 0;
}
