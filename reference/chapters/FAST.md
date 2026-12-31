
# FAST-01 | What can be read while a take is still running
> rig | live progress pace copytime trace buffer empty zero length status log parts window running take | LAB-01 FAST-02 FAST-03 OPS-01

@a B tests/MotionAuditRun.h 102-108,169-182,247-262
@b B tests/TimingRig.h 40
@c B tests/MotionPose.h 11
@d B tools/MotionTiming.py 18-32
@e B tools/CopyTiming.py 18-22
@f B tools/BenchRun.py 92-115
@g B src/Addon.cpp 1098-1110
@h B src/host/Log.cpp 12-34,35-56,67-87
@i B src/StereoGpuTime.h 19-32

## The trace is not a live file

CODE.buffer[a,b,c] A take lasts 30 seconds. The host creates its pace file exclusively at the start and gives the stream a private buffer of 20 MiB. The file is written out when the stream closes after the last measured frame. The display thread formats rows into memory and does not wait for the disk during the take.

INFER.empty[a] A pace file of zero length beside a running take is the normal state. It does not show a stalled host. A trace larger than the buffer would reach the disk in parts, so a nonzero length alone does not prove a finished take either.

CODE.refuse[d,e] The pace reader rejects a row with a missing cell and a last row before 29.9 seconds. The ledger reader requires a last line that reports zero dropped records. Neither returns numbers for the finished part of an open take.

## What does move during the take

CODE.log[h] Log lines go through a queue to one writer thread. The writer opens the file with shared read, write and delete access and rotates it above 5 MiB. A burst above 4,096 waiting lines is cut and the number of lost lines is written.

CODE.parts[g,i] The host reports the card time of one world pair by stage in two lines. The first holds means over the sampled pairs. The second holds the cheapest value of each stage. Only one pair in four is sampled, or an overdue one when adaptive size is on.

LIMIT.live[f,g] These lines answer whether the host still works and which stage looks unusual. They cannot replace the score. Their windows do not start at second 4, they can include warm-up, and a cheapest stage can come from another pair than its neighbour in the same line.

## When a take may be opened

CHECK.closed[a,d,e,f] Require one capture stop line for the take with zero errors, zero failures and at least one capture. Then require both files with a nonzero length, and let both readers accept them. A player probe has no job ledger. If one condition fails, leave the file alone and look again after the next stop line.

OPEN.partial[a] The rig has no counter for the running take that shares the definitions of the score. A small in-memory summary printed once after second 29 would close this gap. It must not format or lock anything on the display thread inside the scored seconds.

# FAST-02 | Score a closed take while the next one runs
> operation | in progress measure provisional report status lock exclusive idle priority archive rename handle observer operator | FAST-01 FAST-04 FAST-05 LAB-01 OPS-01

@a B tools/BenchRun.py 211-247
@b B tools/BenchPlan.py 6-8
@c B tools/BenchScore.py 112-122,172-198
@d B tools/BenchReport.py 157-208
@e B tools/Bench.py 79-109
@f B tools/BenchLab.py 53-71,150-170
@g B tools/BenchRun.py 257-310
@h W io.createfile
@i B src/host/Log.cpp 22-34

## The free seconds

CODE.next[a,b] The runner looks at the log every 0.75 seconds. It files the next one-use request as soon as the preceding take has closed its files. The scored window begins at second 4 of a take. Reading an older take belongs in those first seconds, not in the scored part.

CHECK.reader[b,c] Rehearse the reader on an archived take of the same length first. Use one process at idle priority, no graphics card and no written file. If it does not end inside the unscored seconds on this station, wait for the last take. Never start a build, a replay or a compile beside a running take.

## Which entry point accepts an unfinished folder

CODE.functions[c] `read` in MotionTiming returns the rows of one pace file. `measure` in BenchScore takes the path, those rows and a record with requestedHz. It finds the job ledger by the name of the pace file and writes nothing. This is the smallest entry point for a closed take in the recording folder.

CODE.report[d] The report command needs the run identity, the restore receipt and as many claimed requests as planned takes. A folder that is still recording has neither of the two files. The command therefore fails there by design. It can recheck an older closed folder during a run.

CODE.lock[e,f] Status and report do not take the lab lock. Status prints one progress line and files no request, although opening the lab can create its missing standard folders. Check, replay and arm need the lock. A running trial also makes them stop with an unfinished trial message.

