// CPU only. No arguments checks correctness. --bench [rounds] also times
// full packing, including index construction and destruction (or clear).
// No byte hashing, comparison, padding or copies are elided in either arm.
#include "ConstantIndex.h"
#include <emmintrin.h>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <unordered_map>

namespace {
using Bytes=std::vector<uint8_t>;
using Clock=std::chrono::steady_clock;
struct Entry {size_t bytes,offset;};
using Chain=vr::ConstantIndex<Entry>;
void require(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}

// Standalone copy of SurfacePages.h's ConstantPage::keyFor. Share the same
// SSE2 computation between both paths, including the partial-cache-line tail.
uint64_t keyFor(const uint8_t* data,size_t n) {
    const auto mix=[](__m128i h,__m128i row) {
        return _mm_xor_si128(_mm_add_epi64(h,_mm_slli_epi64(h,5)),row);
    };
    const auto load=[data](size_t i) {
        return _mm_loadu_si128(reinterpret_cast<const __m128i*>(data+i));
    };
    auto h=_mm_setzero_si128();
    size_t i=0;
    if(n>=64) {
        auto b=h,c=h,d=h;
        for(;i+64<=n;i+=64) {
            h=mix(h,load(i));b=mix(b,load(i+16));
            c=mix(c,load(i+32));d=mix(d,load(i+48));
        }
        h=mix(mix(mix(h,b),c),d);
    }
    for(;i<n;i+=16)h=mix(h,load(i));
    alignas(16) uint64_t halves[2];
    _mm_store_si128(reinterpret_cast<__m128i*>(halves),h);
    return (halves[0]*0x9e3779b97f4a7c15ull+halves[1])^n;
}

struct Stock {
    std::unordered_multimap<uint64_t,Entry> index;
    size_t size() const {return index.size();}
    void clear() {index.clear();}
    void emplace(uint64_t k,Entry e) {index.emplace(k,std::move(e));}
    template<class Exact> Entry* find(uint64_t k,Exact exact) {
        const auto range=index.equal_range(k);
        for(auto i=range.first;i!=range.second;++i)
            if(exact(i->second))return &i->second;
        return nullptr;
    }
};
struct Page {
    std::vector<Bytes> requests;
    size_t limit=16u<<20;
};
using Job=std::vector<Page>;
struct Result {
    Bytes store;
    std::vector<std::array<unsigned,2>> ranges; // first/count in 16-byte registers
    size_t unique{};
    bool operator==(const Result& b) const {
        return unique==b.unique && ranges==b.ranges && store==b.store;
    }
};
using Results=std::vector<Result>;

// The lookup callback is the only decision about equivalence. Numeric keys
// may collide freely, including equal prefixes, unequal lengths and NaNs.
template<bool Collide=false,class Index>
void fill(const Page& page,Index& index,Result& result) {
    auto& store=result.store;
    store.clear();
    result.ranges.resize(page.requests.size());
    for(size_t i=0;i<page.requests.size();++i) {
        const auto& data=page.requests[i];
        const auto n=data.size();
        auto& range=result.ranges[i];
        range={};
        if(!n || n>65536 || (n&15))continue;
        const auto padded=(n+255u)&~size_t(255);
        const auto key=Collide?uint64_t(0):keyFor(data.data(),n);
        if(auto* e=index.find(key,[&](const Entry& x) {
            return x.bytes==n && !std::memcmp(store.data()+x.offset,data.data(),n);
        })) {
            range={unsigned(e->offset/16),unsigned(padded/16)};
            continue;
        }
        const auto offset=store.size();
        if(offset+padded>page.limit)continue;
        store.insert(store.end(),data.begin(),data.end());
        store.resize(offset+padded,0);
        index.emplace(key,Entry{n,offset});
        range={unsigned(offset/16),unsigned(padded/16)};
    }
    result.unique=index.size();
}
template<class Index,bool Recycle>
struct Runner {
    Index kept;
    Results result;
    void run(const Job& job) {
        result.resize(job.size());
        for(size_t i=0;i<job.size();++i) {
            if constexpr(Recycle) {
                fill(job[i],kept,result[i]);
                kept.clear();
            } else {
                Index local;
                fill(job[i],local,result[i]);
            }
        }
    }
};
uint32_t roll(uint32_t& x) {
    x^=x<<13;x^=x>>17;x^=x<<5;
    return x;
}

void edgeCases() {
    // All keys collide, even after multiple resizes. Revisit each row on
    // a full page, including a different length with the same byte prefix.
    Page p;
    for(unsigned i=0;i<260;++i) {
        Bytes a(i%2?32:16);
        const uint32_t nan=0x7fc00000u+(i/2);
        std::memcpy(a.data()+12,&nan,4);
        p.requests.push_back(std::move(a));
    }
    p.requests.push_back(Bytes(16,0));
    p.requests.push_back(Bytes(16,0));
    p.requests.back()[3]=128; // -0.0f
    const auto count=p.requests.size();
    p.limit=count*256;
    p.requests.push_back(Bytes(16,7));
    for(size_t i=count;i--;) {
        auto copy=p.requests[i];
        p.requests.push_back(std::move(copy));
    }
    Chain chain;
    Stock stock;
    Result a,b;
    fill<true>(p,stock,a);
    fill<true>(p,chain,b);
    require(a==b && b.unique==count && b.store.size()==p.limit,"collision or saturation");
    require(!b.ranges[count][1],"accepted a fresh row beyond capacity");
    for(size_t i=0;i<count;++i) {
        const auto& row=b.ranges[i];
        require(row[0]==16*i && row[1]==16 && row==b.ranges[2*count-i],"broken reverse lookup");
        const auto& src=p.requests[i];
        auto start=b.store.begin()+i*256;
        require(std::equal(src.begin(),src.end(),start) &&
                std::all_of(start+src.size(),start+256,[](uint8_t v){return !v;}),"padding or bytes");
    }
    chain.clear();
    require(!chain.size() && !chain.find(0,[](const Entry&){return true;}),"stale row");
    Page limits;
    limits.requests={Bytes{},Bytes(7),Bytes(65552),Bytes(65536,1),Bytes(272),Bytes(16),Bytes(65536,1)};
    limits.limit=65536+256;
    fill(limits,chain,b);
    require(b.unique==2 && b.store.size()==limits.limit && !b.ranges[0][1] && !b.ranges[1][1] &&
            !b.ranges[2][1] && b.ranges[3][1]==4096 && !b.ranges[4][1] &&
            b.ranges[5][0]==4096 && b.ranges[6]==b.ranges[3],"invalid or maximum-sized row");
    // Simulate an optional immutable proof stored in an entry. An old page
    // must release the final strong reference even if the capacity survives.
    vr::ConstantIndex<std::shared_ptr<const int>> leases;
    auto token=std::make_shared<const int>(17);
    std::weak_ptr<const int> weak=token;
    leases.emplace(0,std::move(token));
    for(unsigned i=1;i<513;++i)leases.emplace(uint64_t(i)<<32,{});
    require(!weak.expired(),"lost proof during growth");
    leases.clear();
    require(weak.expired(),"proof held by recycled capacity");
}

// PageTraffic delta15 takes 03 / 04 averaged 945608+609875 and
// 1484063+682073 padded bytes, with 550 and 580 unique ranges per build.
// Round each byte total to 256 and apportion unique counts by page bytes.
// Individual sizes and repeat counts were not recorded. Vary them here
// while keeping the exact chosen totals and independent storage per call.
Page measuredShape(size_t target,size_t count,bool repeats,uint32_t seed) {
    Page p;
    std::vector<size_t> units(count,1);
    size_t remaining=target/256-count;
    while(remaining) {
        auto& u=units[roll(seed)%count];
        const auto add=std::min({remaining,256-u,size_t(1+roll(seed)%24)});
        u+=add;
        remaining-=add;
    }
    for(uint32_t i=0;i<count;++i) {
        Bytes data(units[i]*256-16*(roll(seed)%16));
        for(size_t j=0;j<data.size();j+=16) {
            const auto v=roll(seed);
            std::memcpy(data.data()+j,&v,4);
        }
        std::memcpy(data.data()+12,&i,4);
        p.requests.push_back(std::move(data));
        if(repeats) {
            auto duplicate=p.requests[roll(seed)%p.requests.size()];
            p.requests.push_back(std::move(duplicate));
        }
    }
    return p;
}
// Same sparse transform, dense and four-way sharing patterns as the
// existing constantPackingCost test in StreamReplayTests.cpp.
Page fixedSize(unsigned kind) {
    Page p;
    for(uint32_t i=0;i<1300;++i) {
        Bytes data(512,1);
        if(kind==0)std::memcpy(data.data()+196,&i,4);
        else if(kind==1) {
            uint32_t x=i+13;
            for(auto& b:data) {x=x*1664525u+1013904223u;b=uint8_t(x>>24);}
        } else data[128]=uint8_t(i%4);
        p.requests.push_back(std::move(data));
    }
    return p;
}

void exercise(const char* label,const Job& job,size_t wanted,size_t expectedBytes,unsigned rounds) {
    Runner<Stock,false> stock;
    Runner<Stock,true> reusedStock;
    Runner<Chain,false> chain;
    Runner<Chain,true> reusedChain;
    stock.run(job);
    const auto reference=stock.result;
    size_t calls=0,unique=0,bytes=0;
    for(const auto& r:reference) {
        calls+=r.ranges.size();unique+=r.unique;bytes+=r.store.size();
    }
    require(unique==wanted && bytes==expectedBytes,"synthetic shape missed target");
    std::array<std::vector<double>,4> times;
    for(auto& t:times)t.reserve(rounds);
    // Warm the page storage for each arm. Only the explicit reuse arms
    // retain an empty index. Include index destruction / clearing, and
    // verify every range and every padded byte outside every timing window.
    for(unsigned r=0;r<rounds+2;++r) {
        for(unsigned j=0;j<4;++j) {
            const auto arm=((r&1?3-j:j)+r/2)%4;
            auto test=[&](auto& runner) {
                const auto start=Clock::now();
                runner.run(job);
                const auto us=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                require(runner.result==reference,"packed bytes or offsets differ");
                if(r>=2)times[arm].push_back(us);
            };
            switch(arm) {
            case 0:test(stock);break;
            case 1:test(reusedStock);break;
            case 2:test(chain);break;
            case 3:test(reusedChain);break;
            }
        }
    }
    if(!rounds)return;
    const char* names[]{"multimap","multimap_clear","chain","chain_clear"};
    for(unsigned i=0;i<4;++i) {
        auto& t=times[i];
        std::sort(t.begin(),t.end());
        const auto med=.5*(t[(t.size()-1)/2]+t[t.size()/2]);
        std::printf("%s,%zu,%zu,%zu,%zu,%s,%u,%.3f,%.3f\n",label,job.size(),calls,unique,bytes,
            names[i],rounds,med,t[(t.size()*9+9)/10-1]);
    }
}
} // namespace

