#include "PoseConstants.h"
#include "ScalarPose.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <vector>

namespace {
using Bytes=std::vector<uint8_t>;
using vr::pose_constants::original;
struct Restore {
    unsigned previous=_mm_getcsr();
    ~Restore(){_mm_setcsr(previous);}
};
void compare(const Bytes& l,const Bytes& r,size_t n,size_t offset,float t) {
    for(int alias=0;alias<3;++alias) {
        Bytes dst=alias==1 ? l : alias==2 ? r : Bytes(l.size(),0xdc);
        Bytes expect=dst;
        const auto a=alias==1 ? dst.data() : l.data();
        const auto b=alias==2 ? dst.data() : r.data();
        original(expect.data()+offset,l.data()+offset,r.data()+offset,n,t);
        vr::pose_constants::interpolate(dst.data()+offset,a+offset,b+offset,n,t);
        if(dst!=expect) {
            auto i=std::mismatch(dst.begin(),dst.end(),expect.begin()).first-dst.begin();
            std::printf("size %zu, alignment %zu, alias %d, weight %.6f, first difference %td\n",n,offset,alias,t,i);
            throw std::runtime_error("Changed a pose byte or crossed an allocation boundary");
        }
    }
}
void exercise() {
    Restore csr;
    std::mt19937 random(495831);
    const auto bits=[](float x) {uint32_t v;std::memcpy(&v,&x,sizeof(v));return v;};
    const uint32_t edge[]={
        0u,0x80000000u,1u,0x80000001u,0x7fffffu,0x800000u,0x7f800000u,0xff800000u,
        0x7fa54678u,0xffa45678u,0x7fc00123u,0xffc00009u,0xdeadbeefu,0x7f7fffffu,
        bits(1.e-20f)-1u,bits(1.e-20f),bits(1.e-20f)+1u,bits(1.e9f)-1u,
        bits(1.e9f),bits(1.e9f)+1u,bits(-1.f),bits(.5f)
    };
    for(unsigned mode:{0u,0x8040u}) {
        _mm_setcsr((csr.previous&~0x8040u)|mode);
        for(size_t n=0;n<=200;++n) {
            const size_t offset=n%16;
            Bytes l(n+32,0),r(n+32,0);
            for(size_t i=0;i<n;i+=4) {
                uint32_t a=edge[random()%std::size(edge)],b=edge[random()%std::size(edge)];
                std::memcpy(l.data()+i+offset,&a,4);std::memcpy(r.data()+i+offset,&b,4);
            }
            for(float t:{0.f,.0369f,.5f,.99995f,1.f})compare(l,r,n,offset,t);
            compare(l,l,n,offset,.625f);
        }
        for(size_t n:{400u,16656u,16688u,16720u,65536u})for(unsigned offset=0;offset<16;++offset) {
            Bytes l(n+64),r(n+64);
            for(size_t i=0;i<n;i+=4) {
                const auto a=random(),b=i%192<64?a:random();
                std::memcpy(l.data()+i+offset,&a,4);std::memcpy(r.data()+i+offset,&b,4);
            }
            compare(l,r,n,offset,float(random()%10000)*.0001f);
        }
    }
}
using Mix=decltype(&original);
__declspec(noinline) double measure(Mix op,const Bytes& a,const Bytes& b,Bytes& out,size_t bytes) {
    constexpr size_t loops=16;
    auto start=std::chrono::steady_clock::now();
    for(size_t j=0;j<loops;++j)for(size_t i=0;i<a.size();i+=bytes)
        op(out.data()+i,a.data()+i,b.data()+i,bytes,float(j+1)/loops);
    return std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count()/loops;
}
void bench(size_t bytes,unsigned dirty) {
    constexpr size_t parts=24;
    Bytes a(parts*bytes),b(a.size()),out(a.size());
    std::mt19937 rng(62);
    for(size_t i=0;i<a.size();i+=4) {
        const float p=float(int(rng()%250000)-125000)/5000.f;
        const float q=(i/64)%10*10>=dirty ? p : p+float(1+rng()%500)*.0002f;
        std::memcpy(a.data()+i,&p,4);std::memcpy(b.data()+i,&q,4);
    }
    std::array<std::vector<double>,2> samples;
    for(unsigned n=0;n<26;++n) {
        const unsigned v=((n+1)/2)%2;
        auto us=measure(v?vr::pose_constants::interpolate:original,a,b,out,bytes);
        if(n>1)samples[v].push_back(us);
    }
    for(auto& s:samples)std::sort(s.begin(),s.end());
    std::printf("%zu x %zu, %u%% changed chunks, median us per group: scalar %.3f, SSE2 %.3f\n",
                parts,bytes,dirty,samples[0][6],samples[1][6]);
}
}
int main(int argc,char** argv) try {
    exercise();
    if(argc==2 && !std::strcmp(argv[1],"--cost")) {
        for(size_t n:{400u,16656u}) for(unsigned dirty:{0u,10u,50u,100u})bench(n,dirty);
    }
    std::puts("Pose constant checks passed.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