LIMIT.provisional[c,d] A number from `measure` alone has not passed the checks for map, focus of the plan, eye size, marker use, memory budget and restoration. Call it provisional in every message. It may stop a session. It may not accept a change.

## Do not hold the folder

SPEC.share[h] Windows grants a rename only when the open handles of a file permit delete access.

INFER.archive[g,h] The recovery puts the player back first and then renames the recording folder. A reader that still holds a file there can make the rename fail after the player is safe. The trial then stays open until finish runs again. Read the whole file into memory, close it and only then compute.

INFER.rotate[h,i] The log writer closes, moves and reopens its file when it rotates. A foreign handle without delete access can defeat the move. The writer then continues in the same file. A tool that follows the log should reopen it for each look.

CHECK.agree[c,d] After the normal finish compare every provisional value with the stored score of the same file digest. They must be equal. A difference means another file, another reader revision or a take that was opened too early.

# FAST-03 | Give each rate its own denominator
> rig | denominator scenesHz pairsHz gameHz displayHz missedPct first50 sceneAge hold99 gpuLate pressure rays quiet mean | LAB-01 TIME-01 FAST-01 FAST-06 EXP-04

@a B tools/BenchScore.py 112-166,169-198
@b B tools/BenchScore.py 63-93
@c B tools/BenchPlayerScore.py 29-63
@d B src/StereoGpuTime.h 39-60
@e E D095
@f B tools/BenchPlan.py 6-8
@g B tools/BenchReport.py 90-121

## One window, several counts

CODE.span[a,f] The scored window holds the rows from second 4 up to, but not including, second 29. All rates divide by the time between the first and the last submission inside it. They do not divide by 25 seconds and not by the 30 seconds of the take.

CODE.rates[a] displayHz counts steps between submissions. gameHz counts game jobs issued inside the span. pairsHz counts fresh stereo pictures. scenesHz counts changes of the shown world. A pair that redraws the same world raises pairsHz and not scenesHz, and redrawHz holds the difference.

CODE.missed[a] missedPct divides lost slots by lost slots plus submitted steps. A step counts as late above one and a half periods and adds at most 20 slots. A pause above 500 ms is counted under pauses and adds no lost slot. Read both fields, or a freeze looks better than a stutter.

CODE.age[a,c] first50 has one value per new world, from the begin of its capture to its first submission. sceneAge50 has one value per submission, so a world that is held longer counts more often. The player probe reports only the second kind.

CODE.gpu[b] gpuLatePct is the share of the headset draws in the window that end after the predicted display instant. It is missing when the clocks of card and processor cannot be matched. It is not the share of missed slots.

CODE.stages[d] The mean of a stage divides by all sampled pairs. The quiet value is the cheapest run of that stage. The per-pair sum weights each quiet value by how often the stage ran. Stages that run once per world are therefore overstated when quiet values are simply added.

## A worked example

MEASURE.example[e] In the first pair of D095 the treated take showed 21.89 worlds and 22.49 pairs per second against 17.18 and 17.18. In the same seconds the submissions fell from 80.95 to 74.27 per second and missedPct rose from 10.05 to 17.47. Three denominators tell three different stories about one take.

MATH.step[f,g] One world more or less in 25 seconds is 0.04 per second. The screening floor is the largest of 3% of the control, two worlds per window and the spread of repeated arms. At 17 worlds per second the first term is about 0.5.

CHECK.name[a,b,c] Write the field name, the window, the tool and the unit beside every quoted number. Refuse a comparison of two numbers whose field names differ, also when both are called fps in a message. Refuse a percentage without the count below the line.

# FAST-04 | Prove which bytes a number came from
> operation | provenance digest sha256 receipt Run.json closed restored binary worktree configuration rollover duplicate revision reader | OPS-01 LAB-01 FAST-02 FAST-03 EXP-02

@a B tools/BenchRun.py 174-192,297-334
@b B tools/BenchReport.py 211-239
@c B tools/BenchLab.py 94-109
@d B tools/SessionEvidence.py 77-98
@e B tools/BenchPlan.py 18-22,98-106
@f E D093
@g E D094
@h E D095
@i B tools/BenchScore.py 172-175

## Four things have to be fixed

