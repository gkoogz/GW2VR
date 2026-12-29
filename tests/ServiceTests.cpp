// Fake operations exclusively. No user files, browser, game, picker or network.
#include "distribution/Service.h"
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <cstdio>

namespace vr::dist {
// This target does not link the host's build configuration.
Release buildRelease() noexcept {return {};}
}
namespace {
using namespace vr::dist;
using namespace vr::pro;
using Job=service::Task;
using License=StoreResult;
using Delivery=DeliveryResult;
constexpr Version current{0,9,51,26};
constexpr std::wstring_view example=L"https://buy.stripe.com/" L"Test_Only-123";
void require(bool ok,const char* reason) {if(!ok)throw reason;}
std::string freshPin() {
    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_KEY_HANDLE key{};
    require(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_ECDSA_P256_ALGORITHM,nullptr,0)>=0 &&
            BCryptGenerateKeyPair(algorithm,&key,256,0)>=0 && BCryptFinalizeKeyPair(key,0)>=0,"Test key");
    std::array<UCHAR,sizeof(BCRYPT_ECCKEY_BLOB)+64> blob{};
    ULONG count{};
    require(BCryptExportKey(key,nullptr,BCRYPT_ECCPUBLIC_BLOB,blob.data(),ULONG(blob.size()),&count,0)>=0 &&
            count==blob.size(),"Test pin");
    BCryptDestroyKey(key);
    BCryptCloseAlgorithmProvider(algorithm,0);
    constexpr char digits[]="0123456789abcdef";
    std::string pin;
    for(size_t i=sizeof(BCRYPT_ECCKEY_BLOB);i<blob.size();++i) {
        pin+=digits[blob[i]>>4];
        pin+=digits[blob[i]&15];
    }
    return pin;
}
struct Calls {
    DWORD producer=GetCurrentThreadId();
    std::atomic_bool wrongThread{},cancelled{},opened{};
    std::atomic<Job> hold{Job::None};
    std::atomic<License> stored{License::Missing},picked{License::Cancelled};
    std::atomic<Delivery> checked{Delivery::Available},installed{Delivery::Scheduled};
    std::atomic_uint latest{27},saves{},total{};
    std::atomic_uint64_t elapsed{},lastSaved{UINT64_MAX};
    std::array<std::atomic_uint,6> counts{};
    Calls(){for(auto& n:counts)n=0;}
    unsigned count(Job job) const {return counts[size_t(job)].load();}
};
struct Fake final:service::Operations {
    Calls& calls;
    DWORD worker{};
    explicit Fake(Calls& c):calls(c){}
    void checkThread() {
        if(!worker)worker=GetCurrentThreadId();
        if(worker==calls.producer || worker!=GetCurrentThreadId())calls.wrongThread=true;
    }
    service::Result run(Job job,const std::atomic_bool& stop) noexcept override {
        checkThread();
        ++calls.counts[size_t(job)];
        ++calls.total;
        const auto deadline=GetTickCount64()+5000;
        while(calls.hold.load()==job && !stop.load() && GetTickCount64()<deadline)Sleep(1);
        if(stop.load())calls.cancelled=true;
        service::Result result;
        result.task=job;
        result.elapsed=calls.elapsed.load();
        result.opened=calls.opened.load();
        result.license=job==Job::Load?calls.stored.load():calls.picked.load();
        result.delivery=job==Job::Check?calls.checked.load():calls.installed.load();
        result.latest={0,9,51,calls.latest.load()};
        return result;
    }
    void saveElapsed(uint64_t ms) noexcept override {
        checkThread();
        calls.lastSaved=ms;
        ++calls.saves;
    }
};
template<class F> void await(F ready) {
    const auto deadline=GetTickCount64()+3000;
    while(!ready()) {
        require(GetTickCount64()<deadline,"Worker deadline");
        Sleep(1);
    }
}
bool complete(Service& service) {
    unsigned changes{};
    await([&]{
        if(service.tick(0,false,false))++changes;
        return !service.view().working;
    });
    require(changes<=1,"Duplicate access transition");
    return changes!=0;
}
void configuration(Release release) {
    const auto initial=release.initial();
    require(initial.enabled() && initial.canActivate && initial.canCheck && initial.canPurchase &&
            !initial.windowsAllowed() && !initial.canInstall,"Approved release");
    for(const auto* bad:{L"",L"http://buy.stripe.com/Test_Only-123",L"https://buy.stripe.com.evil.invalid/Test_Only-123",
        L"https://buy.stripe.com@other.invalid/abcdefgh",L"https://buy.stripe.com/1234567",
        L"https://buy.stripe.com/12345678?x",L"https://buy.stripe.com/abcdefgh#x",
        L"https://buy.stripe.com/12345678/",L"https://buy.stripe.com/1234\u00e95678",
        L"https://buy.stripe.com/12345678\n",L"https://buy.stripe.com/1234567%38"}) {
        release.checkout=bad;
        const auto v=release.initial();
        require(v.preview && !v.enabled() && v.windowsAllowed() && !v.canPurchase,"Reject checkout");
    }
    for(const auto n:{8u,128u,129u}) {
        const auto link=L"https://buy.stripe.com/"+std::wstring(n,L'a');
        release.checkout=link;
        require(release.initial().enabled()==(n<=128),"Checkout length");
    }
    release.checkout=example;
    const auto other=release.updater;
    release.updater=release.issuer;
    auto v=release.initial();
    require(v.preview && !v.canActivate && !v.canCheck && !v.canPurchase,"Reused signing key");
    release.updater={};
    v=release.initial();
    require(v.preview && v.canActivate && !v.canCheck && !v.canPurchase,"Missing update authority");
    release.updater=other;
    release.issuer={"invalid"};
    v=release.initial();
    require(v.preview && !v.canActivate && v.canCheck && !v.canPurchase,"Bad issuer");
    release.installed={};
    require(!release.initial().canCheck,"Unknown installed version");
}
void preview(Release release) {
    Calls calls;
    Service service;
    service.start();
    require(service.view().preview && service.view().windowsAllowed() && !service.view().working &&
            !service.request(Action::CheckUpdate) && !service.request(Action::Activate),"Default release disabled");
    service.start({},std::make_unique<Fake>(calls));
    for(uint64_t ms=0;ms<=PlayClock::interval;ms+=1000)service.tick(ms,true,true);
    service.stop();
    require(!calls.total && !calls.saves,"No pins must cause no activity");
    release.approved=false;
    calls.elapsed=PlayClock::interval;
    service.start(release,std::make_unique<Fake>(calls));
    require(service.view().working && !service.request(Action::Activate) && !complete(service),"Preview startup");
    require(calls.total==1 && calls.count(Job::Load)==1 && service.view().canActivate &&
            !service.request(Action::Purchase),"No automatic online actions");
    for(uint64_t ms=0;ms<=PlayClock::interval+1000;ms+=1000) {
        require(!service.tick(ms,true,true) && service.view().windowsAllowed() &&
                !service.view().reminder,"Unrestricted preview");
    }
    calls.picked=License::Verified;
    require(service.request(Action::Activate) && !complete(service) && service.view().owned(),"Preview activation");
    service.stop();
    require(!calls.saves && calls.total==2 && !calls.wrongThread,"Preview worker isolation");
}
void activation(Release release) {
    Calls calls;
    Service service;
    calls.stored=License::Verified;
    service.start(release,std::make_unique<Fake>(calls));
    require(complete(service) && service.view().access==Access::ProForever && service.view().windowsAllowed() &&
            !service.request(Action::Purchase) && !service.request(Action::Activate),"Local verified access");
    require(!service.tick(1,true,true),"Effective preferences change once");
    calls.stored=License::ReadError;
    service.start(release,std::make_unique<Fake>(calls));
    require(!complete(service) && service.view().access==Access::Unknown &&
            service.view().activation==Activation::ReadError && !service.request(Action::Purchase) &&
            !service.view().windowsAllowed(),"Unreadable key never prompts for a second purchase");
    calls.stored=License::Missing;
    calls.elapsed=12345;
    service.start(release,std::make_unique<Fake>(calls));
    require(!complete(service) && service.view().offer() && !service.view().windowsAllowed(),"Free access");
    require(service.request(Action::Purchase) && !service.request(Action::Purchase) && !complete(service) &&
            service.view().purchaseFailed,"Checkout failure and duplicate suppression");
    calls.opened=true;
    require(service.request(Action::Purchase) && !complete(service) && !service.view().purchaseFailed &&
            !service.view().windowsAllowed() && calls.count(Job::Purchase)==2,"A browser launch grants no access");
    for(auto result:{License::Cancelled,License::Unsigned,License::Invalid,License::SaveError}) {
        calls.picked=result;
        require(service.request(Action::Activate) && !complete(service) &&
                service.view().activation==activationStatus(result) && !service.view().windowsAllowed(),
                "Failed activation grants no access");
    }
    calls.picked=License::Verified;
    require(service.request(Action::Activate) && complete(service) && service.view().windowsAllowed() &&
            !service.view().offer() && !service.request(Action::Purchase),"Verified purchase");
    service.stop();
    require(calls.lastSaved==0 && !calls.wrongThread,"Clear free play counter on activation");
}
void updates(Release release) {
    Calls calls;
    Service service;
    release.issuer={};
    service.start(release,std::make_unique<Fake>(calls));
    require(service.view().canCheck && !service.view().working && !service.request(Action::InstallOnExit) &&
            !calls.total,"Update checks require an explicit request");
    const auto check=[&](Delivery result,Update expected) {
        calls.checked=result;
        require(service.request(Action::CheckUpdate) && !service.request(Action::InstallOnExit) &&
                !service.request(Action::CheckUpdate) && !complete(service) && service.view().update==expected,
                "Update state");
    };
    calls.latest=25;
    check(Delivery::Available,Update::Unverified);
    require(!service.request(Action::InstallOnExit),"No downgrade");
    check(Delivery::Current,Update::Current);
    check(Delivery::DownloadFailed,Update::Failed);
    check(Delivery::Invalid,Update::Unverified);
    calls.latest=27;
    check(Delivery::Available,Update::Available);
    calls.installed=Delivery::Unconfirmed;
    require(service.request(Action::InstallOnExit) && !complete(service) && service.view().update==Update::Unconfirmed &&
            !service.request(Action::InstallOnExit) && !service.request(Action::CheckUpdate),
            "An unacknowledged launch needs a manual check");
    service.stop();
    service.start(release,std::make_unique<Fake>(calls));
    check(Delivery::Available,Update::Available);
    calls.installed=Delivery::Scheduled;
    require(service.request(Action::InstallOnExit) && !complete(service) &&
            service.view().update==Update::Scheduled && !service.request(Action::InstallOnExit) &&
            !service.request(Action::CheckUpdate),"Exactly one scheduled install");
    service.stop();
    require(!calls.count(Job::Load) && !calls.saves && !calls.wrongThread,"Update-only preview");
}
void reminders(Release release) {
    Calls calls;
    Service service;
    calls.elapsed=PlayClock::interval-2000;
    service.start(release,std::make_unique<Fake>(calls));
    complete(service);
    service.tick(100,true,true);
    service.tick(1100,true,true);
    service.tick(3600,true,true);
    require(!service.view().reminder,"Ignore stalled frames");
    service.tick(4600,true,false);
    require(!service.view().reminder,"Do not interrupt combat");
    await([&]{return calls.lastSaved==PlayClock::interval;});
    service.tick(5600,true,true);
    require(service.view().reminder && service.request(Action::Dismiss) && !service.view().reminder &&
            !service.request(Action::Details),"Dismiss a reminder");
    await([&]{return calls.lastSaved==0;});
    service.tick(6600,true,true);
    service.stop();
    require(calls.lastSaved==1000,"Save on orderly shutdown");
    calls.elapsed=PlayClock::interval;
    service.start(release,std::make_unique<Fake>(calls));
    complete(service);
    service.tick(100,true,true);
    require(service.view().reminder && service.request(Action::Details) && !service.view().reminder &&
            !calls.count(Job::Purchase),"Reminder details never launch checkout");
    service.stop();
    calls.elapsed=PlayClock::interval+1;
    service.start(release,std::make_unique<Fake>(calls));
    complete(service);
    for(uint64_t ms=0;ms<=60000;ms+=1000)service.tick(ms,true,true);
    require(!service.view().reminder,"Reject a corrupt counter");
    await([&]{return calls.lastSaved==60000;});
    service.stop();
    require(!calls.wrongThread,"Persistence stays off the producer");
}
void shutdown(Release release) {
    Calls calls;
    Service service;
    calls.hold=Job::Activate;
    service.start(release,std::make_unique<Fake>(calls));
    complete(service);
    require(service.request(Action::Activate),"Start cancellable operation");
    await([&]{return calls.count(Job::Activate)!=0;});
    require(service.view().working && !service.request(Action::Purchase) &&
            !service.tick(500,true,true),"Responsive foreground while working");
    const auto before=GetTickCount64();
    service.stop();
    require(calls.cancelled && GetTickCount64()-before<2000 && !service.view().working,
            "Stop joined the cancelling worker");
    service.stop();
    struct Redirect final:delivery::Source {
        std::atomic_bool stop{};
        unsigned requests{};
        bool get(const std::wstring&,const std::wstring&,delivery::Response& response) override {
            ++requests;
            response.status=302;
            response.location=L"https://release-assets.githubusercontent.com/fixture";
            stop=true;
            return true;
        }
    } source;
    Manifest manifest;
    require(delivery::check(source,release.updater,current,manifest,&source.stop)==Delivery::DownloadFailed &&
            source.requests==1,"Do not follow a redirect after stop");
    require(delivery::check(source,release.updater,current,manifest,&source.stop)==Delivery::DownloadFailed &&
            source.requests==1,"Do not start a stopped request");
}
}

int main() {
    try {
        const auto signer=freshPin(),updater=freshPin();
        const Release release{current,{signer},{updater},example,true};
        configuration(release);
        preview(release);
        activation(release);
        updates(release);
        reminders(release);
        shutdown(release);
        std::puts("PASS: offline distribution service.");
        return 0;
    } catch(const char* reason) {std::fprintf(stderr,"FAILED: %s\n",reason);}
      catch(...) {std::fputs("FAILED: unexpected service test error.\n",stderr);}
    return 1;
}
