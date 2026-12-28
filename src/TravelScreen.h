#pragma once
#include <cstdint>

namespace vr {
// Label the color packet on the game thread. A later sample of gameplay
// state can be one frame ahead of the actual image on the XR worker.
enum class GamePanel : uint8_t { Ordinary, Loading, WorldMap, CharacterSelect };

// Each row of the private panel atlas is one complete image from this
// Present. Stacking whole pictures keeps pixels available behind every
// lifted label, even while a map is being dragged.
enum class PanelLayers : uint8_t { None=0, Loading=1, Map=2, Portrait=5, StereoPortrait=6 };
// Stereo uses the same five physical surfaces. Rows 3 and 5 are the
// respective eyes and row 4 is the original neutral image before controls.
constexpr bool portraitLayers(PanelLayers layers) noexcept {
    return layers==PanelLayers::Portrait || layers==PanelLayers::StereoPortrait;
}
constexpr GamePanel panelFor(PanelLayers layers,GamePanel fallback) noexcept {
    switch(layers) {
    case PanelLayers::Loading: return GamePanel::Loading;
    case PanelLayers::Map: return GamePanel::WorldMap;
    case PanelLayers::StereoPortrait:
    case PanelLayers::Portrait: return GamePanel::CharacterSelect;
    default:return fallback;
    }
}
constexpr bool validLayers(PanelLayers layers,GamePanel kind,unsigned w,unsigned h) noexcept {
    return layers!=PanelLayers::None && panelFor(layers,GamePanel::Ordinary)==kind && kind!=GamePanel::Ordinary &&
           w && h && w<=16384 && h<=16384/unsigned(layers) &&
           uint64_t(w)*h*unsigned(layers)<=48u*1024*1024;
}

// The compositor already owns the last released mono image. Keep submitting
// that image while consuming and preparing the arriving world normally.
// No frame, texture or game target is retained here.
struct TravelScreen {
    static constexpr uint64_t maxHoldMs=20000;
    static constexpr uint64_t qualifyMs=120;
    static constexpr uint64_t materialGraceMs=500;
    uint64_t first{},arrival{},sequence{},candidate{},firstPair{};
    unsigned width{},height{};
    bool confirmed{},artwork{};

    void reset() noexcept {*this={};}

    // Called after drawing the loading image successfully. Ignore repeated
    // XR submissions of one game packet when qualifying consecutive images.
    void presented(unsigned w,unsigned h,uint64_t serial,uint64_t now,bool painting=false) noexcept {
        if(!w || !h || !serial) {reset();return;}
        if(!sequence || arrival || now<first) {
            reset();
            first=now;
        } else if(serial!=sequence) confirmed=true;
        if(painting) confirmed=artwork=true;
        sequence=serial;
        width=w;
        height=h;
    }

    // A missing gameplay flag during arrival is not evidence that the new
    // picture is still a loading screen. In particular the first fully lit
    // desktop world can have that flag. Keep the last *painted* frame until
    // a new one, an actual menu or a usable native pair supersedes it.
    GamePanel classify(GamePanel source,PanelLayers layers) const noexcept {
        if(artwork && layers==PanelLayers::None &&
           (source==GamePanel::Loading || source==GamePanel::WorldMap))return GamePanel::Ordinary;
        return source;
    }

    bool hold(bool selected,bool ready,bool haveColor,GamePanel source,uint64_t now,
              bool materialsReady=true) noexcept {
        if(!selected || (haveColor && (source==GamePanel::WorldMap || source==GamePanel::CharacterSelect))) {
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
        // A heuristic cover can be wrong. Let it time out. A verified
        // loading painting is safe to retain through arbitrarily slow
        // calibration, including a pause while the headset is asleep.
        if(arrival && (now<arrival || (!artwork && now-arrival>=maxHoldMs))) {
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
            if(candidate && now>=candidate && now-candidate<=(artwork?500u:125u)) {
                reset();
                return false;
            }
            candidate=now;
        }
        return true;
    }
};
}
