#include "ProMode.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

namespace {
using namespace vr::pro;
void require(bool value,const char* reason) {
    if(!value) {std::fprintf(stderr,"FAILED: %s\n",reason);std::exit(1);}
}
View freePlayer() {
    View v;
    v.platformApproved=v.signedLicensing=v.canActivate=v.canPurchase=true;
    v.access=Access::Free;
    return v;
}
void capabilities() {
    View blank;
    require(!blank.visible() && !blank.enabled(),"Unexpected public menu");
    for(auto a:{Action::None,Action::CheckUpdate,Action::InstallOnExit,Action::Activate,
                Action::Purchase,Action::Dismiss,Action::Details})
        require(!blank.allows(a),"Default capabilities accepted a request");

    for(bool approved:{false,true})for(bool signedKeys:{false,true})for(bool preview:{false,true}) {
        auto v=freePlayer();
        v.platformApproved=approved;v.signedLicensing=signedKeys;v.preview=preview;
        v.reminder=true;
        const bool released=approved && signedKeys && !preview;
        require(v.enabled()==released && v.visible()==(released || preview),"Partial release");
        require(v.allows(Action::Activate)==(released || preview),"File picker gate");
        for(auto a:{Action::Purchase,Action::Dismiss,Action::Details})
            require(v.allows(a)==released,"An offer escaped the release gate");
    }

    auto v=freePlayer();
    require(v.allows(Action::Purchase) && !v.allows(Action::Details),"A hidden reminder opened Settings");
    v.reminder=true;
    for(auto status:{Activation::Checking,Activation::Invalid,Activation::Unsigned,
                     Activation::Unavailable,Activation::ReadError}) {
        v.activation=status;
        require(!v.offer() && !v.allows(Action::Dismiss),"Offer during license recovery");
    }
    v.activation=Activation::Checking;
    require(!v.allows(Action::Activate),"Repeated file picker");
    v.activation=Activation::Invalid;
    require(v.allows(Action::Activate),"Cannot retry a rejected file");
    v.activation=Activation::Idle;
    for(auto access:{Access::Unknown,Access::ProForever,Access::Existing}) {
        v.access=access;
        require(!v.offer() && !v.allows(Action::Details),"Offer to an owner or unknown player");
        if(v.owned())require(!v.allows(Action::Activate),"Owner asked to activate again");
    }
    v=freePlayer();v.canPurchase=false;
    require(!v.offer() && v.allows(Action::Activate),"Offline activation depended on sales");
}
void updates() {
    View v;
    v.canCheck=true;
    require(v.visible() && !v.enabled() && v.allows(Action::CheckUpdate),"Independent updater unavailable");
    v.installed={0,9,51,25};
    v.latest={0,9,51,26};
    v.update=Update::Available;
    require(!v.allows(Action::InstallOnExit),"An offer authorized its own installation");
    v.canInstall=true;
    require(v.allows(Action::InstallOnExit),"Verified newer version was hidden");
    for(auto status:{Update::Checking,Update::Scheduled,Update::Failed,Update::Unverified,Update::Unconfirmed,
                     Update::Current,Update::Manual}) {
        v.update=status;
        require(!v.allows(Action::InstallOnExit),"Unverified, missing or duplicate install");
        if(status==Update::Checking || status==Update::Scheduled || status==Update::Unconfirmed)
            require(!v.allows(Action::CheckUpdate),"An in-progress operation accepted a duplicate");
    }
    v.update=Update::Available;
    for(auto version:{Version{},v.installed,Version{0,9,51,24},Version{0,8,99,0},Version{65536,0,0,0}}) {
        v.latest=version;
        require(!v.allows(Action::InstallOnExit),"Bad update version accepted");
    }
    v.latest={0,10,0,0};
    require(v.allows(Action::InstallOnExit),"Version comparison was not numeric");
    v.installed={};
    require(!v.allows(Action::InstallOnExit),"Unknown installed version");
}
void playTime() {
    auto v=freePlayer();
    constexpr uint64_t tenHours=36000000;
    static_assert(PlayClock::interval==tenHours);
    PlayClock clock;
    uint64_t now=42;
    require(!clock.sample(now,v,true,true),"First frame counted startup");
    for(unsigned i=0;i<35999;++i)
        require(!clock.sample(now+=1000,v,true,true),"An early reminder interrupted play");
    require(!clock.sample(now+=999,v,true,true) && clock.elapsed()==tenHours-1,"Early threshold");
    require(clock.sample(++now,v,true,true) && !clock.elapsed(),"Missed exact ten-hour boundary");
    clock.handle(Action::Dismiss);
    require(!clock.sample(now+=10,v,true,true) && clock.elapsed()==10,"Dismissal failed");

    // Reconstruct after closing GW2. Save only the partial interval.
    clock.restore(tenHours-1000);
    now=100;
    require(!clock.sample(now,v,true,true),"Charged wall time between sessions");
    require(!clock.sample(now+=1000,v,true,false) && clock.elapsed()==tenHours,"Prompt during combat");
    require(!clock.sample(now+=1000,v,false,true),"Prompt while gameplay paused");
    require(clock.sample(now+=1000,v,true,true),"Deferred offer did not reach a quiet frame");
    clock.handle(Action::Details);
    require(!clock.sample(++now,v,true,true),"Details left an overlay behind");

    clock.restore(tenHours);
    require(clock.sample(now,v,true,true),"Lost a pending reminder");
    for(uint64_t ms=1000;ms<PlayClock::timeout;ms+=1000)
        require(clock.sample(now+=1000,v,true,true),"Premature auto-dismiss");
    require(!clock.sample(now+=1000,v,true,true),"Ignored offer remained on screen");
    clock.restore(tenHours);
    require(clock.sample(now,v,true,true),"Interrupted test did not start");
    require(!clock.sample(++now,v,true,false) && !clock.sample(++now,v,true,true),
            "An interrupted offer covered the game again");
}
void pauses() {
    auto v=freePlayer();
    PlayClock clock;
    clock.restore(PlayClock::interval+1);
    require(!clock.elapsed(),"Invalid checkpoint injected a reminder");
    clock.sample(100,v,true,true);
    clock.sample(200,v,false,true);
    clock.sample(800,v,true,true);
    clock.sample(20000,v,true,true);
    clock.sample(100,v,true,true);
    clock.sample(155,v,true,true);
    require(clock.elapsed()==55,"Counted a long gap, backwards clock or an inactive frame");
    v.access=Access::Unknown;
    require(!clock.sample(255,v,true,true) && clock.elapsed()==55,"Counted a pending entitlement");
    for(auto access:{Access::Existing,Access::ProForever}) {
        clock.restore(PlayClock::interval);
        v.access=access;
        require(!clock.sample(355,v,true,true) && !clock.elapsed(),"An owner received a free reminder");
    }
    v=freePlayer();v.preview=true;
    clock.sample(455,v,true,true);
    clock.sample(555,v,true,true);
    require(!clock.elapsed(),"The preview recorded play time");
}
} // namespace

int main() {
    capabilities();updates();playTime();pauses();
    std::puts("PASS: local Pro capabilities, update requests and ten-hour gameplay reminders.");
}
