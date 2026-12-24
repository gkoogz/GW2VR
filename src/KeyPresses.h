#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>

namespace vr {
// Fresh key presses on their way from the thread of the game window to the
// headset thread, only while the keyboard is being looked for. Never written
// to a file or log, and wiped as they are read.
class KeyPresses {
public:
    struct Press {uint16_t scan{};int64_t at{};}; // performance counter
private:
    static constexpr unsigned slots=32;
    Press ring_[slots]{};
    std::atomic<unsigned> in_{},out_{};
    std::atomic<bool> listening_{};
public:
    void listen(bool on) noexcept {
        if(listening_.exchange(on)==on && on)return;
        for(Press p;take(p);) {}
    }
    void message(UINT msg,LPARAM l) noexcept {
        // Bit 30 marks a repeat, bit 24 the keys beside the letter block.
        if((msg!=WM_KEYDOWN && msg!=WM_SYSKEYDOWN) || (l&(LPARAM(1)<<30 | LPARAM(1)<<24)) || !listening_)return;
        INPUT_MESSAGE_SOURCE source{};
        if(GetCurrentInputMessageSource(&source) && source.originId==IMO_INJECTED)return;
        const unsigned in=in_.load(std::memory_order_relaxed);
        if(in-out_.load(std::memory_order_acquire)>=slots)return;
        LARGE_INTEGER now{},rate{};
        QueryPerformanceCounter(&now);QueryPerformanceFrequency(&rate);
        // The message may have waited for a long game frame.
        const DWORD waited=GetTickCount()-DWORD(GetMessageTime());
        ring_[in%slots]={uint16_t((l>>16)&0xff),now.QuadPart-(waited<250?rate.QuadPart*waited/1000:0)};
        in_.store(in+1,std::memory_order_release);
    }
    bool take(Press& p) noexcept {
        const unsigned out=out_.load(std::memory_order_relaxed);
        if(out==in_.load(std::memory_order_acquire))return false;
        p=ring_[out%slots];ring_[out%slots]={};
        out_.store(out+1,std::memory_order_release);
        return true;
    }
};
inline KeyPresses keyPresses;
} // namespace vr
