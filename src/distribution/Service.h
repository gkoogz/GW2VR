#pragma once
#include "Delivery.h"
#include "LicenseStore.h"
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace vr::dist {
// The views refer to immutable build constants. The menu sees neither
// secrets nor file names. One joined worker owns user interaction and I/O.
struct Release {
    pro::Version installed;
    Authority issuer,updater;
    std::wstring_view checkout;
    bool approved{};
    pro::View initial() const noexcept;
};
Release buildRelease() noexcept;

namespace service {
enum class Task {None, Load, Activate, Purchase, Check, Install};
struct Result {
    Task task{};
    StoreResult license{StoreResult::ReadError};
    DeliveryResult delivery{DeliveryResult::Invalid};
    pro::Version latest{};
    bool opened{};
    uint64_t elapsed{};
};
class Operations {
public:
    virtual ~Operations()=default;
    virtual Result run(Task,const std::atomic_bool&) noexcept=0;
    virtual void saveElapsed(uint64_t) noexcept=0;
};
} // namespace service

// One producer, the add-on's UI thread. Session and OpenXR workers receive
// a copy of the effective preferences only. No job runs on their behalf.
class Service final {
    using Task=service::Task;
    pro::View state_;
    pro::PlayClock clock_;
    uint64_t saved_{};
    std::unique_ptr<service::Operations> ops_;
    std::thread worker_;
    std::mutex lock_;
    std::condition_variable wake_;
    std::atomic_bool stopping_{},ready_{};
    Task pending_=Task::None;
    bool tracking_{},save_{};
    pro::Activation beforeActivation_{};
    uint64_t saveValue_{};
    service::Result result_{};

    void begin(pro::View,std::unique_ptr<service::Operations>) noexcept;
    void work() noexcept;
    void submit(Task);
    void save();
    void collect();
public:
    Service()=default;
    Service(const Service&)=delete;
    Service& operator=(const Service&)=delete;
    ~Service(){stop();}
    void start() noexcept;
    void start(Release,std::unique_ptr<service::Operations>) noexcept;
    void stop() noexcept;
    pro::View view() const noexcept;
    bool request(pro::Action);
    // True only on a change to effective desktop-window access.
    bool tick(uint64_t now,bool playing,bool quiet);
};
} // namespace vr::dist