CODE.identity[a,c] The run receipt stores the source revision, a digest of tracked and untracked work, the digest of the test library, the plan, the settings digest, the graphics file digest and the display state. It is written before the first live file changes. The work digest covers uncommitted headers without storing their text.

CODE.bytes[b,i] Each scored take carries the digest of its pace file, and the score stores the digest of the job ledger. A comparison refuses the same digest twice. Copying a folder and reporting it as a second session does not create a second observation.

CODE.pool[b] Runs are pooled only when binary, model, variant, map, environment, camera mode, window and motion agree. A changed graphics file turns every decision of the group into INCONCLUSIVE. These are refusals by the tool and need no judgement by the reader.

CODE.logtail[d] The part of the log that belongs to a launch starts at the recorded byte length, and the digest of the earlier part has to match. One rollover is accepted when the older file ends before the newer begins. Do not cut a launch out of a log by its time stamps.

## Where a name is not enough

RECORD.variants[f,g,h] D093 and D094 carry the same variant name and the same source revision but different worktree digests. D095 uses a variant named work.

CODE.unknown[e] The plan check at pin B accepts only the variants of its own list, and work is not among them. A reader of another revision refuses such a folder. Use the reader of the revision that made the run, or cite the recorded event.

INFER.cumulative[a] The saved game log of a trial is a copy of the whole file. It can also hold the lines of earlier trials. Counting its lines as the evidence of one trial counts earlier ones again. The session log beside it holds only the part of this launch.

## Before a number leaves the station

CHECK.quote[a,b,d] State run identity, take number, arm, file digest, reader revision and window. Recompute the number from the archived file with that reader. If the value cannot be reproduced, withdraw it in the same place where it was stated and keep the correction.

LIMIT.scope[a,b] Matching digests prove that two people discuss the same bytes. They do not prove that the test asked the right question, that the pictures were equal or that a physical headset behaves alike.

# FAST-05 | Stage an ABBA so that harm ends the question early
> operation | ABBA AB pair order reverse repeat stage stop hold review inconclusive unbalanced threshold same code negative | LAB-01 EXP-02 FAST-02 FAST-06

@a B tools/BenchPlan.py 57-95
@b B tools/BenchReport.py 31-59,76-121,129-154,171-174
@c E D092
@d E D093
@e E D094
@f E D095
@g E D088
@h E D089
@i E D090
@j E D091
@k B tools/BenchRun.py 92-115,257-323

## The two halves

CODE.order[a] The repeat option runs one view as A B B A in one launch. Without it the arms alternate from view to view. The reverse option swaps the first arm. One launch carries one variant, and at most three views or one view twice.

CODE.single[b] With one pair the spread of repeated arms is zero. A loss then has to pass only the engineering margin to be named, 3% for worlds per second. A gain without the opposite order can reach REVERSE at best. The tool already treats harm and gain differently.

## What the first half told

MEASURE.first[c,d,e,f] Worlds per second, B minus A, for the first and the second pair were +2.36 and +2.64 in D092, −2.67 and −2.92 in D093, −3.04 and −2.95 in D094, +4.71 and +5.12 in D095. In all four launches the first pair had the sign of the second and differed from it by at most 0.41.

MEASURE.guard[f] D095 also lost 6.68 and 7.33 submissions per second and gained 7.42 and 8.14 percentage points of missed slots. The harm behind its HOLD was visible after two takes, together with the larger world rate.

MEASURE.same[g,h,i,j] Six repeats of the same player revision in one launch differed by 0.05 to 0.83 worlds per second. The largest difference is 3.4% of its control. That is above the 3% margin. One pair on identical code can therefore cross it.

## A stage rule

PROPOSE.stage[b,c,d,e,f,g,h,i,j] Score the first pair after take 2. Call the idea harmful when a guard field named in advance loses more than twice the largest same-code difference of that field. Then plan no second launch for it. In every other case let the reversed pair run. Never accept, tune or announce a gain from the first pair.

LIMIT.samples[c,d,e,f] Four launches on one station, one map and the strict clock support this rule. It says nothing about rare stalls, warm-up of a new shader or a scene with many players. Such questions need longer windows and not an earlier stop.

LIMIT.stop[b,k] Pin B has no clean early end. A stop file makes the runner fail. The player can still be restored, but the score refuses a folder with fewer claimed requests than planned takes. Leaving out two takes therefore costs the stored score of the first two. Let a started ABBA finish unless comfort, input or stability is at risk.

