#include "ShaderLink.h"
#include "../tools/MaterialLayouts.h"
#include <chrono>
#include <cstring>
#include <iostream>
#include <vector>

namespace {
using Cache=vr::MaterialLinkCache;
using Link=vr::ShaderLink;
using Clock=std::chrono::steady_clock;

bool same(const Link& a,const Link& b) {
    return a.positionRegister==b.positionRegister && a.bytecode && b.bytecode &&
        a.bytecode->GetBufferSize()==b.bytecode->GetBufferSize() &&
        !std::memcmp(a.bytecode->GetBufferPointer(),b.bytecode->GetBufferPointer(),
                     a.bytecode->GetBufferSize());
}

bool check(bool libraryFirst) {
    std::vector<Microsoft::WRL::ComPtr<ID3DBlob>> inputs;
    std::vector<Cache::Source> sources;
    auto add=[&](std::string_view shape) {
        auto v=samples::makeVertex(shape);
        if(!v) return false;
        inputs.push_back(v);
        for(auto use:{Cache::Use::CurrentOnly,Cache::Use::History})
            sources.push_back({v->GetBufferPointer(),v->GetBufferSize(),use});
        return true;
    };
    for(const auto shape:samples::shapes) if(!add(shape)) return false;
    const auto count=sources.size();

    if(samples::makeVertex("c") || samples::makeVertex("c04") ||
       samples::makeVertex("3c") || samples::makeVertex("11x")) return false;
    Cache serial,warm,live(Cache::Library::DynamicOnly),history(Cache::Library::DynamicOnly);
    auto reference=[&](const Cache::Source& s)->Cache& {
        return s.use==Cache::Use::CurrentOnly ? live:history;
    };
    auto measure=[&](bool library) {
        auto start=Clock::now();
        std::size_t links=0;
        if(library) links=warm.prepare(sources);
        else for(auto* cache:{&live,&history}) {
            std::vector<Cache::Source> part;
            for(auto s:sources) if(&reference(s)==cache) part.push_back(s);
            links+=cache->prepare(part);
            if(cache->prepare(part)) return false;
        }
        double ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        std::cout<<links<<" layouts, "<<(library ? warm.builtIn() : 0)<<" built-in, "<<ms<<" ms\n";
        return links==count && (!library || warm.prepare(sources)==0);
    };
    if(!measure(libraryFirst) || !measure(!libraryFirst)) return false;
    if(live.builtIn() || history.builtIn() || warm.builtIn()!=count) return false;

    // Exercise a mixed batch, a new interface in both modes, repeats,
    // and malformed input. A miss must never reuse the nearest hit.
    if(!add("11221")) return false;
    auto mixed=sources;
    mixed.push_back({});
    mixed.push_back(mixed.front());
    mixed.push_back(sources.back());
    Cache cold;
    if(cold.prepare(mixed)!=count+2 || cold.builtIn()!=count || cold.layouts()!=count+2 ||
       warm.prepare(mixed)!=2 || warm.builtIn()!=count || warm.layouts()!=count+2) return false;
    for(const auto& s:sources) {
        Link a,b,c,d;
        if(!reference(s).get(s.data,s.size,a,s.use) || !warm.get(s.data,s.size,b,s.use) ||
           !serial.get(s.data,s.size,c,s.use) || !cold.get(s.data,s.size,d,s.use) ||
           !same(a,b) || !same(a,c) || !same(a,d)) return false;
    }
    Link invalid;
    return !serial.get(nullptr,0,invalid) && !invalid.bytecode &&
           serial.builtIn()==count && !live.builtIn() && !history.builtIn();
}
} // namespace

int main(int argc,char** argv) {
    const bool repeat=argc>1 && std::strcmp(argv[1],"--repeat")==0;
    for(int i=0;i<(repeat?6:1);++i) if(!check(i%2==0)) {
        std::cerr<<"Material bytecode, lookup or fallback mismatch\n";
        return 1;
    }
    std::cout<<"PASS: built-in and dynamic links are byte-identical, including mixed fallback.\n";
    return 0;
}
