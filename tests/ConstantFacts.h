#pragma once
#ifdef GW2VR_TEST_CB_FACTS
#include <d3d11_1.h>
#include <wrl/client.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace vr {
// Cumulative timings for PS constant capture only. Control and trial both
// read all live bindings and copy all accepted bytes before the game draw.
struct ConstantFactStats {
    using Count=std::atomic<unsigned long long>;
    struct Arm {Count draws{},good{},ns{};};
    Arm control,pilot;
    Count contexts{},devices{},descriptors{},hits{},checked{},wrong{};
    std::atomic<unsigned> mode{};
    void arm(bool enabled,bool split=false,bool verify=false) noexcept {
        mode.store(enabled || split || verify ? 1u+2u*split+4u*verify : 0u,std::memory_order_relaxed);
    }
    void header(FILE* f) const {
        std::fputs(" cfControlN cfControlGood cfControlNs cfPilotN cfPilotGood cfPilotNs"
                   " cfContexts cfDevices cfDescriptors cfHits cfChecked cfWrong",f);
    }
    void record(FILE* f) const {
        for(const Count* p:{&control.draws,&control.good,&control.ns,&pilot.draws,&pilot.good,&pilot.ns,
                            &contexts,&devices,&descriptors,&hits,&checked,&wrong})
            std::fprintf(f," %llu",p->load(std::memory_order_relaxed));
    }
};
inline ConstantFactStats cbFacts;

class ConstantFacts {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    friend struct ConstantFactsFixture;
    struct Cell {
        Ptr<ID3D11Buffer> pin;
        D3D11_BUFFER_DESC desc{};
    } cell_[4];
    // Borrow only the owners DrawBatch just queried from this same context.
    // No new context or device references, even while the page is mapped.
    struct Owners {
        ConstantFacts& facts;
        Owners* previous;
        ID3D11DeviceContext* context;
        const Ptr<ID3D11DeviceContext1>& newer;
        const Ptr<ID3D11Device>& device;
        Owners(ConstantFacts& f,ID3D11DeviceContext* c,Ptr<ID3D11DeviceContext1>& n,
               Ptr<ID3D11Device>& d) noexcept
            :facts(f),previous(f.current_),context(c),newer(n),device(d) {f.current_=this;}
        Owners(const Owners&)=delete;
        Owners& operator=(const Owners&)=delete;
        ~Owners() {facts.current_=previous;}
    };
    Owners* current_{};
    static bool choose() noexcept {
        static thread_local unsigned x=0xb7d1235fu;
        x^=x<<13;x^=x>>17;x^=x<<5;
        return (x&1)!=0;
    }
    template<class Inputs> struct Borrowed {
        Inputs& base;
        Owners& owners;
        bool verify;
        unsigned devices{},descriptors{},hits{},checked{},wrong{};
        const auto& context(UINT) const noexcept {return owners.newer;}
        const auto& device() noexcept {++devices;return owners.device;}
        decltype(auto) buffer(ID3D11DeviceContext1* c,UINT i,UINT mask,UINT& first,UINT& count) {
            // Never cache a slot's COM binding, offset, length or contents.
            return base.buffer(c,i,mask,first,count);
        }
    };
public:
    // Inputs are non-const lvalues so temporary COM wrappers cannot escape.
    Owners borrow(ID3D11DeviceContext* ctx,Ptr<ID3D11DeviceContext1>& newer,
                  Ptr<ID3D11Device>& device) noexcept {
        return Owners(*this,ctx,newer,device);
    }
    void reset() noexcept {
        for(auto& e:cell_)e.pin.Reset();
    }
    template<class Inputs>
    static void describe(Inputs&,ID3D11Buffer* buffer,UINT,UINT,UINT,D3D11_BUFFER_DESC& d) {
        buffer->GetDesc(&d);
    }
    template<class Inputs>
    static void describe(Borrowed<Inputs>& b,ID3D11Buffer* buffer,UINT i,UINT first,UINT count,
                         D3D11_BUFFER_DESC& d) {
        ++b.descriptors;
        auto& e=b.owners.facts.cell_[i];
        const bool hit=e.pin.Get()==buffer;
        if(hit)++b.hits;
        if(hit && !b.verify) {d=e.desc;return;}
        buffer->GetDesc(&d);
        if(b.verify) {
            Ptr<ID3D11Buffer> live;
            UINT start{},length{};
            b.owners.newer->PSGetConstantBuffers1(i,1,&live,&start,&length);
            ++b.checked;
            if(live.Get()!=buffer || start!=first || length!=count ||
               (hit && std::memcmp(&e.desc,&d,sizeof d)))++b.wrong;
        }
        // A D3D buffer's description is immutable even when its data is
        // dynamic. Pin at most one valid 64 KiB binding per PS slot.
        if(!hit && d.ByteWidth && d.ByteWidth<=65536 && !d.MiscFlags &&
           d.BindFlags==D3D11_BIND_CONSTANT_BUFFER) {
            e.pin=buffer;e.desc=d;
        }
    }

    template<class Inputs,class Copy>
    bool run(ID3D11DeviceContext* ctx,Inputs& inputs,Copy&& copy) {
        const auto mode=cbFacts.mode.load(std::memory_order_relaxed);
        if(!mode || !current_ || !ctx || current_->context!=ctx ||
           current_->newer.Get()!=ctx || !current_->device)return copy(inputs);
        const bool test=!(mode&2u) || choose();
        Borrowed<Inputs> borrowed{inputs,*current_,(mode&4u)!=0};
        auto& arm=test?cbFacts.pilot:cbFacts.control;
        using Clock=std::chrono::steady_clock;
        const auto start=Clock::now();
        if(test && borrowed.verify) {
            Ptr<ID3D11Device> device;
            Ptr<ID3D11DeviceContext1> newer;
            ctx->GetDevice(&device);
            ++borrowed.checked;
            if(FAILED(ctx->QueryInterface(IID_PPV_ARGS(&newer))) ||
               newer!=current_->newer || device!=current_->device)++borrowed.wrong;
        }
        // Owner mismatch takes the normal path. Verification always takes
        // the real descriptor, including if the cached one is inconsistent.
        const bool use=test && !borrowed.wrong;
        const bool ok=use?copy(borrowed):copy(inputs);
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
        auto add=[](ConstantFactStats::Count& c,unsigned long long n) {
            if(n)c.fetch_add(n,std::memory_order_relaxed);
        };
        add(arm.draws,1);add(arm.good,ok);add(arm.ns,ns);
        add(cbFacts.contexts,use);add(cbFacts.devices,borrowed.devices);
        add(cbFacts.descriptors,borrowed.descriptors);add(cbFacts.hits,borrowed.hits);
        add(cbFacts.checked,borrowed.checked);add(cbFacts.wrong,borrowed.wrong);
        if(borrowed.wrong) {reset();cbFacts.arm(false);}
        return ok;
    }
};
} // namespace vr
#endif
