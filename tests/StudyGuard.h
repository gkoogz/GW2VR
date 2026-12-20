#pragma once
// Enabled only on GW2VRStudy, an optional developer target. Observing a
// current recorder signal is necessary, never sufficient to arm a run.
#include <windows.h>
#include <chrono>
#include <thread>
namespace vr::audit {
struct StudyGuard {
    static bool recent(ULONGLONG stamp,ULONGLONG now) noexcept {
        return stamp>0 && now>=stamp && now-stamp<=1750;
    }
    static bool live() noexcept {
        auto h=OpenFileMappingW(FILE_MAP_READ,FALSE,L"Local\\GW2VR-Study-Pulse-1");
        if(!h) return false;
        auto p=MapViewOfFile(h,FILE_MAP_READ,0,0,sizeof(ULONGLONG));
        ULONGLONG stamp=0;
        if(p) {
            stamp=*static_cast<const volatile ULONGLONG*>(p);
            UnmapViewOfFile(p);
        }
        CloseHandle(h);
        return recent(stamp,GetTickCount64());
    }
    static void pace() {
        // Cap both client and simulated XR independently, including
        // startup, failure, and the idle period after the capture.
        using Clock=std::chrono::steady_clock;
        static thread_local Clock::time_point last{};
        const auto due=last+std::chrono::milliseconds(100);
        if(Clock::now()<due) std::this_thread::sleep_until(due);
        last=Clock::now();
    }
};
} // namespace vr::audit
