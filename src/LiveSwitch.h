#pragma once
#include <atomic>
#include <cstring>

namespace vr {
// A speed change that a test rig can turn off and on again while the game
// runs, so that before and after are measured in the same minute, in the
// same crowd, on the same card. A switch starts on unless its
// line says false; the released add-on never calls set(), so that is what ships,
// and there a switch costs one relaxed load. Test builds start the same way.
//
// The rig's control file command "flag <name> 0|1" is one call:
//     vr::LiveSwitch::set(name,value!=0)   // false: no switch of that name
// and LiveSwitch::each() lists the names and states for its status file.
//
// A switch may only choose between two routes that both stay tested, and
// the choice must be read where one pass or one pair begins.
class LiveSwitch {
    std::atomic<bool> on_;
    const char* name_;
    LiveSwitch* next_{};
    static inline std::atomic<LiveSwitch*> first_{};
public:
    // starts: what the released add-on uses, which never calls set().
    explicit LiveSwitch(const char* name,bool starts=true) noexcept : on_{starts}, name_(name) {
        next_=first_.load();
        while(!first_.compare_exchange_weak(next_,this)) {}
    }
    LiveSwitch(const LiveSwitch&)=delete;
    LiveSwitch& operator=(const LiveSwitch&)=delete;
    bool on() const noexcept {return on_.load(std::memory_order_relaxed);}
    static bool set(const char* name,bool on) noexcept {
        if(!name) return false;
        for(auto* s=first_.load();s;s=s->next_) if(!std::strcmp(s->name_,name)) {
            s->on_.store(on,std::memory_order_relaxed);
            return true;
        }
        return false;
    }
    template<class F> static void each(F&& f) {
        for(auto* s=first_.load();s;s=s->next_) f(s->name_,s->on());
    }
};
namespace switches {
// Commit 0d0931a: the left eye goes to the GPU while the right is recorded.
inline LiveSwitch earlyFlush{"early-flush"};
// The log line "Card": when each pair of eyes started and ended on the card.
// Three queries per pair, never waited for. Off: none, and no line.
inline LiveSwitch cardTime{"card-time"};
// Commit fda7c03: display-encoded materials drawn through a second view of
// the eye picture. Off: a scratch target and a copy of the whole eye per pass.
inline LiveSwitch plainView{"plain-view"};
// Commit 8c57bc9: a world of full size drawn into the add-on's own picture.
// Off: the last pass copies the headset picture and writes it back.
inline LiveSwitch ownPicture{"own-picture"};
// Commit d5adeff: shiny parts (armour, metal, mounts) keep the game's own
// material. Off: one texture and the add-on's plain light, as before.
inline LiveSwitch ownMaterial{"own-material"};
// With "Faster world updates" (two capture lanes): on, a new scene starts no
// sooner than two game frames after the last, as before. Off, it may start
// in the very next game frame when the other lane is free.
inline LiveSwitch captureSpacing{"capture-spacing"};
// With kept scenery: a surface that is missing although its place lies inside
// the game's picture may stand behind something, and the game left it out for
// that. On: it stays, and its triangles are dropped where the game's depth
// shows something farther, so that nobody misses what was taken away.
// Off: it counts as destroyed, as before.
inline LiveSwitch hiddenScenery{"hidden-scenery"};
// A ring painted on the ground is carried to the eyes apart from the
// particles over it. Off: the ring shares the fate of those particles, as
// before the marks were caught. For telling in the game what the marks add.
inline LiveSwitch groundMarks{"ground-marks"};
// See-through effects whose own picture the add-on can draw again are taken
// out of the game's picture and drawn for each eye. Off: none is drawn again,
// every effect stays as the game painted it, laid at its own distance. For
// telling in the game whether an effect is lost by being drawn again.
inline LiveSwitch nativeEffects{"native-effects"};
// "Smooth character motion": a character glides from one pose to the next
// for as long as the game takes between them, up to 260 ms, so that he keeps
// moving when the game shows only four to ten poses a second. Off: every way
// is played in at most 100 ms and he stands until the next pose, as before.
inline LiveSwitch longGlide{"long-glide"};
// A sheet that blends over the picture and writes depth, drawn among the
// see-through effects and left alone by the solid route, is left to nobody,
// as it always was. Off ("flag leave-blended-writers 0", rig only): it is
// taken as a see-through surface and drawn again. The rule rests unused
// because the game showed no gain from it (Chaos Storm, 24 December 23:25:
// the sheet was taken and drawn again, the eyes looked the same).
inline LiveSwitch leaveBlendedWriters{"leave-blended-writers"};
// A draw that writes depth is never a ground mark, as it always was. Off
// ("flag leave-writing-marks 0", rig only): a blended one that reads the
// scene depth is carried like a mark, by the colour the game itself painted
// with it, and neither the solid nor the see-through route takes it. A
// second way to bring the bold rim of a combo field to the eyes; unproven.
inline LiveSwitch leaveWritingMarks{"leave-writing-marks"};
// A pose whose draws are of the last camera report, or of a tick between it
// and this one, is seated by where he stood then: his feet are set back by
// the rest of his own way, also upward. Off: by the feet of this report, as
// before, which lets him hop for that one pose while he jumps or falls.
inline LiveSwitch feetWithDraws{"feet-with-draws"};
// The draws of a scene can be of a moment between the last two reports of the
// game's camera. A wall behind the player, a quick turn or a game frame of more
// than 85 ms makes that way long, and the measured camera was refused: the whole
// scene stood up to a metre beside its place for one picture. On: a camera on
// the way between the two reports is taken however long the way is, and the last
// report is remembered through a slow frame. Off: ways up to 60 cm, as before.
inline LiveSwitch longWay{"long-way"};
// A skill key goes out in the tick it was pressed, aimed with a predicted
// camera. Off: as with "Settle the camera before a skill" ticked, the key
// waits for the frame in which our camera drag has ended and is aimed anew
// at the same ground from the camera the game then really has.
inline LiveSwitch castAtOnce{"cast-at-once"};
// A skill aimed at a body goes to the ground under it (GroundDrop). 0: where
// the game's own line behind the body meets the terrain, as before.
inline LiveSwitch castToFeet{"cast-to-feet"};
// The game reads where a ground skill goes about 300 ms after the key. Keep
// the aimed ground under its cursor until then. 0: the cursor moves on.
inline LiveSwitch castKeepsPoint{"cast-keeps-point"};
#ifdef GW2VR_RIG
// 0: the VR pointer stays for 6 s where a skill was cast. It also pulls the
// game cursor along, so never while landings are measured.
inline LiveSwitch freePointer{"free-pointer"};
#endif
// The game tells his position about 25 times a second, in steps of 0.40 m at ten
// metres a second. If one such report came in a picture of less than 18 ms it was
// taken for a leap (allowed were 4 cm and 2 cm for every ms, 60 cm at most), so
// the faster the game draws, the more often. The last report was forgotten, the
// camera the draws agree on was refused, and the whole world stood 17 to 23 cm
// further along his way. On: a way that his speed
// and the time since the last report explain keeps that report, for the world.
// Flown in build 020, 25 December, 10 m/s: 21 of 49 and 11 of 47 new worlds off
// by up to 20 cm without it, 0 of 47 and 0 of 46 with it (largest 1.7 cm).
inline LiveSwitch doubleReport{"double-report"};
// Where the camera of a world is set back to that of its draws, the report of his
// feet is set back by the same way. Off: only the camera is, and the few parts of
// him that the world draws stand up to 17 cm behind his body at a run.
inline LiveSwitch worldFeet{"world-feet"};
// The same for his poses, which ask for themselves. Apart, to see what each does.
inline LiveSwitch doubleReportPoses{"double-report-poses",false};
// A supervised trial for the handover's stationary cursor case when
// returning from a different window. Defaults to the existing behavior.
inline LiveSwitch wakePointer{"wake-pointer",false};
} // namespace switches
} // namespace vr
