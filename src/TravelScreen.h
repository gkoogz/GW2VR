#pragma once
#include <cstdint>

namespace vr {
// Label the color packet on the game thread. A later sample of gameplay
// state can be one frame ahead of the actual image on the XR worker.
enum class GamePanel : uint8_t { Ordinary, Loading, WorldMap };

// The compositor already owns the last released mono image. Keep submitting
// that image while consuming and preparing the arriving world normally.
// No frame, texture or game target is retained here.
struct TravelScreen {
    static constexpr uint64_t maxHoldMs=20000;
    static constexpr uint64_t qualifyMs=120;
    static constexpr uint64_t materialGraceMs=500;
    uint64_t first{},arrival{},sequence{},candidate{},firstPair{};
    unsigned width{},height{};
    bool confirmed{};

    void reset() noexcept {*this={};}

    // Called after drawing the loading image successfully. Ignore repeated
    // XR submissions of one game packet when qualifying consecutive images.
    void presented(unsigned w,unsigned h,uint64_t serial,uint64_t now) noexcept {
        if(!w || !h || !serial) {reset();return;}
        if(!sequence || arrival || now<first) {
            reset();
            first=now;
        } else if(serial!=sequence) confirmed=true;
        sequence=serial;
        width=w;
        height=h;
    }

    bool hold(bool selected,bool ready,bool haveColor,GamePanel source,uint64_t now,
              bool materialsReady=true) noexcept {
        if(!selected || (haveColor && source==GamePanel::WorldMap)) {
            reset();
            return false;
        }
        if(!sequence) return false;
        if(!ready) candidate=0;
        if(haveColor && source==GamePanel::Loading) return false;
        if(now<first || (!confirmed && now-first<qualifyMs && haveColor)) {
            reset();
            return false;
        }
        // A temporary gap in the bridge is not the start of calibration.
        if(haveColor && !arrival) arrival=now;
        if(arrival && (now<arrival || now-arrival>=maxHoldMs)) {
            reset();
            return false;
        }
        // Cold shaders can make one complete pair obsolete by the time it
        // reaches submission. Require a second consecutive ready frame.
        // Reuse of the same scene at a fresh head pose is fine.
        if(ready) {
            // The first usable scene can predate the game's extra lighting
            // pass. Wait briefly for it when requested, without making any
            // optional material a condition for entering the world.
            if(!firstPair) firstPair=now;
            if(!materialsReady && now>=firstPair && now-firstPair<materialGraceMs) {
                candidate=0;
                return true;
            }
            if(candidate && now>=candidate && now-candidate<=125) {
                reset();
                return false;
            }
            candidate=now;
        }
        return true;
    }
};
}