CHECK.words[b] Keep the words apart. HOLD is a measured harm. NO CLEAR GAIN is a complete test without an effect above its floor. INCONCLUSIVE and UNBALANCED are failed tests. Only the first two close a question.

# FAST-06 | Spend a launch only when nothing cheaper can refuse
> operation | launch budget repeated offline replay refusal load sensitivity workload match competition gpu busy negative register reopen | EXP-02 EXP-04 FAST-03 FAST-05 LAB-01 NEXT-01

@a B tools/BenchReport.py 13-28,42-59
@b B tools/BenchScore.py 158-164
@c B tools/BenchPlan.py 23-28,57-95
@d E D088
@e E D089
@f E D090
@g E D091
@h B docs/Iteration.md 10-17,81-99
@i E D093
@j E A001
@k E D095

## The order of refusal

CHECK.ladder[h] Ask in this order and stop at the first refusal. Does a recorded decision already cover the idea. Does the output stay equal on saved inputs. Does the direct cost fall on the same card and driver by more than its own scatter. Only then ask the game whether new worlds arrive earlier or more often.

INFER.cheap[h] A picture that differs or a stage that is not faster cannot be rescued by a launch. A stage that is faster can still fail there. The offline steps can refuse an idea and never accept one.

CODE.capacity[c] A launch holds up to six takes of 30 seconds. Three views answer how an effect changes with size or clock. One repeated view answers whether it survives the order. Decide beforehand which of the two questions is open. Mixing revisions inside one launch is not possible with this plan.

## Load is part of the result

CODE.match[a,b] Two takes match when at least 80% of the seconds agree in draw calls within 8%, eligible draws within 10% and transferred bytes within 15%, and when their means agree within 5, 8 and 10%. A mismatch marks the comparison uncertain. No second is removed from the rates.

LIMIT.blind[a,b] These three counters describe the scene. They do not see another program on the card, a changed clock, a warm cache or a different pressure level. A full match is compatible with a real difference in load.

MEASURE.clock[d,e,f,g] At full size the same two revisions gave 21.2 and 24.5 to 25.4 worlds per second on the ordinary clock and 16.9 to 17.0 and 18.1 to 18.2 on the strict clock. A number without its clock is off by more than most effects under test.

INFER.amplify[i,j] A change that lets more game frames run beside a pair lengthens the pair, and the pacing answers the longer span with a longer pause. D093 lost worlds in this way without dearer drawing. Predict such a change with a model in which the pause follows the span.

CHECK.quiet[a] Before arming, confirm that no training, encoding, copying or build work runs on the station. If other work holds the card or most of its memory, postpone the timing. Equality tests on saved bytes may go on, because their result does not depend on speed.

## Keep the refusals

PROPOSE.register[i,k] Record a refused idea with the question, the changed cause, the run identity, the deciding field with its denominator, the word of the decision and one condition that would reopen it. A new build number, a new reader or a wish for a better number is not such a condition.

OPEN.sensitivity[a,j] No study at this pin varies the scene load on purpose while everything else is fixed. The slope of worlds per second against draw calls is therefore unknown. Until it is measured, treat a mismatch as missing evidence and do not correct a rate for it.

# FAST-07 | Reconsider a dialog without another game launch
> rig | shapes windows panel action rows detector decision sample clock empty invalid pending D? menus | OS-15 HUD-16 HUD-17 HUD-18 FAST-04 FAST-06

@a C tools/BenchWindows.py 15-69,70-121
@b C tests/WindowShapes.h 15-44,77-143,145-225
@c C tests/WindowReplay.h 18-59,60-133,134-159
@d C docs/WindowStudy.md 1-26,28-61
@e E POP01
@f E POP02
@g E POP05
@h E STOP01
@i C tools/TestWindowReplay.py 1-47

## Receipts before classification

CODE.input[a,b,d] Use Bench.py windows with the closed trial IDs and the private lab directory. Supply --samples for the source tick and status of each record. It checks source and executable stability before releasing combined results. Preserve the receipt, raw table digest, compiled reader digest, detector revision and worktree hash. A new parser cannot establish the historical player's exact decision.

