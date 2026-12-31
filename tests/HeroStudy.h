#pragma once
#if !defined(GW2VR_TEST_HERO_STUDY) || !defined(GW2VR_STANDALONE) || defined(GW2VR_SIM) || defined(GW2VR_RIG)
#error "Hero study is for a dedicated standalone test DLL only"
#endif
#include "HeroTrace.h"
#include "CaptureStorage.h"
#include <atomic>
#include <cstdio>

// Never linked into a player, simulator or installer. One request for
// one launch. No background workers and no GPU references in this owner.
namespace vr::hero {
class Study {
    static constexpr U limit=32, interval=1250;
    static constexpr auto request=GW2VR_AUDIT_DIR "hero.once";
    static constexpr auto output=GW2VR_AUDIT_DIR "hero.grh";
    DWORD owner_{};
    std::atomic<DWORD> collecting_{};
    ID3D11DeviceContext* expected_{}; // compare only, never dereference
    bool checked_{},owned_{},done_{};
    uint64_t baseline_{},last_{};
    U taken_{},slow_{};
    FILE* file_{};
    Frame frame_{};
    bool block(const void* bytes,size_t n) noexcept {
        return !n || (audit::storage::reserve(n) && std::fwrite(bytes,1,n,file_)==n);
    }
    bool save() noexcept {
        const auto& h=frame_.h;
        return block(&h,sizeof(h)) &&
               block(frame_.surfaces,sizeof(Frame::Surface)*h.surfaces) &&
               block(frame_.runs,sizeof(Frame::Run)*h.runs) && !std::fflush(file_);
    }
    bool begin() noexcept {
        checked_=true;
        WIN32_FILE_ATTRIBUTE_DATA a{};
        if(!GetFileAttributesExA(request,GetFileExInfoStandard,&a) ||
           (a.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) ||
           a.nFileSizeHigh || a.nFileSizeLow || !GW2VR_CAPTURE_ROOT[0])return false;
        if(audit::storage::begin(GW2VR_CAPTURE_ROOT,GW2VR_AUDIT_DIR))return false;
        owned_=true;
        if(fopen_s(&file_,output,"wbx") || !file_)return false;
        owner_=GetCurrentThreadId();
        return true;
    }
public:
    static constexpr uint64_t maxOutput=uint64_t(Frame::ceiling)*limit;
    static_assert(maxOutput==45'091'584,"Revisit the preflight bound before increasing capture size");
    void close() noexcept {
        collecting_=0;expected_=nullptr;done_=true;
        if(file_){std::fclose(file_);file_=nullptr;}
        if(owned_){audit::storage::release();owned_=false;}
    }
    void draw(ID3D11DeviceContext* c,U kind,U count) noexcept {
        const auto owner=collecting_.load(std::memory_order_relaxed);
        if(owner && owner==GetCurrentThreadId() && c && c==expected_)
            frame_.draw(c,kind,count);
    }
    void marker(ID3D11DeviceContext* c,U stage,bool map) noexcept {
        const auto owner=collecting_.load(std::memory_order_relaxed);
        if(!owner || owner!=GetCurrentThreadId())return;
        if(!c || expected_!=c){frame_.h.flags|=Frame::MultiContext;return;}
        frame_.boundary(c,stage,map);
    }
    void post(IDXGISwapChain* swap,bool available,bool world,bool xr,uint64_t now) noexcept {
        if(done_)return;
        if(!checked_ && !begin()){close();return;}
        if(GetCurrentThreadId()!=owner_ || xr || !swap){close();return;}
        if(collecting_.exchange(0)){
            expected_=nullptr;
            if(!available || !world)frame_.h.flags|=Frame::Interrupted;
            frame_.finish(U(now-last_));
            if(frame_.h.flags&Frame::Slow)++slow_;
            if(!save() || taken_>=limit || slow_>=2 ||
               (frame_.h.flags&(Frame::Overflow|Frame::Map|Frame::MultiContext|Frame::Interrupted))){
                close();return;
            }
        }
        if(!available || !world || (taken_ && now<last_+interval))return;
        Ptr<ID3D11Device> device;Ptr<ID3D11DeviceContext> context;
        if(FAILED(swap->GetDevice(IID_PPV_ARGS(&device))) || !device){close();return;}
        device->GetImmediateContext(&context);
        if(!context){close();return;}
        if(!taken_)baseline_=now;
        last_=now;
        frame_.reset(++taken_,U(now-baseline_));
        expected_=context.Get();
        collecting_=owner_;
    }
};
inline Study study;
} // namespace vr::hero
