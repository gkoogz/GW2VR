#pragma once
#include "MumbleUi.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cwchar>

namespace vr {
// The few values we need from the game's public MumbleLink block. The
// identity text also holds the character name. Only the interface size is
// taken out of it, and the text is never kept or logged.
struct GameLink {
    uint32_t tick{},pid{},ui{},map{};
    float scale{}; // GW2 interface size, 0 before the first world

    static GameLink read(const void* mumble) noexcept {
        GameLink g;
        if(!mumble) return g;
        const auto* bytes=static_cast<const unsigned char*>(mumble);
        std::memcpy(&g.tick,bytes+4,4);
        const auto* context=bytes+1108;
        std::memcpy(&g.map,context+28,4);
        std::memcpy(&g.ui,context+48,4);
        std::memcpy(&g.pid,context+80,4);
        if(!g.pid) return g;
        wchar_t text[257]{};
        std::memcpy(text,bytes+592,512);
        if(const auto* at=std::wcsstr(text,L"\"uisz\":")) {
            at+=7;
            while(*at==L' ') ++at;
            // Large is measured. The others follow GW2's own steps.
            constexpr float sizes[]={.90f,1.f,1.11f,1.22f};
            if(*at>=L'0' && *at<=L'3') g.scale=sizes[*at-L'0'];
        }
        return g;
    }
};

enum class Phase : unsigned { Starting, CharacterSelect, Loading, World, Map };

// Where the player is, from public signals only. A world is certain. The
// character screen after a logout is a guess: a cutscene can look the same.
// Whoever uses it must stay harmless in that case.
class GamePhase {
    uint64_t last_{},clock_{},tickAt_{},drawn_{},world_{},empty_{},posts_{};
    uint32_t tick_{};
    bool seen_{},entered_{};
    Phase phase_{Phase::Starting};
    // Rises with time and falls four times as fast, so it only grows while
    // more than 80% of the frames agree.
    static void steady(uint64_t& value,bool on,uint64_t dt) noexcept {
        value=on ? std::min<uint64_t>(value+dt,5000) : value-std::min(value,4*dt);
    }
public:
    static constexpr const char* names[]{"starting","character select","loading","world","map"};
    Phase phase() const noexcept {return phase_;}
    uint64_t tickAge() const noexcept {return clock_-tickAt_;}
    bool playing() const noexcept {return phase_==Phase::World || phase_==Phase::Map;}
    // One call per finished game frame. worldDrawn and uiDrawn say what the
    // game drew since the last one. Without Good Render nobody can tell.
    Phase update(uint64_t now,const GameLink& link,uint32_t self,bool worldDrawn,bool uiDrawn,bool served) noexcept {
        // A long hitch says nothing about the phase. Count game time only.
        const uint64_t dt=last_ && now>last_ ? std::min<uint64_t>(now-last_,100) : 0;
        last_=now;
        clock_+=dt;
        const bool ours=link.pid && link.pid==self;
        if(ours && (!seen_ || link.tick!=tick_)) {
            // The first value may be left over from an earlier world.
            if(seen_) {tickAt_=clock_;entered_=true;}
            seen_=true;
            tick_=link.tick;
        }
        if(ours && entered_ && clock_-tickAt_<=300) {
            drawn_=world_=empty_=posts_=0;
            return phase_=link.ui&MumbleUi::mapOpen ? Phase::Map : Phase::World;
        }
        steady(world_,worldDrawn,dt);
        steady(drawn_,worldDrawn || uiDrawn,dt);
        empty_=worldDrawn ? 0 : empty_+dt;
        posts_+=dt;
        if(!entered_) {
            if(drawn_>=1000 || (!served && posts_>=3000)) phase_=Phase::CharacterSelect;
        } else if(served && world_>=3000) phase_=Phase::CharacterSelect;
        else if(phase_!=Phase::CharacterSelect && empty_>=300) phase_=Phase::Loading;
        else if(phase_==Phase::CharacterSelect && empty_>=1000) phase_=Phase::Loading;
        return phase_;
    }
};
} // namespace vr
