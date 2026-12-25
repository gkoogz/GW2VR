#pragma once
// Only in the test rig (GW2VR_RIG): what the light costs, written to gpulog.txt
// and producerlog.txt in scratch/motion. Never waits for the graphics card.
#ifdef GW2VR_RIG
#include "../src/LightMemory.h"
#include "../src/SkyEdge.h"
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
namespace vr::rigcost {
inline unsigned state() {
    return (switches::trueLight.on()?1u:0u)|(switches::lightMemory.on()?2u:0u)|(switches::lightRest.on()?4u:0u)|
           (switches::steadyPicture.on()?8u:0u)|(switches::finishedSky.on()?16u:0u)|(switches::steadyCurve.on()?32u:0u);
}
// Every eye pair, summed as long as no switch changes. The first pairs after a
// change still belong to the state before and are left out.
inline void pair(float ms) {
    static unsigned key=~0u,skip=0,n=0;
    static double sum=0,square=0;
    const unsigned now=state();
    if(now!=key || n>=400) {
        if(n>=20) if(FILE* f=nullptr;!fopen_s(&f,"D:/GW2VR/Claude/swarm/scratch/motion/gpulog.txt","a") && f) {
            const double mean=sum/n;
            std::fprintf(f,"%llu state %u pairs %u mean %.4f sd %.4f\n",static_cast<unsigned long long>(GetTickCount64()),key,n,mean,
                         std::sqrt(std::max(0.,square/n-mean*mean)));
            std::fclose(f);
        }
        if(now!=key) skip=25;
        key=now;n=0;sum=square=0;
    }
    if(skip) {--skip;return;}
    ++n;sum+=ms;square+=double(ms)*ms;
}
// Time on the game's own render thread, and on its card for the shadow maps.
class Producer {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Query {Ptr<ID3D11Query> frame,begin,end;bool asked{};};
    Query queries_[6];
    unsigned next_{},frames_{},measured_{};
    double cpu_[3]{},most_[3]{},now_[3]{},gpu_{},gpuMost_{};
    static double micros() {
        static const double scale=[]{LARGE_INTEGER f;QueryPerformanceFrequency(&f);return 1e6/double(f.QuadPart);}();
        LARGE_INTEGER t;QueryPerformanceCounter(&t);return double(t.QuadPart)*scale;
    }
public:
    enum Part {Lamps,Shadow,Read};
    class Timer {
        Producer& owner_;Part part_;double from_;
    public:
        Timer(Producer& owner,Part part):owner_(owner),part_(part),from_(micros()) {}
        ~Timer() {owner_.now_[part_]+=micros()-from_;}
    };
    void collect(ID3D11DeviceContext* c) {
        for(auto& q:queries_) if(q.asked) {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d{};UINT64 a{},b{};
            if(c->GetData(q.frame.Get(),&d,sizeof d,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK ||
               c->GetData(q.begin.Get(),&a,sizeof a,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK ||
               c->GetData(q.end.Get(),&b,sizeof b,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK) continue;
            q.asked=false;
            if(!d.Disjoint && d.Frequency && b>=a) {const double us=double(b-a)*1e6/double(d.Frequency);gpu_+=us;gpuMost_=std::max(gpuMost_,us);++measured_;}
        }
    }
    Query* begin(ID3D11DeviceContext* c) {
        auto& q=queries_[next_];
        if(q.asked) return nullptr;
        if(!q.frame) {
            Ptr<ID3D11Device> device;c->GetDevice(&device);
            D3D11_QUERY_DESC d{D3D11_QUERY_TIMESTAMP_DISJOINT,0},t{D3D11_QUERY_TIMESTAMP,0};
            if(FAILED(device->CreateQuery(&d,&q.frame)) || FAILED(device->CreateQuery(&t,&q.begin)) || FAILED(device->CreateQuery(&t,&q.end))) return nullptr;
        }
        next_=(next_+1)%6;
        c->Begin(q.frame.Get());c->End(q.begin.Get());
        return &q;
    }
    static void end(ID3D11DeviceContext* c,Query* q) {
        if(!q) return;
        c->End(q->end.Get());c->End(q->frame.Get());q->asked=true;
    }
    // Once for every captured frame.
    void frame(unsigned lamps) {
        for(int i=0;i<3;++i) {cpu_[i]+=now_[i];most_[i]=std::max(most_[i],now_[i]);now_[i]=0;}
        if(++frames_<100) return;
        if(FILE* f=nullptr;!fopen_s(&f,"D:/GW2VR/Claude/swarm/scratch/motion/producerlog.txt","a") && f) {
            std::fprintf(f,"%llu true-light %d lamps %u | microseconds per captured frame on the game's render thread, mean (most): lamp copies %.1f (%.1f), shadow maps %.1f (%.1f), reading back %.1f (%.1f) | on the card for the shadow maps %.1f (%.1f) of %u\n",
                static_cast<unsigned long long>(GetTickCount64()),int(switches::trueLight.on()),lamps,cpu_[0]/frames_,most_[0],cpu_[1]/frames_,most_[1],cpu_[2]/frames_,most_[2],
                measured_?gpu_/measured_:0.,gpuMost_,measured_);
            std::fclose(f);
        }
        frames_=measured_=0;gpu_=gpuMost_=0;
        for(int i=0;i<3;++i) cpu_[i]=most_[i]=0;
    }
};
} // namespace vr::rigcost
#endif
