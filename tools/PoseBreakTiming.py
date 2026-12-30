"""Measure discontinuities on first display of each confirmed worker pair.

Content time is animation input time. It is not proof of screen-space motion.
The first blocker describes the scope that suppressed blending, whether or
not that particular slot was eventually submitted in both eyes.
"""
from argparse import ArgumentParser
from collections import Counter
from pathlib import Path
from statistics import fmean
from MotionTiming import read

REASONS = ("-", "fresh", "size", "place", "far", "turned", "joints", "cloth", "flown")
DECISIONS = ("keep", "adopt", "renumber", "rebase")
PACKET = ("base", "update", "boundary", "early")


def summarize(rows, start=10., end=26.):
    pairs = []
    for r in rows:
        if not start <= r["s"] < end:
            continue
        if not r["projected"] or r["failed"] or r["adTick"] <= 0:
            raise ValueError("Not a continuous player take")
        if not pairs or r["adTick"] != pairs[-1]["adTick"]:
            if pairs and r["adTick"] < pairs[-1]["adTick"]:
                raise ValueError("Reversed pair sequence")
            pairs.append(r)
    if len(pairs) < 2 or "adBlocker" not in pairs[0]:
        raise ValueError("Need an actor recording with rejection reasons")
    result = Counter()
    cases = Counter()
    transitions = {"stop": [], "start": []}
    for i, b in enumerate(pairs):
        result["pairs"] += 1
        if b["adTime"] <= 0:
            result["unavailable"] += 1
            continue
        if not (0 <= b["adJoined"] <= b["adGlides"] <= b["adMembers"] and
                b["adJoined"] <= b["adRendered"] <= b["adBound"]):
            raise ValueError("Invalid part counts")
        if b["adRendered"]:
            result["body"] += 1
            result["moving"] += bool(b["adJoined"])
            result["mixed"] += 0 < b["adJoined"] < b["adRendered"]
        if not b["adSliding"]:
            result["unsmoothed"] += 1
        if "adGroupOther" in b:
            if b["adGroupSaved"] and not (b["adGroupOther"] and b["adJoined"]):
                raise ValueError("A group without an interpolated player part cannot count as saved")
            result["otherGroup"] += bool(b["adGroupOther"])
            result["otherSubmitted"] += bool(b["adOtherSeen"])
            result["playerContinued"] += bool(b["adGroupSaved"])
            result["shapeChange"] += bool(b["adJointShape"])
            result["farJoints"] += bool(b["adJointFar"])
        if b["adBlocker"]:
            result["block"] += 1
            result["visibleCandidate"] += bool(b["adPresent"])
            result["interrupted"] += b["adInterrupted"] > 0
        if "adGapSlot" in b:
            # Mark a cause only on the exact slot that vetoed the body.
            # A matching count across two different draws proves nothing.
            if bool(b["adGapSlot"]) != bool(b["adStreamGap"]):
                raise ValueError("Missing or unbound stream evidence")
            if b["adSourceRows"] and (not b["adSourceBase"] or b["adCapture"] != 0):
                raise ValueError("Supplemented non-base pose")
            result["sourcePairs"] += bool(b["adBaseRows"])
            result["sourceGoals"] += bool(b["adSourceRows"])
            result["sourceJoined"] += bool(b["adSourceRows"] and b["adJoined"])
            result["playerSplits"] += bool(b["adPlayerSplit"])
            if (not b["adSliding"] and b["adGapSlot"] and b["adBlocker"] == b["adGapSlot"]
                    and b["adReason"] == 1 and b["adStreamed"]):
                result["freshStream"] += 1
                if b["adBefore"] == 1 and b["adBaseCause"] == 9 and b["adSiblingCause"] == 2:
                    result["unselectedSibling"] += 1
                    result["unselectedSubmitted"] += bool(b["adPresent"])
                    result["unselectedOnCurrent"] += b["adRelation"] == 1
        if "adViewTrials" in b:
            tried, proven, saved, lost, accepted = (b["adView"+key] for key in
                                                     ("Trials", "Proof", "Saved", "Lost", "Accepted"))
            if (not 0 <= accepted <= saved <= proven <= tried or
                    not 0 <= lost <= proven - saved or
                    (b["adOldView"] and proven)):
                raise ValueError("Inconsistent streamed transform counts")
            result["streamsCompared"] += int(tried)
            result["cameraCopies"] += int(proven)
            result["passedJointCheck"] += int(saved)
            result["failedJointCheck"] += int(lost)
            result["passedVertices"] += int(accepted)
            result["affectedPairs"] += bool(accepted)
            result["affectedWithPlayerBlend"] += bool(accepted and b["adJoined"])
        if "adJSlot" in b and b["adJSlot"]:
            if b["adJSlot"] != b["adBlocker"]:
                raise ValueError("Survey is about a different slot")
            result["surveyed"] += 1
            if "adJOldN" in b:
                result["sameRange"] += b["adJN"] == b["adJOldN"] and b["adJFirst"] == b["adJOldFirst"]
            result["streamViewBlocker"] += bool(b["adStreamed"] and b["adJN"] == 3 and b["adJTouch"] == 1 and
                                                b["adJProjection"] == 1 and b["adJView"] == 4 and b["adJShown"] == 4)
        if not i or pairs[i-1]["adTime"] <= 0:
            continue
        a = pairs[i-1]
        delta = b["adPose"]-a["adPose"]
        if delta < -.002:
            result["backwards"] += 1
        if bool(a["adSliding"]) == bool(b["adSliding"]):
            continue
        event = "start" if b["adSliding"] else "stop"
        transitions[event].append(delta-(b["predict"]-a["predict"]))
        if event == "start":
            continue
        reason = REASONS[int(b["adHalt"] or b["adReason"])]
        action = DECISIONS[int(b["adAction"])]
        capture = PACKET[int(b["adCapture"])]
        group = "group" if b["adCohort"] else "part"
        cases[(action, capture, group, reason, int(b["adBytes"]), int(b["adPresent"]),
               int(b["adHasLink"]), int(b["adStopped"]))] += 1
    result["stops"] = len(transitions["stop"])
    result["starts"] = len(transitions["start"])
    return result, cases, transitions


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="+", type=Path)
    args = parser.parse_args()
    counts = Counter()
    types = Counter()
    times = {"stop": [], "start": []}
    for path in args.files:
        stats, cases, transitions = summarize(read(path))
        counts.update(stats)
        types.update(cases)
        for name, values in transitions.items():
            times[name].extend(values)
    print(dict(counts))
    print("Step error (ms)", {k:round(fmean(v), 2) for k, v in times.items() if v})
    print("count action capture group reason bytes submitted linked veto")
    for case, n in types.most_common(14):
        print(n, *case)
