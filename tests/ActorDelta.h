#pragma once
#ifndef GW2VR_MOTION_AUDIT
#error "Only in the motion audit host"
#endif
#include <cstdint>
#include <cstdio>
#include <atomic>
#include "JointSurvey.h"
#include "SkinSurvey.h"

namespace vr::audit {
inline std::atomic<bool> actorProbe{};
// Timing host only. Keep source receipt and scheduling decisions with
// the actual published pair, including multiple displays of one pair.
// All values use the steady CPU clock in milliseconds.
inline std::atomic<bool> shorterFloor{};
struct SceneDelivery {
    unsigned sequence{};
    double began{},sealed{},read{},published{},picked{},uploaded{},built{},joined{};
    double request{},first{},due{};
    unsigned shortened{};
    static void header(FILE* f) noexcept {
        std::fputs(" sdScene sdBegan sdSealed sdRead sdPublished sdPicked sdUploaded sdBuilt sdJoined"
                   " sdRequest sdFirst sdDue sdShort",f);
    }
    void record(FILE* f) const noexcept {
        std::fprintf(f," %u %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %u",
                     sequence,began,sealed,read,published,picked,uploaded,built,joined,request,first,due,shortened);
    }
};
inline std::atomic<bool> legacyGroups{};
inline std::atomic<bool> legacyView{};
inline std::atomic<bool> legacyMix{};
inline std::atomic<bool> legacyUpload{};
// Two independent histories consume the same immutable frame, seat and
// clock. Only one ever writes GPU buffers. The control runs identical rules.
enum class Twin : unsigned { Off, Control, Compare, Reverse };
inline std::atomic<Twin> twinMode{};
struct TwinResult {
    unsigned mode{},valid{},members{},rendered{},joined{},sliding{},stopped{},halt{},mixed{},split{},tested{},accepted{};
    double pose{},sample{};
    unsigned affine{},failure{};
    static void header(FILE* f) noexcept {
        std::fputs(" adTwinMode adTwinValid adTwinMembers adTwinRendered adTwinJoined adTwinSliding"
                   " adTwinStopped adTwinHalt adTwinMixed adTwinSplit adTwinTested adTwinAccepted adTwinPose adTwinSample"
                   " adTwinAffine adTwinFailure",f);
    }
    void record(FILE* f) const noexcept {
        std::fprintf(f," %u %u %u %u %u %u %u %u %u %u %u %u %.3f %.3f",mode,valid,members,rendered,joined,sliding,
                     stopped,halt,mixed,split,tested,accepted,pose,sample);
        std::fprintf(f," %u %u",affine,failure);
    }
};
struct ActorSource {
    JointSurvey joint{};
    unsigned streamsChecked{},streamsMoved{},streamsRescued{},streamsLost{},streamsUsed{},legacyViewRows{};
    unsigned gap{},cause{},sibling{},prior{},relation{},first{},count{},priorFirst{},priorCount{},beyond{};
    unsigned gapSlot{};
    unsigned raw{},held{},live{},split{},mixed{},playerSplit{};
    unsigned jointReads{},jointHits{},jointTested{},jointAccepted{};
    unsigned jointEligible{},jointRejected{},jointRestored{};
    unsigned jointRoute{},jointFirst{},jointMask{};
    unsigned affine{},failure{};
};
// Immutable with the world pair. A slot is a draw input, not a distinct
// character. Submission in both eyes does not imply any visible pixels.
// Freeze the two confirmed poses, camera and seat. Compare the interpolation
// used for this pair to one display interval later, then that to two later.
// NonClip and XYZ are overlapping subsets of Player + Other.
struct ActorDelta : ActorSource {
    SceneDelivery delivery{};
    TwinResult twin{};
    SkinSurvey skin{};
    uint64_t tick{};
    unsigned bound{},gliding{};
    double time{},pose{},sample{},offered{},shadow{},credit{};
    double advance{},began{},issued{},completed{};
    unsigned actual{},outside{},stream{};
    unsigned completeBase{},useBase{};
    unsigned sourceBase{},repaired{},sourceRows{};
    unsigned sliding{};
    unsigned action{},capture{},linked{},members{},glides{},rendered{},joined{},stopped{},alone{},halt{};
    unsigned blocker{},reason{},failures{},cohort{},present{},size{},streamed{},hasLink{},wasGliding{};
    unsigned groupOther{},owner{},otherSeen{},groupSaved{},shapeChanged{},jointFar{};
    struct Step {unsigned player{},other{},nonClip{},xyz{};};
    Step step[2]{};
    static void header(FILE* f) noexcept {
        std::fputs(" adTick adBound adGliding adPlayer1 adOther1 adPlayer2 adOther2"
                   " adNonClip1 adXYZ1 adNonClip2 adXYZ2",f);
        std::fputs(" adTime adPose adSample adPublication adShadow adCredit adSliding",f);
        std::fputs(" adAction adCapture adLinked adMembers adGlides adRendered adJoined adStopped adAlone adHalt"
                   " adBlocker adReason adFailures adCohort adPresent adBytes adStreamed adHasLink adInterrupted",f);
        std::fputs(" adGroupOther adOwner adOtherSeen adGroupSaved adJointShape adJointFar",f);
        std::fputs(" adStreamGap adBaseCause adSiblingCause adBefore adRelation adBoneRow adBoneN adPriorRow adPriorN adBeyond"
                   " adClothRaw adClothHeld adClothLive adClothSplit adClothMixed adPlayerSplit",f);
        std::fputs(" adForward adBegan adIssued adCompleted adActual adOutside adStream",f);
        std::fputs(" adCompleteBase adUseBase",f);
        std::fputs(" adJSlot adJFirst adJN adJClip adJTranspose adJTouch adJNear adJProjection"
                   " adJRaw adJShown adJView adJStill adJPrior adJSeated adJLocal",f);
        std::fputs(" adViewTrials adViewProof adViewSaved adViewLost adViewAccepted adOldView",f);
        std::fputs(" adGapSlot adSourceBase adBaseRows adSourceRows adJOldFirst adJOldN",f);
        SkinSurvey::header(f);
        std::fputs(" adJointReads adJointHits adJointTested adJointAccepted adJointRoute adJointFirst adJointMask",f);
        std::fputs(" adAffine adFailure",f);
        TwinResult::header(f);
        std::fputs(" adJointEligible adJointRejected adJointRestored",f);
        SceneDelivery::header(f);
    }
    void record(FILE* f) const noexcept {
        std::fprintf(f," %llu %u %u %u %u %u %u %u %u %u %u",
                     static_cast<unsigned long long>(tick),bound,gliding,
                     step[0].player,step[0].other,step[1].player,step[1].other,
                     step[0].nonClip,step[0].xyz,step[1].nonClip,step[1].xyz);
        std::fprintf(f," %.3f %.3f %.3f %.3f %.3f %.3f %u",time,pose,sample,offered,shadow,credit,sliding);
        std::fprintf(f," %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u",
                     action,capture,linked,members,glides,rendered,joined,stopped,alone,halt,
                     blocker,reason,failures,cohort,present,size,streamed,hasLink,wasGliding);
        std::fprintf(f," %u %u %u %u %u %u",groupOther,owner,otherSeen,groupSaved,shapeChanged,jointFar);
        std::fprintf(f," %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u",
                     gap,cause,sibling,prior,relation,first,count,priorFirst,priorCount,beyond,
                     raw,held,live,split,mixed,playerSplit);
        std::fprintf(f," %.3f %.3f %.3f %.3f %u %u %u",advance,began,issued,completed,actual,outside,stream);
        std::fprintf(f," %u %u",completeBase,useBase);
        std::fprintf(f," %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u",
                     joint.slot,joint.first,joint.count,joint.clip,joint.transpose,joint.touch,joint.nearFeet,
                     joint.perspective,joint.farRaw,joint.farShown,joint.turn,joint.stationary,joint.nearOld,
                     joint.seated,joint.samePlace);
        std::fprintf(f," %u %u %u %u %u %u",streamsChecked,streamsMoved,streamsRescued,streamsLost,
                     streamsUsed,legacyViewRows);
        std::fprintf(f," %u %u %u %u %u %u",gapSlot,sourceBase,repaired,sourceRows,joint.oldFirst,joint.oldCount);
        skin.record(f);
        std::fprintf(f," %u %u %u %u",jointReads,jointHits,jointTested,jointAccepted);
        std::fprintf(f," %u %u %u",jointRoute,jointFirst,jointMask);
        std::fprintf(f," %u %u",affine,failure);
        twin.record(f);
        std::fprintf(f," %u %u %u",jointEligible,jointRejected,jointRestored);
        delivery.record(f);
    }
};
} // namespace vr::audit
