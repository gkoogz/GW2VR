
# FAULT-01 | A player sees eleven updates per second
> operation | choppy 11 fps slideshow slow counters generation projected scene physical controller | USER-11 TIME-01 EXP-01 EXP-02 EXP-03 EXP-04 LAB-01

@a R tools/PlaytestTiming.py 88-144
@b B tools/BenchPlayerScore.py 32-62
@c B tools/BenchScore.py 120-159,180-190
@d E D089
@e E D095
@f E A001
@g B src/Addon.cpp 871-884
@h B src/Session.cpp 2271-2285

## Start with the closest observation

CODE.log[a] The playtest reader accepts a submission delta only with a suitable monotonic interval, a wall-clock plausibility check, sane frame relationships and matching projected pixel totals. Its separate serial route uses a positive capture number delta over a 9,000–12,000 ms interval. A size mismatch can exclude a usable-looking interval. Preserve rejected counts.

MATH.counter[a,b] A game can generate identifiers 1 through 101 during ten seconds and show every other scene once, while the headset loop submits 900 pictures. A serial slope of 10/s, 5 changes/s and roughly 90 submissions/s can all be correct. The transitions visible at the boundaries determine exact rates. None of these counters alone diagnoses a CPU stall.

MEASURE.split[d,e] D089 is a recorded example of close to 90 submissions and fewer than 26 new selected scenes/s at full simulation size. D095 increased fresh scenes while losing submissions. A single FPS display could favor opposite versions according to its numerator.

MEASURE.proxy[f] In all 20 full-size takes of A001 the scene identifiers advanced by exactly the number of selected changes. In the eight smaller takes at most five identifiers were passed over in 22 s. The slope of the identifier is therefore a close stand-in for selected changes under these conditions. The skipping example above is possible and was not seen.

## Trace the first missing edge

CHECK.identity[a,b,c] Identify the feature setting, effective route, observed number, its clock, numerator and averaging window before interpreting a slow report. Separate a physical runtime from a simulator. Preserve the closest launch boundary, settings transitions, loss of focus, partial windows and resolution changes. An excluded interval remains a gap.

CHECK.timing[b,c] When submitted intervals remain regular, inspect the source production rate and rejected captures, ready time of each packet, import and scene adoption, pair completion and selection. If submission gaps grow too, separate CPU scheduling, GPU queue tail and application-level waiting. Compare matched motion periods and both long holds and age.

CHECK.pressure[f,g,h] Two causes look alike in a slow rate. Under the pressure rule the interval is about twice the span, finished scenes wait and the card is free of pairs about half of the time. Without spare card time the interval approaches the span and no scene waits. Both can hold at once, because foreign work lengthens the span and the rule doubles it. Later builds log interval, span and the share of eased views. The day-zero player does not.

LIMIT.late[f] A log line with 85 submissions per second does not say that 85 pictures arrived in time. In two full-size takes of A001 under the ordinary clock 47 and 49% of the draws finished late on the card, while the rule of the pacing counts 1.9 and 1.3% missed intervals. Compare world gains with a completion measure before calling them free.

LIMIT.screen[a,c] A clock attached to one process can miss later presentation, streaming and panel behavior. A phone report, a desktop mirror and a texture sampled before the compositor can all disagree for legitimate reasons. Preserve that uncertainty. Do not synthesize a physical performance result from a fixture.

OPEN.fix[a,b] If current player logs cannot establish the displayed numerator, the next step is a narrow count with enough identity to distinguish repeated pictures. Review existing player code and records first. A full recording or another expensive version sweep cannot recover information that the original counter did not contain.
