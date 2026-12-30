#pragma once
#include "AutoStart.h"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

namespace vr {
enum class RuntimeKind : unsigned { None, SteamVR, Oculus, VirtualDesktop, Other };

// Watches for a headset on its own thread, by looking for the program that
// the headset software runs only while a headset is attached. It never calls
// OpenXR: on SteamVR that takes about two seconds, can start SteamVR, and
// registers the game as a VR program every time.
class HeadsetWatch {
public:
    using Running=std::function<bool(const wchar_t*)>;
    using Scan=std::function<HeadsetSign()>;
    HeadsetWatch()=default;
    explicit HeadsetWatch(Scan scan):scan_(std::move(scan)) {}
    ~HeadsetWatch() {stop();}
    void want(bool on);   // starts the thread on first use, idle when off
    void stop() noexcept;
    HeadsetSign sign() const noexcept {return sign_;}

    static RuntimeKind classify(const std::wstring& manifest);
    static std::wstring activeRuntime(); // manifest path, empty if none
    static HeadsetSign judge(RuntimeKind,const Running&);
private:
    void run();
    Scan scan_;
    std::thread worker_;
    std::mutex lock_;
    std::condition_variable wake_;
    bool wanted_{},quit_{};
    uint64_t revision_{};
    std::atomic<HeadsetSign> sign_{HeadsetSign::Checking};
};
} // namespace vr
