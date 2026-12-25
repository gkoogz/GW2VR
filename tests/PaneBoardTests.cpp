// What the threads of the floating windows tell each other.
#include "panes/Board.h"
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

using namespace vr::pane;
namespace {
void require(bool ok,const char* why) {
    if(!ok) {std::fprintf(stderr,"FAILED: %s\n",why);std::exit(1);}
}
// Everything a hook callback touches must work without a lock.
static_assert(std::atomic<uint64_t>::is_always_lock_free && std::atomic<uint32_t>::is_always_lock_free &&
              std::atomic<bool>::is_always_lock_free && std::atomic<HWND>::is_always_lock_free &&
              std::atomic<bool(*)(Hand&) noexcept>::is_always_lock_free);

void latest() {
    // As large as the scene, so that a reader has time to meet the writer.
    struct Big {uint64_t v[sizeof(Scene)/8];};
    static Latest<Big> box;
    Big first;
    first.v[0]=42;
    require(!box.load(first) && first.v[0]==42,"Before the first word there is nothing, and the old value stays");
    std::atomic<bool> stop{};
    std::atomic<uint64_t> good{},missed{},mixed{},backwards{};
    std::vector<std::thread> readers;
    for(int i=0;i<3;++i)readers.emplace_back([&] {
        uint64_t last=0;
        Big b{};
        while(!stop) {
            if(!box.load(b)) {++missed;continue;}
            ++good;
            for(auto n:b.v)if(n!=b.v[0]) {++mixed;break;}
            if(b.v[0]<last)++backwards;
            last=b.v[0];
        }
    });
    uint64_t n=0;
    Big b;
    for(const auto end=GetTickCount64()+2000;GetTickCount64()<end;) {
        ++n;
        for(auto& v:b.v)v=n;
        box.store(b);
        // Longer pauses too, as the real writers make them.
        if(n%64==0)std::this_thread::yield();
    }
    stop=true;
    for(auto& r:readers)r.join();
    std::printf("latest: %llu written, %llu read, %llu given up, %llu mixed\n",(unsigned long long)n,(unsigned long long)good.load(),
                (unsigned long long)missed.load(),(unsigned long long)mixed.load());
    require(good>1000 && !mixed && !backwards,"A reader must see one whole value, never an older one");
    require(box.load(b) && b.v[0]==n,"The last value stays");
    // The real types come through whole.
    Latest<Scene> scenes;
    Scene s,t;
    s.time=5;s.count=2;s.items[1].id=77;s.ringY=-3.5;s.user.height=9;
    scenes.store(s);
    require(scenes.load(t) && t.time==5 && t.count==2 && t.items[1].id==77 && t.ringY==-3.5 && t.user.height==9,"A scene must arrive whole");
}

void queue() {
    static Queue<Event,64> line;
    Event e;
    require(!line.pop(e),"An empty queue has nothing");
    for(int i=0;i<64;++i) {e.amount=i;require(line.push(e),"64 fit");}
    e.amount=99;
    require(!line.push(e),"A full queue refuses");
    for(int i=0;i<64;++i)require(line.pop(e) && e.amount==i,"First in, first out");
    require(!line.pop(e),"And nothing more");
    e.kind=Event::Kind::Cancel;e.why=Refusal::Covered;e.hit.id=4;
    line.push(e);e={};
    require(line.pop(e) && e.why==Refusal::Covered && e.hit.id==4,"The reason of a swallowed press reaches the headset");
    constexpr int total=300000;
    std::thread producer([] {
        Event out;
        for(int i=0;i<total;) {
            out.amount=i;out.time=uint64_t(i)*3;
            if(line.push(out))++i;else std::this_thread::yield();
        }
    });
    for(int i=0;i<total;) {
        if(!line.pop(e)) {std::this_thread::yield();continue;}
        if(e.amount!=i || e.time!=uint64_t(i)*3) {std::printf("%d instead of %d\n",e.amount,i);require(false,"Order across threads");}
        ++i;
    }
    producer.join();
}

std::atomic<bool> gone{};
std::atomic<unsigned> calls{},late{};
bool guarded(Hand& h) noexcept {
    if(gone)++late;
    h.x+=1;
    for(int i=0;i<200;++i)YieldProcessor();
    if(gone)++late;
    ++calls;
    return true;
}
std::atomic<bool> hang{},entered{};
bool slow() noexcept {entered=true;while(hang)Sleep(1);return true;}
void door() {
    Door<Hand&> door;
    Hand h;
    require(!door && !door(h) && h.x==0,"A closed door calls nothing");
    std::atomic<bool> stop{};
    std::thread caller([&] {Hand mine;while(!stop)door(mine);});
    for(int i=0;i<1000;++i) {
        gone=false;
        const auto before=calls.load();
        door.open(guarded);
        for(int k=0;k<20000 && calls==before;++k)std::this_thread::yield();
        require(door.shut(5000),"Nobody hangs in there");
        gone=true; // now the code behind it may be removed
        for(int k=0;k<300;++k)YieldProcessor();
    }
    stop=true;
    caller.join();
    std::printf("door: %u calls, %u too late\n",calls.load(),late.load());
    require(calls>500 && !late,"After shut() no call may run or begin");
    // A call that hangs is reported, so that its hook stays.
    Door<> stuck;
    hang=true;
    stuck.open(slow);
    std::thread inside([&] {stuck();});
    while(!entered)Sleep(1);
    require(!stuck.shut(30),"A call that hangs must be reported");
    hang=false;
    inside.join();
    require(stuck.shut(1000),"And afterwards the door closes");
}

void lease() {
    Lease l;
    require(!l.play(1000) && !l.use(1000) && !l.park(1000),"Nobody was seen yet");
    l.headset=1000;l.game=1000;l.desk=1000;
    require(l.play(1300) && l.use(1300) && !l.play(1301) && !l.use(1301),"The headset proves itself every 300 ms");
    l.headset=5000;
    require(l.play(3000) && !l.play(3001) && l.park(1250) && !l.park(1251) && l.use(1500) && !l.use(1501),"Game and desk have their own limits");
    require(hub.live==false && hub.under==false && !hub.panelAsked && !hub.park && !hub.hand && !hub.enabled,"At the start nothing is on");
}
}

int main() {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    lease();
    queue();
    door();
    latest();
    std::puts("Pane exchange passed");
}