CODE.interval[b,c] A shape span runs from the window boundary to UI finish on the observed context. Readback happens later. A trailing pending sample is outside the denominator. Record monotonic progression modulo the unsigned tick range and the largest step. A missing span is not an observation of an absent panel. Never append the next session to fill the end of a partial stream.

CODE.versions[b,c] The two formats do not carry identical evidence. Preserve the accepted version and the fate of any draws at a different target size. The newer recorder distinguishes additional scale and clipping failures and draw eligibility. For an earlier record, unknown fields stay unknown. Do not reinterpret unobserved values as a successful new check.

CODE.outcomes[a,c] Clear all geometry when evidence is incomplete, lost or cannot be associated with an owner. Report empty independently. A competing owner or locator refusal, a transform limit and an unresolved dimmer are distinct live risks. D requires matching decision geometry and a dimmer hint. D? marks suggestive geometry without that hint. A candidate can fail the real color check. A different live tile route can still raise a decision the shape reader cannot see.

MEASURE.replay[e,f,g] Four complete version 2 streams supplied 118 evaluated samples each. The largest transform demand was 83 of 128, largest draw count 358 of 768. The two maxima need not occur in one sample. Review reproduced 35 D results and 52 consecutive context list sightings. Forty-four compiled reader cases exercised format, limits, eligibility and timing. No version 3 game capture was required for this result.

LIMIT.exclusion[b,g,h] STOP01 belongs to crash forensics. An interrupted trial can suggest a question while failing the completion gate. Never include it as a fifth or sixth normal comparison, treat a repeated presentation as an independent sample or infer unmeasured gaps are free of flicker.

CHECK.followup[a,c,i] For a novel dialog, first test a closed positive and a look-alike negative against both locators. Keep the same bytes, frame indices and sample status counts. If both classifiers agree and the player still sees a flat menu, instrument the unread stage, color gate or final contact. Another recording of equivalent geometry cannot resolve any of those three questions.

# FAST-08 | Why a camera status is a poor input clock
> rig | orbitclock head turn latency response handoff observed missed press trial contamination control jitter timestamp | FAST-03 CTL-04 CTL-06 EXP-10 EXP-02

@a T2 src/Addon.cpp 1409-1425,1881-1896,1908-1920
@b T2 tests/LabHeadInput.h 773-821,831-866,881-902,921-974
@c T2 src/DragAxis.h 1564-1579
@d T2 src/HeadCalibration.h 12-34
@e T2 tests/OrbitClock.h 15-67,68-121,126-169
@f T2 tools/BenchOrbit.py 23-74,122-199
@g T2 src/CameraTrack.h 232-238
@h T2 src/Session.cpp 2116-2126,2196-2208
@i E D092I
@j E TCLK01
@k T2 tests/HeadHoldTests.cpp 1610-1695
@l T2 tools/TestBenchOrbit.py 66-161
@m T2 tools/BenchPlan.py 75-107,116-126
@n T2 tools/BenchRun.py 109-136

## Four events and several ways to lose them

CODE.late[a,b] One steer call precedes the status log. A second steer call can follow the confirmation of clear world pixels. The first call can say it is waiting. The second can start the orbit. On the next frame the first call can reach captured state before the next log. A missing start message can therefore correspond to a successful request. Matching free text inside a periodic summary also counts a stale state as a new one.

MEASURE.absent[i] Exact status records in D092 report 7, 6, 8, 5 starts and 11, 11, 13, 9 captures. There are 26 starts for 44 captures. The later status threshold also occurs 44 times. No pairing rule can recover 44 independent press times from the 26 emitted starts. Avoid interpreting this mismatch as a measured count of failed clicks.

LIMIT.intervals[i] Restrict adjacent capture and response status pairs to the 8 to 26 second interior with 100 ms clearance at each edge. The four groups have 10, 10, 12 and 8 pairs with medians 13, 28, 28.5 and 11 ms. This is a difference in observation cadence. There is no independent delivery event, and a response can come from a previous command. Do not pool pairs selected by a different clock mask.

CODE.offer[b,c,d] The initial press can move five counts before calibration's first regular tracked movement. A true return can mean that a wake was queued or that a request was already pending. The controller accepts a residual exceeding 0.18 degrees on either axis after subtracting foreign motion. This cannot identify the contributing command. A timer at that threshold is an observation of a state change.

## A passive journal only in the requested simulation