int main(int argc,char** argv) try {
    unsigned rounds=0;
    if(argc!=1) {
        require(argc<=3 && !std::strcmp(argv[1],"--bench"),"Usage: ConstantIndexTests [--bench [rounds]]");
        rounds=24;
        if(argc==3) {
            char* end=nullptr;
            rounds=std::strtoul(argv[2],&end,10);
            require(*end=='\0' && rounds && rounds<=1000,"expected 1..1000 rounds");
        }
    }
    edgeCases();
    if(rounds)std::puts("shape,pages,calls,unique,padded_bytes,index,rounds,median_us,p90_us");
    for(bool repeat:{false,true}) {
        exercise(repeat?"03_repeat":"03_unique",
                 {measuredShape(945664,334,repeat,149),measuredShape(609792,216,repeat,701)},
                 550,945664+609792,rounds);
        exercise(repeat?"04_repeat":"04_unique",
                 {measuredShape(1484032,397,repeat,991),measuredShape(681984,183,repeat,877)},
                 580,1484032+681984,rounds);
    }
    exercise("translation",{fixedSize(0)},1300,1300*512,rounds);
    exercise("dense",{fixedSize(1)},1300,1300*512,rounds);
    exercise("shared",{fixedSize(2)},4,4*512,rounds);
    if(!rounds)std::puts("Constant index passed: offsets, padding, collisions, limits, leases and rebuilds.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"ConstantIndexTests: %s\n",e.what());
    return 1;
}
