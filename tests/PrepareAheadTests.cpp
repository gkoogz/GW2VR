// CPU-only tests for the motion host. No renderer, adapter or game required.
#include "PrepareAhead.h"
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <thread>

namespace {
using namespace std::chrono_literals;
void check(bool ok) {
    if(!ok)throw std::runtime_error("Prepare-ahead check failed");
}
struct Pages { std::unique_ptr<int> value; };
struct Build {
    std::unique_ptr<int> value;
    std::atomic<unsigned>* calls;
    std::unique_ptr<int> operator()(Pages* pages,double ms) {
        ++*calls;
        check(ms>=0 && value!=nullptr);
        if(*value<0)throw std::runtime_error("Test build failure");
        if(pages) {
            check(pages->value!=nullptr);
            *value+=*pages->value;
        }
        return std::move(value);
    }
};
using Ahead=vr::audit::PrepareAhead<Pages,Build,std::unique_ptr<int>>;
void run() {
    std::atomic<unsigned> calls{};
    Ahead ahead;
    Ahead::Permit permit;
    const auto make=[&](int n){return Build{std::make_unique<int>(n),&calls};};

    // Finish preparation before the world has authorized this packet.
    std::promise<void> ready;
    ahead.start(permit,[&](Pages& pages) {
        pages.value=std::make_unique<int>(40);
        ready.set_value();
    });
    check(permit && ready.get_future().wait_for(5s)==std::future_status::ready);
    check(!ahead.idle() && !ahead.drain() && !calls);
    Ahead::Permit other;
    ahead.start(other,[](Pages&){});
    check(!other);
    auto first=ahead.commit(permit,make(2));
    check(*first.get()==42 && calls==1);
    permit.reset();

    // Approval can also be first. Returning a future must never wait for
    // the remaining pages to finish or let the tail read partial results.
    std::promise<void> go;
    ahead.start(permit,[wait=go.get_future()](Pages& pages) {
        check(wait.wait_for(5s)==std::future_status::ready);
        pages.value=std::make_unique<int>(17);
    });
    check(bool(permit));
    auto second=ahead.commit(permit,make(3));
    check(second.wait_for(0s)!=std::future_status::ready && calls==1);
    go.set_value();
    check(*second.get()==20 && calls==2);
    permit.reset();

    // A failed prefix retries ordinary page creation via a null argument.
    ahead.start(permit,[](Pages& pages) {
        pages.value=std::make_unique<int>(1);
        throw std::bad_alloc();
    });
    check(bool(permit));
    check(*ahead.commit(permit,make(30)).get()==30 && calls==3);
    permit.reset();

    // Import failed. The worker must release the packet without running
    // the build, then allow a later packet through the same slot.
    auto held=std::make_shared<int>(0);
    std::weak_ptr<int> weak=held;
    ahead.start(permit,[packet=std::move(held)](Pages&) {++*packet;});
    check(bool(permit));
    permit.reset();
    const auto deadline=std::chrono::steady_clock::now()+5s;
    while(!ahead.drain() && std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
    check(ahead.idle() && weak.expired() && calls==3);

    ahead.start(permit,[](Pages&){});
    check(bool(permit));
    auto failed=ahead.commit(permit,make(-1));
    bool threw=false;
    try {(void)failed.get();}catch(const std::runtime_error&) {threw=true;}
    check(threw && calls==4);
    {
        Ahead onClose;
        Ahead::Permit abandoned;
        onClose.start(abandoned,[](Pages&){});
        check(bool(abandoned));
    }
    const auto& counts=vr::audit::packetPrep;
    check(counts.started==6 && counts.completed==4 && counts.aborted==2 && counts.hiddenUs<=counts.earlyUs);
}
}
int main() {
    try {run();return 0;}
    catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
}
