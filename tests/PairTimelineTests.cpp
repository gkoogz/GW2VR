#ifndef GW2VR_TEST_PAIR_TIMELINE
#define GW2VR_TEST_PAIR_TIMELINE
#endif
#include "../src/PairExchange.h"
#include "PairTimeline.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

namespace {
using namespace vr::audit;
using Microsoft::WRL::ComPtr;
using Exchange=vr::PairExchange<uint64_t>;
using State=Exchange::State;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return false;}} while(0)

struct Model {
    std::atomic<uint64_t> done{};
    std::atomic<bool> pauseInit{},initializing{},pauseRead{},reading{};
    HRESULT initResult=S_OK,signalResult=S_OK,lost=S_OK;
};
struct FakeFence {
    std::shared_ptr<Model> m;
    HRESULT init(std::shared_ptr<Model> model) noexcept {
        m=std::move(model);
        m->initializing=true;
        while(m->pauseInit)std::this_thread::yield();
        return m->initResult;
    }
    HRESULT signal(uint64_t) const noexcept {return m->signalResult;}
    uint64_t completed() const noexcept {
        m->reading=true;
        while(m->pauseRead)std::this_thread::yield();
        return m->done;
    }
    HRESULT removal() const noexcept {return m->lost;}
};
using Mock=pair_detail::Timeline<FakeFence>;

bool exchange() {
    Exchange e;
    int old=-1;
    const unsigned a=e.begin(),b=e.begin();
    CHECK(!e.sent(a,0) && !e.sent(a,UINT64_MAX) && e.sent(a,2));
    CHECK(!e.sent(b,2) && !e.sent(b,1) && e.sent(b,4));
    CHECK(!e.ready(a) && !e.ready(a,1) && !e.readyThrough(UINT64_MAX));
    CHECK(e.readyThrough(1)==0 && e.take(old)<0);
    CHECK(e.readyThrough(2)==1 && e.take(old)==int(a) && old<0);
    CHECK(e.readyThrough(3)==0 && e.take(old)==int(a) && old<0);
    const unsigned c=e.begin();
    CHECK(e.sent(c,6) && e.begin()<0);
    CHECK(e.readyThrough(6)==2 && !e.readyThrough(6));
    CHECK(e.take(old)==int(c) && old==int(a) && e.counts().skipped==1);
    CHECK(e.state(a)==State::Resting && e.state(b)==State::Free);
    CHECK(e.begin()==int(b) && e.sent(b,8) && !e.ready(b,4));
    CHECK(!e.readyThrough(6) && e.state(b)==State::Sent);
    CHECK(e.retire()==int(c) && e.take(old)<0);
    CHECK(e.readyThrough(8)==1 && e.state(b)==State::Free && e.take(old)<0);
    CHECK(e.rested(a) && e.rested(c));

    // An out-of-order per-record query must not reverse presentation.
    CHECK(e.begin()==int(a) && e.sent(a,10) && e.begin()==int(b) && e.sent(b,12));
    CHECK(e.ready(b,12) && e.take(old)==int(b));
    CHECK(e.ready(a,10) && e.take(old)==int(b) && old<0 && e.state(a)==State::Free);
    CHECK(e.begin()==int(a) && e.sent(a,14));
    e.drop(a);
    CHECK(e.state(a)==State::Sent && e.readyThrough(14)==1 && e.state(a)==State::Free);
    CHECK(e.begin()==int(a) && e.retire()==int(b) && e.sent(a,16));
    CHECK(e.readyThrough(16)==1 && e.take(old)<0 && e.rested(b));

    // A legacy query and an armed fence can drain during fallback.
    CHECK(e.begin()==int(a) && e.sent(a,18) && e.begin()==int(b) && e.sent(b));
    CHECK(!e.ready(b,18) && !e.readyThrough(17));
    CHECK(e.ready(b) && e.take(old)==int(b) && e.retire()==int(b));
    CHECK(e.readyThrough(18)==1 && e.take(old)<0 && e.rested(b));
    CHECK(e.begin()==int(a) && e.sent(a,20));
    e.close();
    CHECK(e.readyThrough(20)==1 && e.state(a)==State::Free && e.begin()<0);
    return true;
}

