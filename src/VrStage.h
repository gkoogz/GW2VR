#pragma once
#include "TravelScreen.h"
#include <algorithm>
#include <cstdint>

namespace vr {
// What True VR shows while the game has no live pair of its own. The
// headset always receives a head-tracked view. A curved pane carries the
// game's map, loading or startup picture. Behind it is either the last
// scene, held still, or a quiet dark room. No graphics state lives here.
class VrStage {
public:
    // Opacity of the pane, and of the room drawn between it and the world.
    struct View {
        float pane{},room{};
        bool covered() const noexcept {return pane>0 || room>0;}
    };
    struct Input {
        GamePanel panel=GamePanel::Ordinary;
        bool color{};  // a complete game image is available
        float open=1;  // progress of the game's own map animation
        bool travel{}; // a loading picture is held until the world is ready
        bool live{};   // the previous headset frame showed a live pair
        bool scene{};  // the last pair can be drawn again at a new pose
        uint64_t now{};
        bool background{}; // the game lost the Windows foreground
        bool minimised{};
        PanelLayers incoming{},stored{}; // verified same-frame passes, not a phase hint
        bool theater{}; // no stereo calibration to wait for in Depth or on the desk
    };
    static constexpr uint64_t fadeMs=220;
    // Changing paintings may black out the client's background for a
    // fraction of a second. A genuine new layer always takes priority.
    static constexpr uint64_t paintGraceMs=425;
    static constexpr uint64_t mapGraceMs=850;
    // A closed map normally resumes within a few captures. If the world
    // does not return, show the game itself instead of a still scene.
    static constexpr uint64_t patienceMs=1500;
    // A game in the background delivers scenes late or not at all, and the
    // notice already says why. Changing to a flat picture would not help.
    static constexpr uint64_t backgroundPatienceMs=5000;
    static constexpr float mapRoom=.62f;

    void reset() noexcept {*this={};}

    View step(const Input& in) noexcept {
        const bool betweenPaintings=in.stored==PanelLayers::Portrait && in.incoming==PanelLayers::None &&
            !in.live && !in.travel && (in.panel==GamePanel::Loading ||
                                      (in.theater && in.panel==GamePanel::Ordinary));
        const bool uncertainMap=in.stored==PanelLayers::Map && in.incoming==PanelLayers::None &&
            in.panel==GamePanel::WorldMap && in.open>=.95f;
        const auto grace=[&](bool gap,uint64_t& start,uint64_t limit) {
            if(!gap) {start=0;return false;}
            if(!start || in.now<start)start=in.now;
            return in.now-start<limit;
        };
        const bool changing=grace(betweenPaintings,paintingSince_,paintGraceMs);
        // A still-open, interactive map must never be stuck on a missing
        // pass (new map renderer, zoom level or UI scale).
        const bool closing=grace(uncertainMap,mapSince_,mapGraceMs);
        // The map closes via frames which already contain a flat picture
        // of the city. Keep the last complete cartography instead of
        // copying those into the sheet. A retained scene can be retired
        // partway through the swoop. Only a live pair authorizes a fade.
        // Once started, don't reverse it on a repeated stereo frame.
        const bool returning=!in.theater && in.stored==PanelLayers::Map && in.incoming==PanelLayers::None &&
            !in.travel &&
            (in.panel==GamePanel::Ordinary || (in.panel==GamePanel::WorldMap && (closing || !uncertainMap)));
        releasedMap_=returning && (releasedMap_ || in.live);
        const bool waiting=!in.live && !in.travel && in.panel==GamePanel::Ordinary && in.scene && !returning;
        if(!waiting)waitingSince_=0;
        else if(!waitingSince_ || in.now<waitingSince_)waitingSince_=in.now;
        // Back in front, the next scene gets the ordinary wait of its own.
        if(waiting && background_ && !in.background)waitingSince_=in.now;
        background_=in.background;
        const bool still=in.background && (in.minimised || !in.color);
        const bool overdue=waiting && !still &&
            in.now-waitingSince_>=(in.background?backgroundPatienceMs:patienceMs);
        const bool ordinary=in.color && in.panel==GamePanel::Ordinary && !in.travel && !in.live &&
                            (!in.scene || overdue);
        takes_=in.color && !changing && !returning && (in.theater || in.panel!=GamePanel::Ordinary || ordinary);

        View goal{};
        if(changing)goal={1,1};
        else if(returning) {
            if(!releasedMap_ || (!in.scene && !in.live))goal={1,uncertainMap?mapRoom:1.f};
        } else if(in.panel==GamePanel::WorldMap && in.color) {
            // GW2 swoops from the character up to the map. Let the pane
            // arrive during the second half, once the map is in place,
            // and leave as soon as the way back begins.
            const float t=std::clamp((in.open-.45f)/.5f,0.f,1.f);
            goal.pane=t*t*(3-2*t);
            goal.room=mapRoom*goal.pane;
        } else if(((in.panel==GamePanel::Loading || in.panel==GamePanel::CharacterSelect) && in.color) ||
                  in.travel) goal={1,1};
        else if(!in.live && !in.scene) goal={1,1};
        else if(overdue) goal={1,mapRoom};

        // One bounded fade. A long gap between headset frames advances
        // by a single ordinary step, never by a visible jump.
        const float step=last_ && in.now>last_ ?
            float(std::min<uint64_t>(in.now-last_,34))/float(fadeMs) : 0.f;
        last_=in.now;
        const auto ease=[step](float& value,float target) {
            value=value<target ? std::min(target,value+step) : std::max(target,value-step);
        };
        ease(pane_,goal.pane);
        ease(room_,goal.room);
        // With nothing to stand in, the room is all there is.
        if(!in.live && !in.scene)room_=1;
        return {pane_,room_};
    }
    // Whether the image of this step belongs on the pane. A departing
    // pane keeps its last picture and never flashes the flat world.
    bool takesImage() const noexcept {return takes_;}
private:
    float pane_{},room_{};
    uint64_t last_{},waitingSince_{},paintingSince_{},mapSince_{};
    bool takes_{},background_{},releasedMap_{};
};
} // namespace vr
