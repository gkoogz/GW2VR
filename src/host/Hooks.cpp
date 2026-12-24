#include "Hooks.h"
#include "Log.h"
#include <MinHook.h>
#include <cstring>
#include <mutex>
#include <new>
namespace gw2vr::hooks {
namespace {
// Another add-on may hook a function after us. The bytes it saved are then our
// jump, and its own way to the original leads through our relay. Writing the
// old bytes back would wipe its hook, and freeing the relay would send it into
// the void later. So every hook keeps its MinHook slot, and a jump that is
// covered by somebody else stays where it is, with the relay leading straight
// on to the original.
struct Hook {
    void* target{};
    void* detour{};
    void* original{};  // MinHook's trampoline
    void** relay{};    // where the relay jumps to
    BYTE before[5]{};  // the target without our jump
    BYTE jump[7]{};    // what MinHook wrote
    BYTE* place{};     // and where: at the target, or five bytes above it
    size_t size{};
    bool created{},on{};
    bool covered{};    // somebody was seen on top of ours, and still leads here
    Hook* next{};
};
std::mutex lock;
Hook* first{}; // never freed. The process may end at any moment
enum class Bytes { Gone,Before,Ours,Foreign };

bool read(const void* from,void* to,size_t n) noexcept {
    SIZE_T got{}; // fails instead of crashing when the module has left
    return ReadProcessMemory(GetCurrentProcess(),from,to,n,&got) && got==n;
}
Bytes look(const Hook& h) noexcept {
    BYTE now[7];
    if(!read(h.target,now,sizeof h.before)) return Bytes::Gone;
    if(!std::memcmp(now,h.before,sizeof h.before)) return Bytes::Before;
    return h.size && read(h.place,now,h.size) && !std::memcmp(now,h.jump,h.size)?Bytes::Ours:Bytes::Foreign;
}
bool isJump(const void* target) noexcept {
    // Many functions of Windows are FF 25 themselves, with a distance.
    constexpr BYTE absolute[6]{0xFF,0x25};
    BYTE b[6];
    return read(target,b,sizeof b) && (b[0]==0xE9 || b[0]==0xEB || !std::memcmp(b,absolute,sizeof b));
}
Hook* find(void* target) noexcept {
    for(auto* h=first;h;h=h->next) if(h->target==target) return h;
    return nullptr;
}
// The relay is FF 25 00000000 and the address, after the trampoline in the same
// writable slot. A slot is one cache line, so other threads see either address.
void** findRelay(void* slot,void* detour) noexcept {
    BYTE wanted[14]{0xFF,0x25};
    std::memcpy(wanted+6,&detour,sizeof detour);
    auto* at=static_cast<BYTE*>(slot);
    for(int i=0;i<=64-int(sizeof wanted);++i) if(!std::memcmp(at+i,wanted,sizeof wanted)) return reinterpret_cast<void**>(at+i+6);
    return nullptr;
}
// A hook that was beneath ours has left and taken our jump with it. MinHook
// still holds the bytes of that hook and would write them back on any change,
// so the bare function stays as it is.
int dropped() noexcept {
    log::line(2,/*warning, see Abi.h*/ "Another add-on removed its hook and ours with it. GW2VR does without its own hook there.");
    return MH_ERROR_UNSUPPORTED_FUNCTION;
}
void lead(Hook& h,void* to) noexcept { InterlockedExchangePointer(h.relay,to); }
int off(Hook& h) noexcept {
    if(!h.on) return MH_ERROR_DISABLED;
    const auto now=look(h);
    if(now==Bytes::Foreign) h.covered=true;
    else if(const auto r=MH_DisableHook(h.target);r!=MH_OK && r!=MH_ERROR_DISABLED) return r;
    h.on=false;
    lead(h,h.original);
    return MH_OK;
}
}
// There is no matching uninitialize. It would write back bytes that another
// program may have patched after us, and take that hook down as well.
int init() noexcept {
    const auto r=MH_Initialize();
    return r==MH_ERROR_ALREADY_INITIALIZED?MH_OK:r;
}
int __stdcall create(void* target,void* detour,void** original) noexcept {
    std::lock_guard guard(lock);
    auto* h=find(target);
    if(h && h->created) return MH_ERROR_ALREADY_CREATED;
    if(h && h->covered && look(*h)==Bytes::Foreign && !isJump(target)) return dropped();
    if(h && !h->covered) {
        // The function changed while ours was out. Start afresh on top of what
        // is there. Only a hook that may lead to our old relay is left alone,
        // because a fresh start would give that relay away. A hook that is
        // new and never knew ours looks the same, and is left alone too.
        const auto now=look(*h);
        if(now==Bytes::Gone || now==Bytes::Foreign) {
            if(h->size && isJump(target)) {
                log::line(2,/*warning, see Abi.h*/ "Another add-on hooked a function while GW2VR was out of it. GW2VR leaves it alone and does without its own hook there.");
                return MH_ERROR_UNSUPPORTED_FUNCTION;
            }
            MH_RemoveHook(target);
            h->target=nullptr;
            h=nullptr;
        }
    }
    if(!h) {
        for(h=first;h && h->target;h=h->next) {}
        if(!h) {
            h=new(std::nothrow) Hook;
            if(!h) return MH_ERROR_MEMORY_ALLOC;
            h->next=first;
            first=h;
        }
        void* way{};
        if(const auto r=MH_CreateHook(target,detour,&way);r!=MH_OK) return r;
        auto** relay=findRelay(way,detour);
        if(!relay) { MH_RemoveHook(target); return MH_ERROR_UNSUPPORTED_FUNCTION; }
        auto* next=h->next;
        *h={};
        h->next=next;
        h->target=target;
        h->original=way;
        h->relay=relay;
        std::memcpy(h->before,target,sizeof h->before);
    }
    h->detour=detour;
    h->created=true;
    if(original) *original=h->original;
    return MH_OK;
}
int __stdcall enable(void* target) noexcept {
    std::lock_guard guard(lock);
    auto* h=target?find(target):nullptr;
    if(!h || !h->created) return MH_ERROR_NOT_CREATED;
    if(h->on) return MH_ERROR_ENABLED;
    const auto now=look(*h);
    if(now==Bytes::Gone) return MH_ERROR_MEMORY_PROTECT;
    if(now==Bytes::Foreign) {
        // Either that hook leads to ours, or ours would wipe it.
        if(!h->covered) return MH_ERROR_UNSUPPORTED_FUNCTION;
        if(!isJump(target)) return dropped();
        lead(*h,h->detour);
        h->on=true;
        return MH_OK;
    }
    lead(*h,h->detour);
    auto r=MH_EnableHook(target);
    if(r==MH_ERROR_ENABLED && now==Bytes::Before) { // taken out by somebody else
        MH_DisableHook(target);
        r=MH_EnableHook(target);
    }
    if(r!=MH_OK && r!=MH_ERROR_ENABLED) { lead(*h,h->original); return r; }
    // MinHook jumps from five bytes above when the target is too short.
    h->place=static_cast<BYTE*>(target);
    h->size=5;
    if(*h->place==0xEB) { h->place-=5; h->size=7; }
    std::memcpy(h->jump,h->place,h->size);
    h->on=true;
    return MH_OK;
}
int __stdcall disable(void* target) noexcept {
    std::lock_guard guard(lock);
    auto* h=target?find(target):nullptr;
    return h && h->created?off(*h):MH_ERROR_NOT_CREATED;
}
int __stdcall remove(void* target) noexcept {
    std::lock_guard guard(lock);
    auto* h=target?find(target):nullptr;
    if(!h || !h->created) return MH_ERROR_NOT_CREATED;
    if(h->on) if(const auto r=off(*h);r!=MH_OK) return r;
    h->created=false;
    return MH_OK;
}
}
