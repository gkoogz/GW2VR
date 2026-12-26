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
        auto use=shape.front()=='l' ? Cache::Use::CurrentOnly : Cache::Use::History;
        sources.push_back({v->GetBufferPointer(),v->GetBufferSize(),use});
        return true;
    };
    for(const auto shape:samples::shapes) if(!add(shape)) return false;
    const auto count=sources.size();

    Cache serial,warm,reference(Cache::Library::DynamicOnly);
    auto measure=[&](Cache& cache) {
        auto start=Clock::now();
        auto links=cache.prepare(sources);
        double ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        std::cout<<links<<" layouts, "<<cache.builtIn()<<" built-in, "<<ms<<" ms\n";
        return links==count && cache.prepare(sources)==0;
    };
    if(libraryFirst) {
        if(!measure(warm) || !measure(reference)) return false;
    } else if(!measure(reference) || !measure(warm)) return false;
    if(reference.builtIn()!=0 || warm.builtIn()!=count) return false;

    // Exercise a mixed batch, a new interface in both modes, repeats,
    // and malformed input. A miss must never reuse the nearest hit.
    if(!add("h11221") || !add("l11221")) return false;
    auto mixed=sources;
    mixed.push_back({});
    mixed.push_back(mixed.front());
    mixed.push_back(sources.back());
    Cache cold;
    if(cold.prepare(mixed)!=count+2 || cold.builtIn()!=count || cold.layouts()!=count+2 ||
       warm.prepare(mixed)!=2 || warm.builtIn()!=count || reference.prepare(mixed)!=2) return false;
    for(const auto& s:sources) {
        Link a,b,c,d;
        if(!reference.get(s.data,s.size,a,s.use) || !warm.get(s.data,s.size,b,s.use) ||
           !serial.get(s.data,s.size,c,s.use) || !cold.get(s.data,s.size,d,s.use) ||
           !same(a,b) || !same(a,c) || !same(a,d)) return false;
    }
    Link invalid;
    return !serial.get(nullptr,0,invalid) && !invalid.bytecode &&
           serial.builtIn()==count && reference.builtIn()==0;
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
