#pragma once
#include <windows.h>

namespace vr::audit {
// One timer per test producer. No registry or system timer resolution changes.
class PictureTimer {
    HANDLE timer_{};
public:
    PictureTimer()=default;
    PictureTimer(const PictureTimer&)=delete;
    PictureTimer& operator=(const PictureTimer&)=delete;
    ~PictureTimer() {if(timer_)CloseHandle(timer_);}
    void rest(double ms) noexcept {
        if(!(ms>=.0001 && ms<1000))return;
        if(!timer_) timer_=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                                 TIMER_MODIFY_STATE|SYNCHRONIZE);
        LARGE_INTEGER due;due.QuadPart=-LONGLONG(ms*10000);
        if(timer_ && SetWaitableTimer(timer_,&due,0,nullptr,nullptr,FALSE)) WaitForSingleObject(timer_,DWORD(ms)+2);
        else Sleep(DWORD(ms));
    }
};
} // namespace vr::audit