bool fifo() {
    struct Flight {unsigned slot;uint64_t ticket;double started,submitted;};
    PairFifo<Flight> q;
    CHECK(q.empty() && !q.pop());
    for(unsigned i=1;i<500;++i) {
        if(q.empty())CHECK(q.push({i%3,i*2,1.,3.}));
        CHECK(q.size()==1 && q.front().ticket==i*2);
        CHECK(q.push({(i+1)%3,i*2+2,5.,7.}) && q.full());
        CHECK(!q.push({2,9999,0.,0.}) && q.back().ticket==i*2+2);
        CHECK(q.front().slot==i%3 && q.front().submitted-q.front().started==2.);
        CHECK(q.pop() && !q.full());
    }
    CHECK(q.pop() && q.empty());
    return true;
}

bool failure() {
    auto m=std::make_shared<Model>();
    Mock t;
    CHECK(!t.enabled() && !t.completed() && !t.signal() && t.status()==S_FALSE);
    m->initResult=E_NOINTERFACE;
    CHECK(!t.init(m) && t.status()==E_NOINTERFACE && !t.init(m));
    m->initResult=S_OK;
    Mock u;
    CHECK(u.init(m) && u.enabled() && u.signal()==1 && u.signal()==2);
    m->done=3; // a read racing a not yet committed Signal
    CHECK(!u.completed());
    m->done=1;
    m->signalResult=E_FAIL;
    CHECK(!u.signal() && u.status()==E_FAIL && !u.enabled() && !u.signal());
    CHECK(u.completed()==1);
    m->done=2;
    CHECK(u.completed()==2);
    Exchange e;
    const unsigned a=e.begin();
    CHECK(e.sent(a,2));
    m->done=UINT64_MAX;
    CHECK(!u.publish(e) && u.status()==DXGI_ERROR_DEVICE_REMOVED && e.state(a)==State::Sent);
    m->done=2;
    CHECK(!u.completed() && e.ready(a,2));
    m->lost=DXGI_ERROR_DEVICE_HUNG;
    Mock lost;
    CHECK(lost.init(m) && !lost.signal() && lost.status()==DXGI_ERROR_DEVICE_HUNG);
    return true;
}

bool lifetime() {
    auto m=std::make_shared<Model>();
    m->pauseInit=true;
    Mock t;
    bool ok=false;
    std::thread worker([&]{ok=t.init(m);});
    while(!m->initializing)std::this_thread::yield();
    const bool early=t.enabled() || t.completed();
    m->pauseInit=false;
    worker.join();
    CHECK(!early && ok && t.signal()==1);
    m->done=1;
    m->pauseRead=true;
    uint64_t proof=0;
    std::thread display([&]{proof=t.completed();});
    while(!m->reading)std::this_thread::yield();
    t.close();
    m->pauseRead=false;
    display.join();
    CHECK(proof==1 && !t.enabled() && !t.completed() && !t.init(m));
    return true;
}

