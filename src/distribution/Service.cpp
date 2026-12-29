#include "Service.h"
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <utility>
#include <vector>

namespace vr::dist {
namespace {
namespace fs=std::filesystem;
using Job=service::Task;
using Status=service::Result;
using Access=pro::Access;
using Activation=pro::Activation;
using Update=pro::Update;
constexpr uint64_t checkpointMs=60'000;

bool paymentLink(std::wstring_view url) noexcept {
    constexpr std::wstring_view prefix=L"https://buy.stripe.com/";
    if(url.substr(0,prefix.size())!=prefix)return false;
    url.remove_prefix(prefix.size());
    return url.size()>=8 && url.size()<=128 && std::all_of(url.begin(),url.end(),[](wchar_t c) {
        return (c>=L'a' && c<=L'z') || (c>=L'A' && c<=L'Z') || (c>=L'0' && c<=L'9') ||
               c==L'_' || c==L'-';
    });
}

struct Handle {
    HANDLE h;
    explicit Handle(HANDLE value):h(value){}
    Handle(Handle&& other) noexcept:h(std::exchange(other.h,INVALID_HANDLE_VALUE)) {}
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    ~Handle(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
    explicit operator bool() const {return h!=INVALID_HANDLE_VALUE;}
};
struct KnownPath {
    PWSTR path{};
    ~KnownPath(){CoTaskMemFree(path);}
};
struct Storage {
    fs::path dir;
    std::vector<Handle> folders;
    bool missing{};
    // LocalAppData comes from Windows. Pin the real directory hierarchy
    // before creating anything, and never follow a redirected app folder.
    bool open(bool create) {
        KnownPath known;
        if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,KF_FLAG_DONT_VERIFY,nullptr,&known.path)) ||
           !known.path)return false;
        const fs::path local(known.path);
        if(!local.is_absolute() || local.root_name().native().size()!=2 ||
           GetDriveTypeW(local.root_path().c_str())!=DRIVE_FIXED)return false;
        dir=local.root_path();
        for(const auto& part:local.relative_path()) {
            if(part.empty() || part==L"." || part==L"..")return false;
            dir/=part;
            if(!hold())return false;
        }
        dir/=L"GW2VR";
        if(create && !CreateDirectoryW(dir.c_str(),nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS)return false;
        return hold(!create);
    }
    bool hold(bool allowMissing=false) {
        Handle h(CreateFileW(dir.c_str(),FILE_TRAVERSE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,
                             nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        if(!h) {
            const DWORD error=GetLastError();
            missing=allowMissing && (error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND);
            return false;
        }
        BY_HANDLE_FILE_INFORMATION info{};
        if(!GetFileInformationByHandle(h.h,&info) || !(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) ||
           (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;
        folders.emplace_back(std::move(h));
        return true;
    }
    // A damaged counter contributes no play time. Only an unsigned elapsed
    // millisecond count is stored. It has no bearing on entitlement.
    uint64_t elapsed(bool write=false,uint64_t value=0) const {
        Handle file(CreateFileW((dir/L"PlayTime.bin").c_str(),write?GENERIC_WRITE|FILE_READ_ATTRIBUTES:GENERIC_READ,
             write?0:FILE_SHARE_READ,nullptr,write?OPEN_ALWAYS:OPEN_EXISTING,
             FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_OPEN_NO_RECALL|(write?FILE_FLAG_WRITE_THROUGH:0),nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if(!file || !GetFileInformationByHandle(file.h,&info) || info.nNumberOfLinks!=1 ||
           (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_OFFLINE)) ||
           info.nFileSizeHigh || (info.nFileSizeLow!=sizeof(value) && !(write && !info.nFileSizeLow)))return 0;
        DWORD bytes{};
        if(write) {
            if(value<=pro::PlayClock::interval)WriteFile(file.h,&value,sizeof(value),&bytes,nullptr);
            return 0;
        }
        return ReadFile(file.h,&value,sizeof(value),&bytes,nullptr) && bytes==sizeof(value) &&
               value<=pro::PlayClock::interval?value:0;
    }
};
fs::path gameFolder() {
    std::wstring path(32768,L'\0');
    const auto count=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
    if(!count || count>=path.size())return {};
    path.resize(count);
    const fs::path image(path);
    if(CompareStringOrdinal(image.filename().c_str(),-1,L"Gw2-64.exe",-1,TRUE)!=CSTR_EQUAL)return {};
    return image.parent_path();
}
class Native final:public service::Operations {
    const Release release_;
    const bool commercial_;
    bool free_{};
    Manifest update_;
public:
    Native(Release release,bool commercial):release_(release),commercial_(commercial){}
    Status run(Job job,const std::atomic_bool& stop) noexcept override {
        Status out;
        out.task=job;
        if(stop.load())return out;
        try {
            Storage storage;
            switch(job) {
            case Job::Load:
                if(storage.open(false)) {
                    out.license=loadLicense(release_.issuer,storage.dir);
                    if(commercial_ && out.license==StoreResult::Missing)out.elapsed=storage.elapsed();
                } else if(storage.missing)out.license=StoreResult::Missing;
                free_=out.license==StoreResult::Missing;
                break;
            case Job::Activate:
                out.license=storage.open(true)?pickLicense(release_.issuer,storage.dir,stop):StoreResult::SaveError;
                if(out.license==StoreResult::Verified)free_=false;
                break;
            case Job::Purchase:
                if(commercial_ && free_ && paymentLink(release_.checkout)) {
                    const std::wstring link(release_.checkout);
                    const auto hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
                    if(SUCCEEDED(hr)) {
                        if(!stop.load())out.opened=reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr,L"open",
                                                     link.c_str(),nullptr,nullptr,SW_SHOWNORMAL))>32;
                        CoUninitialize();
                    }
                }
                break;
            case Job::Check:
                out.delivery=checkUpdate(release_.updater,release_.installed,update_,&stop);
                out.latest=update_.version();
                break;
            case Job::Install: {
                const auto game=gameFolder();
                out.delivery=DeliveryResult::StageFailed;
                if(update_.version().newerThan(release_.installed) && !game.empty() && storage.open(true))
                    out.delivery=installOnExit(update_,game,storage.dir,&stop);
                update_={};
                break;
            }
            case Job::None:break;
            }
        } catch(...) {} // Only fixed status values cross the worker boundary.
        return out;
    }
    void saveElapsed(uint64_t ms) noexcept override {
        if(!commercial_ || ms>pro::PlayClock::interval)return;
        try {
            Storage storage;
            if(storage.open(true))storage.elapsed(true,ms);
        } catch(...) {}
    }
};
} // namespace

pro::View Release::initial() const noexcept {
    pro::View view;
    view.installed=installed;
    const bool conflict=!issuer.xy.empty() && issuer.xy==updater.xy;
    view.canActivate=!conflict && !issuer.xy.empty() && issuer.valid();
    view.canCheck=!conflict && installed.valid() && !updater.xy.empty() && updater.valid();
    view.signedLicensing=view.canActivate;
    view.platformApproved=approved;
    // Incomplete or disabled sales configuration leaves the preview usable.
    view.preview=!(approved && view.canActivate && view.canCheck && paymentLink(checkout));
    view.canPurchase=!view.preview;
    return view;
}
void Service::start() noexcept {
    const auto release=buildRelease();
    const auto initial=release.initial();
    std::unique_ptr<service::Operations> ops;
    if(initial.canActivate || initial.canCheck) {
        try {ops=std::make_unique<Native>(release,initial.enabled());}
        catch(...) {}
    }
    begin(initial,std::move(ops));
}
void Service::start(Release release,std::unique_ptr<service::Operations> ops) noexcept {
    begin(release.initial(),std::move(ops));
}
void Service::begin(pro::View initial,std::unique_ptr<service::Operations> ops) noexcept {
    stop();
    state_=initial;
    if(!initial.canActivate && !initial.canCheck)return;
    if(ops) {
        ops_=std::move(ops);
        stopping_=false;
        try {
            worker_=std::thread(&Service::work,this);
            if(initial.canActivate) {
                state_.activation=Activation::Checking;
                submit(Task::Load);
            }
            return;
        } catch(...) {stop();state_=initial;}
    }
    state_.canActivate=state_.canPurchase=state_.canCheck=false;
    if(initial.canActivate)state_.activation=Activation::Unavailable;
}
void Service::stop() noexcept {
    if(worker_.joinable()) {
        {
            std::lock_guard<std::mutex> guard(lock_);
            stopping_=true;
            pending_=Task::None;
            if(tracking_ && clock_.elapsed()!=saved_) {
                saveValue_=clock_.elapsed();
                save_=true;
            }
        }
        wake_.notify_one();
        worker_.join();
    }
    ops_.reset();
    state_={};
    clock_.restore(0);
    tracking_=save_=false;
    saveValue_=saved_=0;
    result_={};
    ready_=false;
}
void Service::work() noexcept {
    for(;;) {
        Task job{};
        bool flush{},done{};
        uint64_t elapsed{};
        {
            std::unique_lock<std::mutex> guard(lock_);
            wake_.wait(guard,[&]{return stopping_.load() || pending_!=Task::None || save_;});
            done=stopping_.load();
            job=std::exchange(pending_,Task::None);
            flush=std::exchange(save_,false);
            elapsed=saveValue_;
        }
        if(flush)ops_->saveElapsed(elapsed);
        if(done)return;
        if(job==Task::None || stopping_.load())continue;
        auto result=ops_->run(job,stopping_);
        result.task=job;
        // Only one foreground request can be outstanding. Its result is
        // consumed before another job can be posted.
        result_=result;
        ready_.store(true,std::memory_order_release);
    }
}
void Service::submit(Task job) {
    state_.working=true;
    {
        std::lock_guard<std::mutex> guard(lock_);
        pending_=job;
    }
    wake_.notify_one();
}
void Service::save() {
    const auto elapsed=clock_.elapsed();
    if(!tracking_ || saved_==elapsed)return;
    {
        std::lock_guard<std::mutex> guard(lock_);
        saveValue_=saved_=elapsed;
        save_=true;
    }
    wake_.notify_one();
}
void Service::collect() {
    if(!ready_.load(std::memory_order_acquire))return;
    const auto result=result_;
    ready_=false;
    state_.working=false;
    switch(result.task) {
    case Task::Load:
        state_.activation=activationStatus(result.license);
        if(result.license==StoreResult::Verified)state_.access=Access::ProForever;
        else if(result.license==StoreResult::Missing)state_.access=Access::Free;
        tracking_=state_.offer();
        clock_.restore(tracking_?result.elapsed:0);
        saved_=clock_.elapsed();
        break;
    case Task::Activate:
        state_.activation=result.license==StoreResult::Cancelled?beforeActivation_:activationStatus(result.license);
        if(result.license==StoreResult::Verified) {
            state_.access=Access::ProForever;
            state_.purchaseFailed=false;
            clock_.restore(0);
            save();
            tracking_=false;
        }
        break;
    case Task::Purchase:
        state_.purchaseFailed=!result.opened;
        break;
    case Task::Check:case Task::Install:
        state_.canInstall=false;
        if(result.task==Task::Check && result.delivery==DeliveryResult::Available &&
           result.latest.newerThan(state_.installed)) {
            state_.latest=result.latest;
            state_.update=Update::Available;
            state_.canInstall=true;
        } else if(result.task==Task::Check && result.delivery==DeliveryResult::Current)
            state_.update=Update::Current;
        else if(result.task==Task::Install && result.delivery==DeliveryResult::Scheduled)
            state_.update=Update::Scheduled;
        else if(result.task==Task::Install && result.delivery==DeliveryResult::Unconfirmed)
            state_.update=Update::Unconfirmed;
        else if(result.delivery==DeliveryResult::Invalid || result.delivery==DeliveryResult::NoAuthority ||
                result.delivery==DeliveryResult::Available)
            state_.update=Update::Unverified;
        else state_.update=Update::Failed;
        break;
    case Task::None:break;
    }
}
pro::View Service::view() const noexcept {return state_;}
bool Service::request(pro::Action action) {
    using Action=pro::Action;
    if(!state_.allows(action) || !worker_.joinable())return false;
    clock_.handle(Action::Dismiss);
    state_.reminder=false;
    switch(action) {
    case Action::Dismiss:case Action::Details:return true;
    case Action::Activate:
        beforeActivation_=state_.activation;
        state_.activation=Activation::Checking;
        submit(Task::Activate);
        break;
    case Action::Purchase:
        state_.purchaseFailed=false;
        submit(Task::Purchase);
        break;
    case Action::CheckUpdate:
        state_.latest={};
        state_.canInstall=false;
        state_.update=Update::Checking;
        submit(Task::Check);
        break;
    case Action::InstallOnExit:
        state_.canInstall=false;
        state_.update=Update::Checking;
        submit(Task::Install);
        break;
    default:return false;
    }
    return true;
}
bool Service::tick(uint64_t now,bool playing,bool quiet) {
    const auto before=state_.windowsAllowed();
    collect();
    if(tracking_) {
        state_.reminder=clock_.sample(now,state_,playing,quiet && !state_.working);
        const auto ms=clock_.elapsed();
        if(ms<saved_ || ms>=saved_+checkpointMs || ms==pro::PlayClock::interval)save();
    }
    return before!=state_.windowsAllowed();
}
} // namespace vr::dist
