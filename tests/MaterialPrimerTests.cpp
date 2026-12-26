#include "MaterialSources.h"
#include "ShaderLink.h"
#include "../tools/MaterialLayouts.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <thread>

namespace {
using Cache=vr::MaterialLinkCache;
using Link=vr::ShaderLink;
using Use=Cache::Use;
using Code=std::vector<uint8_t>;
using Clock=std::chrono::steady_clock;
void require(bool pass,const char* why) {
    if(!pass) throw std::runtime_error(why);
}
std::shared_ptr<const Code> vertex(std::string_view shape) {
    auto blob=samples::makeVertex(shape);
    require(blob!=nullptr,"Synthetic program");
    const auto* bytes=static_cast<const uint8_t*>(blob->GetBufferPointer());
    return std::make_shared<const Code>(bytes,bytes+blob->GetBufferSize());
}
bool same(const Link& a,const Link& b) {
    return a.bytecode && b.bytecode && a.positionRegister==b.positionRegister &&
           a.bytecode->GetBufferSize()==b.bytecode->GetBufferSize() &&
           !std::memcmp(a.bytecode->GetBufferPointer(),b.bytecode->GetBufferPointer(),
                        a.bytecode->GetBufferSize());
}
void examined(Cache& cache,size_t n) {
    auto until=Clock::now()+std::chrono::seconds(8);
    while(cache.ahead().examined<n && Clock::now()<until)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    require(cache.ahead().examined==n,"Registration backlog did not drain");
}
void check() {
    auto first=vertex("c221224"),second=vertex("c313424"),ordinary=vertex("44");
    auto feed=std::make_shared<vr::MaterialSources>();
    require(!feed->offer(nullptr) && !feed->offer(std::make_shared<Code>(262145)),"Invalid sources admitted");
    std::weak_ptr<const Code> discarded;
    {
        const auto gone=vertex("c321211");
        discarded=gone;
        require(feed->offer(gone),"Weak capture");
    }
    require(discarded.expired(),"Source registry held a dead program");
    const auto broken=std::make_shared<const Code>(44,0);
    require(feed->offer(broken) && feed->offer(ordinary) && feed->offer(first) && feed->offer(first),"Offer");
    Cache ahead,reference(Cache::Library::DynamicOnly);
    ahead.watch(feed);
    examined(ahead,5);
    const auto initial=ahead.ahead();
    require(initial.attempted==2 && initial.ready==2 && !initial.used && !ahead.layouts(),
            "Duplicate, built-in, expired or invalid sources triggered work");
    ahead.watch(feed);
    require(feed->offer(second),"Late offer");
    examined(ahead,6);
    require(ahead.ahead().ready==4 && ahead.ahead().attempted==4,"Missed late layout");
    const auto start=Clock::now();
    require(ahead.prepare({{second->data(),second->size(),Use::History},
                           {second->data(),second->size(),Use::CurrentOnly},
                           {ordinary->data(),ordinary->size(),Use::CurrentOnly}})==3,"Batch lookup");
    Link link;
    for(auto use:{Use::CurrentOnly,Use::History})
        require(ahead.get(first->data(),first->size(),link,use),"Single lookup");
    const auto after=Clock::now();
    require(ahead.builtIn()==1 && ahead.ahead().used==4 && ahead.layouts()==5,
            "Ahead and shipped programs counted together");
    for(const auto& v:{first,second}) for(auto use:{Use::CurrentOnly,Use::History}) {
        Link expected;
        require(ahead.get(v->data(),v->size(),link,use) &&
                reference.get(v->data(),v->size(),expected,use) && same(expected,link),
                "Early and on-demand links differ");
    }
    std::printf("Four prepared links and one built-in: %.3f ms. Four on demand: %.3f ms.\n",
                std::chrono::duration<double,std::milli>(after-start).count(),
                std::chrono::duration<double,std::milli>(Clock::now()-after).count());
    require(ahead.ahead().used==4 && !ahead.get(broken->data(),broken->size(),link) && !link.bytecode,
            "Invalid link or repeated credit");
    auto unrelated=vertex("c313432");
    require(ahead.get(unrelated->data(),unrelated->size(),link) && ahead.ahead().used==4,
            "Unregistered program did not fall back");
    auto next=std::make_shared<vr::MaterialSources>();
    ahead.watch(next);
    require(!ahead.ahead().examined && ahead.layouts()==6,"Device change lost active links");
    reference.watch(feed);
    require(!reference.ahead().examined,"Dynamic-only testing silently warmed its cache");
}
void stopAndBound() {
    auto v=vertex("c42313");
    for(int i=0;i<6;++i) {
        auto feed=std::make_shared<vr::MaterialSources>();
        Cache active;
        active.watch(feed);
        for(size_t n=0;n<vr::MaterialSources::limit;++n) require(feed->offer(v),"Early limit");
        require(!feed->offer(v),"Unbounded weak registry");
        if(i%2) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        // The session can end at any point, including inside D3DCompile.
    }
}
}
int main() try {
    check();
    stopAndBound();
    std::puts("PASS: pre-registration, late additions, aliases, lifetimes and shutdown.");
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