// Real two-eye writes. A midpoint must not expose a half-pair and
// seeing two completions at once must select the newest payload.
bool copies(ID3D11Device* d,ID3D11DeviceContext* ctx,PairTimeline& fence) {
    Exchange e;
    using Words=std::array<uint32_t,4096>;
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth=UINT(sizeof(Words));
    desc.Usage=D3D11_USAGE_DEFAULT;
    desc.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    ComPtr<ID3D11Buffer> work;
    CHECK(SUCCEEDED(d->CreateBuffer(&desc,nullptr,&work)));
    desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Buffer> read[Exchange::count][2];
    for(auto& slot:read)for(auto& eye:slot)CHECK(SUCCEEDED(d->CreateBuffer(&desc,nullptr,&eye)));
    const auto data=[](unsigned id,unsigned eye) {
        Words src{};
        for(unsigned i=0;i<src.size();++i)src[i]=(id<<18)+(eye<<16)+i;
        return src;
    };
    const auto write=[&](unsigned slot,unsigned id,unsigned eye) {
        const auto src=data(id,eye);
        ctx->UpdateSubresource(work.Get(),0,nullptr,src.data(),0,0);
        ctx->CopyResource(read[slot][eye].Get(),work.Get());
        return fence.signal();
    };
    const auto verify=[&](unsigned slot,unsigned id) {
        for(unsigned eye=0;eye<2;++eye) {
            D3D11_MAPPED_SUBRESOURCE r{};
            CHECK(ctx->Map(read[slot][eye].Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&r)==S_OK);
            const bool equal=std::memcmp(r.pData,data(id,eye).data(),sizeof(Words))==0;
            ctx->Unmap(read[slot][eye].Get(),0);
            CHECK(equal);
        }
        return true;
    };
    const auto publish=[&](uint64_t target) {
        const auto stop=std::chrono::steady_clock::now()+std::chrono::seconds(4);
        do {
            if(fence.publish(e)>=target)return true;
            if(!fence.enabled())return false;
            std::this_thread::yield();
        } while(std::chrono::steady_clock::now()<stop);
        return false;
    };
    int old=-1;
    const unsigned a=e.begin();
    CHECK(a<Exchange::count && write(a,1,0)==1 && write(a,1,1)==2);
    ctx->Flush();
    CHECK(e.sent(a,2));
    const unsigned b=e.begin();
    CHECK(b<Exchange::count && write(b,2,0)==3);
    ctx->Flush();
    bool seen=false;
    std::thread display([&]{seen=publish(3) && e.take(old)==int(a) && old<0;});
    display.join();
    CHECK(seen && e.state(b)==State::Drawing && verify(a,1));
    CHECK(write(b,2,1)==4);
    ctx->Flush();
    CHECK(e.sent(b,4));
    const unsigned c=e.begin();
    CHECK(c<Exchange::count && write(c,3,0)==5 && write(c,3,1)==6);
    ctx->Flush();
    CHECK(e.sent(c,6) && e.begin()<0);
    CHECK(publish(6) && e.take(old)==int(c) && old==int(a));
    CHECK(e.counts().skipped==1 && e.state(a)==State::Resting && verify(c,3));
    CHECK(e.begin()==int(b) && write(b,4,0)==7 && write(b,4,1)==8);
    ctx->Flush();
    CHECK(e.sent(b,8) && !e.readyThrough(6) && !e.ready(b,4));
    CHECK(publish(8) && e.take(old)==int(b) && old==int(c) && verify(b,4));
    CHECK(e.rested(a) && e.rested(c));
    return true;
}
} // namespace

int main(int argc,char** argv) {
    if(!exchange() || !fifo() || !failure() || !lifetime())return 1;
    if(argc==1)return 0;
    if(argc!=2 || std::strcmp(argv[1],"--warp"))return 2;
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> ctx;
    const auto hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
                                     D3D11_SDK_VERSION,&d,nullptr,&ctx);
    if(FAILED(hr))return hr==DXGI_ERROR_UNSUPPORTED?77:1;
    PairTimeline fence;
    if(!fence.init(d.Get(),ctx.Get())) {
        const auto error=fence.status();
        std::fprintf(stderr,"WARP fence initialization 0x%08lx\n",static_cast<unsigned long>(error));
        return (error==E_NOINTERFACE || error==E_NOTIMPL || error==DXGI_ERROR_UNSUPPORTED)?77:1;
    }
    if(!copies(d.Get(),ctx.Get(),fence)) {
        std::fprintf(stderr,"WARP fence status 0x%08lx\n",static_cast<unsigned long>(fence.status()));
        return 1;
    }
    std::puts("WARP completed 8 ordered marks and verified 6 eye buffers, including a reused slot.");
    return 0;
}
