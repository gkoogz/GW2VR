#pragma once
// In-game eye recorder only. Neither the real OpenXR runtime nor the
// fast, isolated unit-test runtime uses this clock or the arming file.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <string>
#include <thread>
#ifdef GW2VR_BOUNDED_STUDY
#include "StudyGuard.h"
#endif

namespace vr::audit {
struct Run {
    using Clock=std::chrono::steady_clock;
#ifdef GW2VR_MOTION_AUDIT
    static constexpr unsigned hz=90;
    static constexpr unsigned extent=3036;
#elif defined(GW2VR_FRAME_AUDIT)
    static constexpr unsigned hz=80;
    static constexpr unsigned extent=2480;
#elif defined(GW2VR_BOUNDED_STUDY)
    static constexpr unsigned hz=10;
#else
    static constexpr unsigned hz=30;
#endif
    static constexpr auto interval=std::chrono::nanoseconds((1'000'000'000LL+hz-1)/hz);
#ifdef GW2VR_MOTION_AUDIT
    static constexpr auto maximum=std::chrono::seconds(55);
#elif defined(GW2VR_BOUNDED_STUDY)
    static constexpr auto maximum=std::chrono::seconds(32);
#else
    static constexpr auto maximum=std::chrono::seconds(105);
#endif
    Clock::time_point deadline{},next{};
    bool done{};
    void begin(Clock::time_point now) noexcept {
        deadline=now+maximum;
        next=now;
        done=false;
    }
    bool finished(Clock::time_point now) const noexcept {return done || now>=deadline;}
    void wait() {
        // A late wake-up or a slow GPU never earns catch-up frames.
        std::this_thread::sleep_until(next);
        next=Clock::now()+interval;
    }
};

// A stale DLL or an unexpected restart must never start a second run.
// The arm file contains one decimal UTC timestamp in seconds. Claim it
// before subscribing to any game callbacks. Leave a receipt for diagnosis.
inline bool claim(const std::filesystem::path& dir,std::time_t now) noexcept {
    try {
        const auto path=dir/"run.once";
        FILE* fp=nullptr;
        if(_wfopen_s(&fp,path.c_str(),L"rb") || !fp) return false;
        char bytes[32]{};
        const auto n=std::fread(bytes,1,sizeof bytes,fp);
        const bool valid=std::feof(fp) && !std::ferror(fp);
        std::fclose(fp);
        if(!valid || !n || n>=sizeof bytes) return false;
        size_t i=0;
        std::int64_t stamp=0;
        for(;i<n && bytes[i]>='0' && bytes[i]<='9';++i) {
            if(i>=12) return false;
            stamp=10*stamp+bytes[i]-'0';
        }
        if(!i || !stamp || now<stamp || now-stamp>180) return false;
        for(;i<n;++i) if(bytes[i]!='\r' && bytes[i]!='\n') return false;
        const auto receipt=dir/("run-"+std::to_string(stamp)+".claimed");
        if(std::filesystem::exists(receipt)) return false;
        std::filesystem::rename(path,receipt);
        return true;
    } catch(...) {return false;}
}

// The lab may inspect several locations in one game process. A completed
// take cannot start another one. Each subsequent folder must be armed
// individually after the preceding receipt, with its own fresh request.
// The caller also requires a stopped, joined session and in-world gameplay.
inline bool claimNext(const std::filesystem::path& root,unsigned next,std::time_t now) noexcept {
    namespace fs=std::filesystem;
    try {
        if(next<2 || next>16 || !fs::exists(root/"route") || !fs::exists(root/"motion-check") ||
           fs::exists(root/"stop")) return false;
        auto folder=[&](unsigned index) {
            return root/"series"/((index<10?"0":"")+std::to_string(index));
        };
        const auto prior=folder(next-1),current=folder(next);
        return fs::is_regular_file(prior/"complete") && fs::is_regular_file(current/"ready") &&
               !fs::exists(current/"started") && !fs::exists(current/"complete") &&
               claim(current,now);
    } catch(...) {return false;}
}
} // namespace vr::audit
