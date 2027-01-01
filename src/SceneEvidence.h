#pragma once
#include <algorithm>
#include "SceneryBudget.h"
#include <array>
#include <cmath>
#include <cstdint>
namespace vr::scenery {
// Only aggregate counts and maximum corrections leave the capture worker.
// All positional evidence and short-lived object IDs stay in memory.
struct PlayerEvidence {
    // Per pair only. Aggregate evidence below deliberately drops the timestamp.
    uint64_t presented{};
    unsigned pairs{},nearby{},fresh{},joined{},parts{},streamed{},animated{},retained{};
    unsigned changed{},reversed{},mixed{},unequal{},oldest{};
    struct Repair {
        unsigned moved{},tagged{};
    } repair[2]{};
    void add(const PlayerEvidence& e) noexcept {
        pairs+=e.pairs;nearby+=e.nearby;fresh+=e.fresh;joined+=e.joined;
        parts+=e.parts;streamed+=e.streamed;animated+=e.animated;retained+=e.retained;
        changed+=e.changed;reversed+=e.reversed;mixed+=e.mixed;unequal+=e.unequal;
        oldest=std::max(oldest,e.oldest);
        for(unsigned i=0;i<2;++i) {
            repair[i].moved+=e.repair[i].moved;
            repair[i].tagged+=e.repair[i].tagged;
        }
    }
};
struct TravelEvidence {
    unsigned moving{},measured{},aligned{},translated{},rejected{},freshOnOlderScene{},continued{};
    unsigned segment{},previous{},withheld{},recovered{},opaque{},earlyFence{},rescued{},bridged{},lastChance{};
    unsigned compact{},ownSpan{},afterRead{},boundaryPose{},earlyPose{},livePose{},clockTie{};
    void add(const TravelEvidence& e) noexcept {
        moving+=e.moving;measured+=e.measured;aligned+=e.aligned;
        translated+=e.translated;rejected+=e.rejected;
        freshOnOlderScene+=e.freshOnOlderScene;continued+=e.continued;
        opaque+=e.opaque;earlyFence+=e.earlyFence;rescued+=e.rescued;bridged+=e.bridged;
        lastChance+=e.lastChance;
        compact+=e.compact;ownSpan+=e.ownSpan;afterRead+=e.afterRead;
        boundaryPose+=e.boundaryPose;earlyPose+=e.earlyPose;livePose+=e.livePose;clockTie+=e.clockTie;
        segment+=e.segment;previous+=e.previous;withheld+=e.withheld;recovered+=e.recovered;
    }
};
struct Registration {
    unsigned examined{},matrices{},absolute{},relative{},inliers{},corrected{};
    // Calibrated direct votes verified this scene's unchanged camera.
    // Unlike travel.aligned, this includes a player standing still.
    unsigned aligned{};
    float displacement{},degrees{};
    // How far the camera's pivot in the draws is from the reported player.
    // The two reports can be a tick apart while he runs. Only measured,
    // unless `behind`: the draws are of the last camera report or of a tick
    // between it and this one, and the pivot is his own way back to there.
    float pivot[3]{};
    unsigned behind{};
    // How far the pivot of the camera moved with the correction, its arm unchanged.
    float slip[3]{};
    TravelEvidence travel;
    // The draws agree on a view that the reported camera cannot explain, and
    // how many of those scenes were not shown.
    unsigned conflict{},withheld{};
    // The first check that failed when the draws disagreed with the report.
    // 1 not near it, 2 tilted, 3 no measured step, 4 off the step, 5 arm.
    static constexpr unsigned refusals=6;
    unsigned refusal{};
#ifdef GW2VR_RIG
    // What the draws themselves say against the camera that was used:
    // measured at all, degrees and metres apart, turn from the report,
    // arm, scale of the draws and the scale it is compared with.
    float check[8]{};
#endif
};
// One outcome per attempted vertex texture binding. A successful copy
// for a depth-fit probe is not yet a submitted mesh.
struct PositionEvidence {
    unsigned missing{},sampler{},view{},resource{},format{},allocation{},accepted{};
    unsigned generated{},probed{},shared{},sharedKiB{};
    void add(const PositionEvidence& p) noexcept {
        missing+=p.missing;sampler+=p.sampler;view+=p.view;resource+=p.resource;
        format+=p.format;allocation+=p.allocation;accepted+=p.accepted;
        generated+=p.generated;probed+=p.probed;
        shared+=p.shared;sharedKiB+=p.sharedKiB;
    }
};
// Per-capture staging and per-presentation eye counts are separate.
// A display may issue the same imported scene more than once.
struct InputEvidence {
    unsigned layouts{},ordinary{},unbound{},varying{},placed{},split{};
    unsigned vertexReads{},vertexStaged{},vertexReady{},positionBudget{},kiB{};
    unsigned vertexWait{},pixelWait{},depthWait{},pageWait{},textureWait{};
    PositionEvidence position;
    struct Eye {
        unsigned placed{},mapped{},split{};
        // Whole draw rejections before submission. The GPU may also
        // reject triangles, which would require a pipeline query to count.
        unsigned history{},bounded{},outside{};
        uint64_t historyIndices{},outsideIndices{};
        // What one eye asks of the driver, and the time spent recording it.
        unsigned draws{},direct{},geometry{},retained{},late{};
        // Whole eye pictures copied because the headset picture has a fixed
        // type (see PlainView.h). Solid and late pass, not the water pass.
        unsigned copies{},saved{};
        uint64_t indices{};
        float record{},peak{};
        template<class Work> void issue(const Work& now,const Work& before,bool after) noexcept {
            const unsigned n=now.draws-before.draws;
            const float ms=float(now.cpuMs-before.cpuMs);
            draws+=n;direct+=now.direct-before.direct;geometry+=now.geometry-before.geometry;
            retained+=now.merged-before.merged;indices+=now.indices-before.indices;
            copies+=now.eyeCopies-before.eyeCopies;saved+=now.eyeCopiesSaved-before.eyeCopiesSaved;
            if(after) late+=n;
            record+=ms;peak=record;
        }
    } eye[2]{};
    void add(const InputEvidence& e) noexcept {
        layouts+=e.layouts;ordinary+=e.ordinary;unbound+=e.unbound;varying+=e.varying;placed+=e.placed;
        split+=e.split;
        vertexReads+=e.vertexReads;vertexStaged+=e.vertexStaged;vertexReady+=e.vertexReady;
        positionBudget+=e.positionBudget;kiB+=e.kiB;
        position.add(e.position);
        vertexWait+=e.vertexWait;pixelWait+=e.pixelWait;
        depthWait+=e.depthWait;pageWait+=e.pageWait;textureWait+=e.textureWait;
        for(unsigned i=0;i<2;++i) {
            eye[i].placed+=e.eye[i].placed;
            eye[i].mapped+=e.eye[i].mapped;
            eye[i].split+=e.eye[i].split;
            eye[i].history+=e.eye[i].history;
            eye[i].bounded+=e.eye[i].bounded;
            eye[i].outside+=e.eye[i].outside;
            eye[i].historyIndices+=e.eye[i].historyIndices;
            eye[i].outsideIndices+=e.eye[i].outsideIndices;
            eye[i].draws+=e.eye[i].draws;eye[i].direct+=e.eye[i].direct;eye[i].geometry+=e.eye[i].geometry;
            eye[i].retained+=e.eye[i].retained;eye[i].late+=e.eye[i].late;eye[i].indices+=e.eye[i].indices;
            eye[i].copies+=e.eye[i].copies;eye[i].saved+=e.eye[i].saved;
            eye[i].record+=e.eye[i].record;eye[i].peak=std::max(eye[i].peak,e.eye[i].peak);
        }
    }
};
// The player's draws in one eye. Split is the largest distance between
// a part and the place all of them should share. Anything but zero is
// a weapon or a piece of clothing next to the body.
struct PlayerSpread {
    unsigned parts{},bound{},riding{};
    float split{};
    void add(bool posed,bool rides,float miss) noexcept {
        ++parts;bound+=posed;riding+=rides;split=std::max(split,miss);
    }
    void add(const PlayerSpread& s) noexcept {
        parts+=s.parts;bound+=s.bound;riding+=s.riding;split=std::max(split,s.split);
    }
};
// How the worker sorted the draws around the player in one scene.
struct PartsEvidence {
    unsigned close{},members{},fresh{},unplaced{};
    void add(const PartsEvidence& p) noexcept {
        close+=p.close;members+=p.members;fresh+=p.fresh;unplaced+=p.unplaced;
    }
};
// Which moment of the player each pair showed, on the clock of the game's
// draws. Even motion has a speed of one and little deviation.
struct ShownEvidence {
    static constexpr unsigned buckets=40,width=8;
    unsigned pairs{},smooth{},steps{},repeated{};
    float age{},newest{};       // of what is shown and of the pose behind it
    float speed{},speed2{};
    std::array<uint16_t,buckets> ages{};
    void note(double shownMs,double newestMs,bool smoothed) noexcept {
        ++pairs;smooth+=smoothed;age+=float(shownMs);newest+=float(newestMs);
        ++ages[std::min(buckets-1,unsigned(std::max(0.,shownMs))/width)];
    }
    void step(double content,double wall) noexcept {
        const float v=float(content/wall);
        ++steps;repeated+=std::abs(v)<1.e-4f;speed+=v;speed2+=v*v;
    }
    void add(const ShownEvidence& s) noexcept {
        pairs+=s.pairs;smooth+=s.smooth;steps+=s.steps;repeated+=s.repeated;
        age+=s.age;newest+=s.newest;speed+=s.speed;speed2+=s.speed2;
        for(unsigned i=0;i<buckets;++i) ages[i]=uint16_t(ages[i]+s.ages[i]);
    }
    float p90() const noexcept {
        unsigned n=0;
        for(unsigned i=0;i<buckets;++i) if((n+=ages[i])*10>=9*pairs) return float((i+1)*width);
        return 0;
    }
    float deviation() const noexcept {
        if(!steps) return 0;
        const float mean=speed/steps;
        return std::sqrt(std::max(0.f,speed2/steps-mean*mean));
    }
};
// How characters moved between the game's own poses.
struct MotionEvidence {
    unsigned pairs{},blended{},seated{},snapped{};
    float carry{},span{};
    unsigned refused{};
    float ms{};
    // Steadiness of the body on the reported feet, in metres per pose, and
    // on the feet moved by the pivot. The smaller one names the true tick.
    float sway[2]{};
    unsigned swayed{};
    PlayerSpread spread;
    ShownEvidence shown;
    // His own parts that did not glide into a new pose, by PoseBlend::Why,
    // those left to themselves, and the poses in which one stopped the rest.
    unsigned why[8]{},alone{},stopped{};
    unsigned halt[8]{}; // the same reasons, of the part that stopped the rest
    // pairs counts only movement. Pose setup also runs while standing still,
    // and the renderer can hold an old pair without sampling a new pose.
    unsigned sampled{},eyes{};
    void noteEye(const PlayerSpread& eye) noexcept {
        if(!sampled) return;
        ++eyes;spread.add(eye);
    }
    float cpuPerPair() const noexcept {return sampled ? ms/sampled : 0.f;}
    float perEye(unsigned count) const noexcept {return eyes ? float(count)/eyes : 0.f;}
    void add(const MotionEvidence& m) noexcept {
        sampled+=m.sampled;eyes+=m.eyes;
        for(unsigned i=0;i<8;++i) {why[i]+=m.why[i];halt[i]+=m.halt[i];}
        alone+=m.alone;stopped+=m.stopped;
        pairs+=m.pairs;blended+=m.blended;seated+=m.seated;snapped+=m.snapped;
        carry=std::max(carry,m.carry);span+=m.span;
        refused+=m.refused;ms+=m.ms;
        sway[0]+=m.sway[0];sway[1]+=m.sway[1];swayed+=m.swayed;spread.add(m.spread);shown.add(m.shown);
    }
};
// Still scenery kept outside the game's picture (setting keepScenery).
struct KeptEvidence {
    unsigned scenes{},most{},mib{},added{},gone{},evicted{};
    void add(const KeptEvidence& k) noexcept {
        scenes+=k.scenes;added+=k.added;gone+=k.gone;evicted+=k.evicted;
        most=std::max(most,k.most);mib=std::max(mib,k.mib);
    }
};
struct Evidence {
    MotionEvidence motion;
    PartsEvidence parts;
    KeptEvidence kept;
    HistoryPressure pressure;
    Registration fit;
    TravelEvidence poses;
    PlayerEvidence actor;
    InputEvidence inputs;
    unsigned candidates{},confirmed{},retired{},missing{},held{},early{},supported{};
    unsigned stationary{},absent{},replayed{};
    unsigned blockViews{},sharper{},fallback{},pressured{};
    void add(const Evidence& e) noexcept {
        pressure.add(e.pressure);
        motion.add(e.motion);parts.add(e.parts);kept.add(e.kept);fit.travel.add(e.fit.travel);poses.add(e.poses);actor.add(e.actor);inputs.add(e.inputs);
        blockViews+=e.blockViews;sharper+=e.sharper;
        fallback+=e.fallback;pressured+=e.pressured;
        fit.examined+=e.fit.examined;fit.matrices+=e.fit.matrices;
        fit.absolute+=e.fit.absolute;fit.relative+=e.fit.relative;
        fit.inliers+=e.fit.inliers;fit.corrected+=e.fit.corrected;fit.aligned+=e.fit.aligned;
        fit.conflict+=e.fit.conflict;fit.withheld+=e.fit.withheld;
        fit.displacement=std::max(fit.displacement,e.fit.displacement);
        fit.degrees=std::max(fit.degrees,e.fit.degrees);
        supported+=e.fit.inliers!=0;
        candidates+=e.candidates;confirmed+=e.confirmed;retired+=e.retired;
        missing+=e.missing;held+=e.held;early+=e.early;
        stationary+=e.stationary;absent+=e.absent;replayed+=e.replayed;
    }
};
}