CODE.stamps[e,g,h] Use integer steady-clock nanoseconds on the same epoch as the submission samples in milliseconds. Bracket the press and the first tracked movement separately. Keep the first capture confirmation, repeat count, threshold or terminal outcome. Never treat dispatch, receipt, measurement and through-lens visibility as the same event. Store up to 256 rows in memory. Close records a lost count, a take number and a bounded table, with no angle or pointer coordinate.

CODE.lifetime[b,e,n] A generation and row index protect writes across shutdown. Missing acquisition, a denied operation, manual takeover, interrupted attempt, unconfirmed movement and a changed estimate do not disappear. A retry updates its original attempt. A clock gap during a held orbit is not another press. Close seals an unfinished attempt. No file operation is needed at the input call. The next requested interval needs a readable closed table.

CODE.contamination[b,e,f] Flag motion already seen before capture, drift before first offer, foreign motion, an unadvanced answer tick and no observation between capture and first offer. In the common case of same-frame capture and offer, comparing the reading to itself cannot refute a delayed response to the nudge. Mark it unwatched. There may be no usable independent samples. Do not make the camera hesitate in order to obtain more.

MATH.bounds[f,l] Select by press time. Keep a request whose terminal event crosses the far edge in the denominator. With N requests and K unambiguous intervals, bound the median from below by inserting N minus K zeros at the lower endpoints and taking the lower middle. Bound it from above with infinite missing values and the upper endpoints at the upper middle. A 12 versus 12 split across the 23 ms screen remains unresolved. Fourteen unambiguous 66 ms intervals among sixteen already miss it.

MEASURE.fixtures[j,k,l,m] The synthetic input test exercised missed ownership, two silent attempts, a repeat, a press with movement before capture, a same-tick offer whose next tick crosses the threshold, pending stop and an old callback after reopening. The separate 47-test bench set includes malformed tables, reversed orders and exposure checks. No active game or headset is required for these fixtures. No steering quality verdict follows.

# FAST-09 | What the ordinary menu counters can establish
> operation | measuremenus prompts deferred clicks generation player launch report character select count gestures | FAST-07 HUD-16 HUD-17 HUD-18 HUD-20 OS-15

@a Z src/host/Host.cpp 496-505
@b Z src/Addon.cpp 1491-1514,1584-1595
@c Z src/HudExtract.cpp 256-274,304-318,386-400,454-465
@d Z src/HudExtract.h 98-111
@e L2 tools/MeasureMenus.py 14-35,38-110
@f L2 tools/TestMeasureMenus.py 11-59
@g E PKG27
@h L2 docs/WindowStudy.md 172-193

## Start with one launch

CODE.first[a,e,g] A standalone launch has a Host marker. Ordinary counters use the GW2 VR channel. A version string can be shared by an earlier diagnostic and the eventual player. Identify the installed files separately. Never attribute a previous test's menu counts to a later launch without its own observations.

CODE.report[b,c,d] The periodic observation requires the walking path, projection, a matching surface ID and more than ten seconds since last coverage. The interface block also depends on the HUD. Decoded HUD counters can reset independently of the process. The last seconds before exit are not guaranteed to be reported.

CODE.pairs[b,c,e] An observed modal and a raised dialog answer different questions. The first follows the global decision, the second also has depth. Menu and prompt count distinct kinds of prepared HUD layouts. Deferred reads count attempts. A maximum stack describes the largest observation in the counter lifetime. A changed window target is a release and acquisition issue to isolate separately.

CHECK.read[e,f,h] Run the reader on one local standalone log and keep the numeric output. A new launch with no HUD pairs has no observations, even if the previous attempt contained thousands. Reject a mismatched header, stale follower or partial line. Preserve separate groups across a stop, a counter regression or absent new field. The reader cannot detect a reset whose new counts have already overtaken the old ones.

LIMIT.gesture[b,e,h] A gesture report may be missing. A separately reported right-click count does not identify a panel, its exact lifetime or click delivery. A high count of raised pictures is consistent with a single opening. Keep whether the label, ring and selected row agreed as direct wearer questions.

CHECK.gap[b,c,f,g] If the wearer saw a problem, isolate the first missing boundary. Verify the correct launch, current renderer, HUD visibility, successful decode and deferral counts before considering a shape capture. Distinguish one accepted opening, repeated pictures of that opening, and distinct kinds of menu. A failed session still needs its own evidence.
