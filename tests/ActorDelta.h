#pragma once
#ifndef GW2VR_MOTION_AUDIT
#error "Only in the motion audit host"
#endif
#include <cstdint>
#include <cstdio>
#include <atomic>

namespace vr::audit {
inline std::atomic<bool> actorProbe{};
inline std::atomic<bool> legacyGroups{};
// Immutable with the world pair. A slot is a draw input, not a distinct
// character. Submission in both eyes does not imply any visible pixels.
// Freeze the two confirmed poses, camera and seat. Compare the interpolation
// used for this pair to one display interval later, then that to two later.
// NonClip and XYZ are overlapping subsets of Player + Other.
struct ActorDelta {
    uint64_t tick{};
    unsigned bound{},gliding{};
    double time{},pose{},sample{},offered{},shadow{},credit{};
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
    }
};
} // namespace vr::audit
