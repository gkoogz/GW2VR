#pragma once
#include "../../src/host/Abi.h"
#include <cmath>
#include <cstring>

// The two simulator panels share the same movement conditions. They use
// Nexus' public Mumble link. Never write identity or absolute position.
namespace trial {
struct Avatar {
    float xyz[3]{};
    uint32_t map{},ui{},tick{},pid{};
    uint8_t mount{};
    bool read(AddonAPI_t* host) noexcept {
        auto* m=host && host->DataLink_Get?static_cast<const std::byte*>(host->DataLink_Get(DL_MUMBLE_LINK)):nullptr;
        if(!m) return false;
        constexpr size_t context=1108;
        std::memcpy(&tick,m+4,4);
        std::memcpy(xyz,m+8,12);
        std::memcpy(&map,m+context+28,4);
        std::memcpy(&ui,m+context+48,4);
        std::memcpy(&pid,m+context+80,4);
        std::memcpy(&mount,m+context+84,1);
        return tick && pid==GetCurrentProcessId() && map==50 &&
            std::isfinite(xyz[0]) && std::isfinite(xyz[1]) && std::isfinite(xyz[2]);
    }
    bool onFoot() const noexcept {
        // Focused, no map, competitive play, chat or combat.
        return !mount && (ui & (1u|8u|16u|32u|64u))==8u;
    }
    float moved(const Avatar& b) const noexcept {
        return std::hypot(xyz[0]-b.xyz[0],xyz[1]-b.xyz[1],xyz[2]-b.xyz[2]);
    }
};

// One attended click per recording. No keyboard hooks, timers or paths.
// The simulated headset supplies a count only. It cannot request an action.
struct WalkGuard {
    uint64_t quietSince{},lastTickAt{},blockedUntil{};
    uint32_t tick{};
    bool used{};
    bool ready(uint64_t now,const Avatar& avatar,bool live,int remaining) noexcept {
        if(remaining==0) used=false;
        if(!live || !avatar.tick || !avatar.onFoot()) {
            quietSince=lastTickAt=0; tick=0; return false;
        }
        if(avatar.tick!=tick) {
            tick=avatar.tick;
            if(!lastTickAt || now-lastTickAt>=200) quietSince=now;
            lastTickAt=now;
        }
        return !used && now>=blockedUntil && quietSince && now-quietSince>=400 && now-lastTickAt<200;
    }
    bool click(AddonAPI_t* host,uint64_t now,const Avatar& avatar,bool live,int remaining,
               EGameBinds bind,int duration) noexcept {
        if(!ready(now,avatar,live,remaining) || !host ||
           (bind!=GB_MoveForward && bind!=GB_MoveBackward && bind!=GB_MoveLeft && bind!=GB_MoveRight) ||
           (duration!=500 && duration!=1200) || remaining<duration*90/1000+20 ||
           !host->GameBinds_IsBound || !host->GameBinds_InvokeAsync || !host->GameBinds_IsBound(bind)) return false;
        used=true;
        blockedUntil=now+duration+1000;
        host->GameBinds_InvokeAsync(bind,duration);
        return true;
    }
};
}
