
# EXP-01 | Did the new player halve performance on the same rig?
> history | .25 .26 11 fps regression fixed 3036 1821 ordinary strict calibration | TIME-01 TIME-02 TIME-03 LAB-01 EXP-02 USER-11

@a E D088
@b E D089
@c E D090
@d E D091
@e B tools/BenchPlayerScore.py 10-62,66-108

## The scoped result

RECORD.pair[a,b,c,d] Four launches on map 1043 used one configuration fingerprint and common probe inputs. They ran the actual game and a simulated primary stereo display with a 90 Hz request, Fixed camera, 2,560 × 1,440 source and prescribed glance motion. A and B labels inside each player launch repeat the same renderer. The revision changes between launches.

MEASURE.full[a,b,e] Under the ordinary clock, the earlier player produced 21.21 and 21.26 fresh scene changes/s at 3,036 square per eye. The candidate gave 24.54 and 25.37. Median sampled scene ages were 153 and 153 ms versus 134 and 132 ms. Display submissions stayed near 90/s. These observations disagree with a universal halving on this fixture.

MEASURE.smaller[a,b] In the same launches the 1,821 square intervals gave 30.13 and 30.55 versus 32.57 and 32.67 scenes/s. This smaller-area result also favored the candidate. It does not establish a fixed multiplier. Some costs scale with pixels and others follow geometry, scheduling or data movement.

MEASURE.strict[c,d] With the one-slot stress clock at full resolution the order reversed. The candidate ran first with 18.21 and 18.09 versus 17.02 and 16.86 for the older version. Submission rates also changed, to about 83.6–84.0 and 81.0–81.3/s respectively. Neither clock measures the physical headset's actual missed-refresh distribution.

MEASURE.pressure[a,b,c,d] The two clocks held the scheduler in different states. Under the ordinary clock no take had a row at pressure level two. The older player stood above level zero in 48% of the rows of both full-size takes, the newer in 16% of one and none of the other. Under the strict clock all four takes stood at level two in at least 99.9% of the rows. The smaller rates there include the doubled charge described in TIME-02.

## What remains open

LIMIT.owner[a,b,c,d,e] An owner observation around 11 world updates/s in busier scenes is compatible with these measurements. The natural session can differ in crowd, scenery, graphics state, movement, runtime behavior and competing load. Declaring the symptom disproved would discard the most relevant player evidence.

CHECK.stop[a,b,c,d] Stop replaying the same version pair just to establish the direction on this station. Reopen for a new causal contrast such as a verified workload class, a physical submitted-scene identity signal at the symptom, or a changed scheduler. Name the missing observation. Do not put a raw generation slope on the same axis as selected changes.

OPEN.attribution[e] The smallest useful comparison is a joined record of what the headset path selected and what the user-facing metric counted in the same interval. If they disagree, settle instrumentation before ranking renderer changes. If they agree, separate starvation before capture, slow build, queueing and supersession.

# EXP-02 | Four timing interventions that trade one loss for another
> history | desktop30 throttling demand work service pressure GPULate timing one-credit latency | EXP-01 LAB-01 TIME-01

@a E D092
@b E D093
@c E D094
@d E D095
@e B tools/BenchReport.py 52-108,123-154
@f B tools/BenchScore.py 109-192

## What is comparable

RECORD.conditions[a,b,c,d] Each trial has two within-launch pairs in A B B A order on the strict simulated 90 Hz display, map 1043, Fixed, prescribed glances and 3,036 square per eye. Summaries below are B minus A means over [4,29) s. Configuration fingerprints differ between D092 and D093. Compare each change to its own controls.

MEASURE.throttle[a,e] The desktop pacing diagnostic added 2.501 selected scenes/s, reduced median first-display age by 93.85 ms and added 2.70 submissions/s. The game job rate fell from about 107–110 to 46/s over the scored window. The active treatment covered only part of that interval. The 99th percentile scene hold reached about 89–100 ms versus 78 ms. Keep this as competition evidence only.

MEASURE.demand[b,c] D093 and D094 share a variant name and source commit but have different worktree and binary fingerprints. D093 removed 117.0 ms from median first-display age and lost 2.798 scenes/s. D094 removed 79.8 ms and lost 2.995 scenes/s. Both had camera and coverage regressions. A fresher view on arrival can be older by the time its replacement appears.

MEASURE.service[d,e,f] D095 improved both pairs by 4.7145 and 5.1245 scenes/s. The mean first-display age difference was −47.8 ms. The same intervention lost 7.00 display submissions/s and increased missed slots by 7.78 percentage points. Queue tail, slack, late GPU submissions and long scene holds also failed screening. The stored decision was HOLD.

## Decision and reopening rule

LIMIT.divergence[a,b,c,d] These four tests do not establish that a physical runtime responds exactly like the simulated stress clock. They do establish several unsuitable routes under the tested conditions. Keep the first-use age, sustained rate, tail gap and display-slot loss together in the same record.

CHECK.next[d,e] Reopen service accounting only with a distinct guard against submitting excess GPU work or an independent reason to doubt a measurement. Verify the new guard changes actual commands and the display can still retire pairs. Require an improved rate or freshness with intact delivery, movement, image and failure gates. A new local build receipt alone cannot satisfy this.

# EXP-03 | What a late headset draw waits behind
> history | late draw display wait queue priority openings chunk occupancy starvation warp tail absolute realtime | EXP-02 EXP-04 TIME-01 OS-04 OS-05 NEXT-01 FAULT-01

@a E A001
@b E A002
@c E D095
@d P src/WorldThread.h 342-351
@e P src/Session.cpp 1568-1571,1582-1584
@f L tests/WorkerSlots.h 57-85
@g W ms.priority

## The measured wait

RECORD.scope[a] A001 recomputes 28 takes from six rig sessions at a simulated 90 Hz. Twenty use 3,036 and eight use 1,821 square per eye. Each headset draw is classed by the world pair and the game frame that had begun and not finished on the card at the moment of its hand-over. A draw is called late when it ends after the period minus 3 ms, counted from the wake of the headset thread.

MEASURE.cause[a] The middle draw was handed over 0.11 to 0.38 ms after the wake and needed about 0.55 ms alone at full size. Between 5.5 and 48.6% of the draws in a take were late. With every wait capped at 1 ms and nothing else changed, at most 0.5% remain late in any take. Neither the preparation on the processor nor the cost of the draw explains the loss.

MEASURE.neighbour[a] At full size an unfinished world pair was present for 77 to 94% of the late draws. At 1,821 square the share is 52 to 66%. In two takes of that size draws that met only a game frame were late slightly more often than draws that met both. Work that protects the draw from the world alone has little to offer there.

MEASURE.occupancy[a,c] In the strict sessions other than the treated takes of D095, pairs held the card for 45 to 51% of the time and 11 to 30% of the draws were late. The two treated takes of D095 reached 67% and 68% with 36% late. Their controls stayed at 47 to 48% with 18 to 22% late. Occupancy here is the sum of pair spans divided by the window. It includes foreign work inside those spans.

MEASURE.openings[a] At full size half of the pairs were handed to the driver within 3.6 to 5.6 ms and a pair then ran for 21 to 31 ms on average. In the two treated takes of D092, where the game was slowed, about 41% of the draws that had to wait began in the sixth, seventh or eleventh twelfth of the pair. Hand-overs were spread evenly. Frequent flushes inside a pair did not act as equally frequent openings.

## What follows for a design

INFER.family[a,c] A pacing rule that leaves the pair as long as it was can raise worlds per second only by raising occupancy. On this station late draws rise with occupancy. Such a rule trades one loss for the other by construction. The routes left are a shorter pair, less game work beside it or an earlier opening for the draw.

MATH.groups[b,f] The L prototype signals after the reference, the solid geometry and the lighting of each eye and after the first eye. Median quiet work at full size is about 2.2, 0.9 and 4.5 ms for the first three groups. With a depth of two, about 5.4 ms of world work can stand before a draw, without any game command. A draw handed over 0.3 ms after the wake with 1 ms of its own has about 6.8 ms to spare. That leaves about 1.4 ms for game commands in between. The lighting group has to be cut before this bound can protect the display at full size.

CODE.request[d,e] The world device asks for relative GPU priority two. The separate headset path asks for seven and returns to five after a failure. These calls use the relative range. The code continues when a request is refused.

SPEC.absolute[g] The same call also accepts an absolute level on Windows 10 and later, marked by bit 30. The documentation describes values 16 to 29 as soft realtime work that preempts lower levels and yields to them periodically. It does not state on that page which privilege is needed or what a refusal looks like.

## Cheapest discriminators

CHECK.probe[a,g] Use a stand-alone program without the game. One device draws a long full-screen load in pieces of known length. A second device times a small draw at relative seven and at absolute sixteen. Record the returned code, the wait distribution and the piece length. If the waits do not differ, drop the priority route. If the call is refused, record the code and drop it for this privilege level.

CHECK.pieces[a,f] In the same program hand over the load at once, in two outstanding pieces and in two outstanding pieces of 1 ms. Openings must appear where the pieces end. If the small draw still begins only near a few fixed places, the driver joins the pieces and a bound on signals cannot help.

MEASURE.clock[a] The comparison needs card and processor times on one scale. In 173,628 recorded jobs of these takes none began on the card before it was issued. The shortest delay of a display draw lies between 0.124 and 0.140 ms in every take. The stored shift is therefore good to about that size here. The calibration asks for engine zero and the card interface does not promise that both counters agree on other hardware. Repeat this test before trusting lateness on another card or after an idle period.

LIMIT.range[a] The records come from one graphics card and driver, one game map and a simulated runtime without a compositor on the card. A physical runtime brings its own urgent work. Raising the priority of a private device must not starve it. Late on the card is a stricter statement than a missed interval in the pacing and is not visible in the player log.

# EXP-04 | What the pacing charges for one world pair
> history | cost sample one in four bias pressure backoff latch doubled span own work quiet share demand amplification removal | EXP-02 EXP-03 XR-12 TIME-01 LAB-01 LIT-02

@a E A001
@b E A002
@c E D093
@e P src/WorldPace.h 7-20,60-67
@f P src/WorldThread.h 667-681
@g P src/StereoGpuTime.h 19-32
@h P src/HeadPace.h 20-46,50-75
@i L src/WorldPace.h 80-117
@j P src/HudExtract.cpp 410-431,497-500
@k B docs/HudWork.md 20-45
@l P tests/LitStereo.h 5382-5425
@m P tests/LabEyes.h 1610-1625

## The rule in the player

CODE.rule[e,f] After each pair the next start is set from a smoothed time between its first and last stamp. Without pressure the time is multiplied by an estimate of the share that belongs to the pair itself. At pressure level two the estimate is ignored and the interval is twice the whole span, not less than four periods minus 1.5 ms and not more than 100 ms. The comment in the source gives the reason. The world shall never take more of the card while the headset is already short.

CODE.latch[h] A missed share above 3% in a two-second window raises the level by one, up to two. A share below 0.5% in enough windows lowers it. At 90 Hz one missed interval in two seconds already exceeds 0.5%. A pause above 500 ms resets the counts and the probation. It does not reset the level.

CODE.sample[f,g] The span comes from one pair in four, or from an overdue one when adaptive size is on. Each sample enters with a weight of 0.3. The pairs between samples keep the older value.

MATH.leverage[e] At level two every millisecond taken out of the span shortens the interval by two. At a fixed level this raises worlds per second without raising occupancy, because the span and the interval fall together. The statement holds between the floor and the cap only.

## What the recordings add

MEASURE.bias[a] At full size the sampled pairs were longer than the unsampled ones in all 20 takes, by 0.7 to 3.4 ms. At 1,821 square the difference was between −0.2 and 0.4 ms. The cause is open. A rhythm of four pairs and the stage stamps that only sampled pairs carry both fit.

MEASURE.demand[a,b,c] In D093 the treated pairs spanned 30.5 ms on average against 26.9 ms in the controls, while the quiet stage work stayed between 14.0 and 14.3 ms in all four takes. The middle start-to-start time went from about 56 to about 68 ms. The world did not become dearer. More ordinary game frames began inside each pair, 2.6 against 2.0, and the rule charged for them.

LIMIT.replay[c,e] A replay on recorded times had predicted a loss near 1% for this change. It held the spacing of the pairs fixed. The spacing depends on the span, and the span on what else runs. A replay of a scheduling change has to carry that dependency or give no rate at all.

CODE.revision[i] The L revision averages the spans of eight consecutive pairs and leaves out the sparse stage stamps. This removes the sampling question. It does not remove foreign work from the span.

## The next step that does not depend on scheduling

PROPOSE.removal[a,b,e,j,k,l,m] Remove work and leave every pacing rule as it is. Two candidates exist. The interface extraction copies and dispatches over the whole game picture whenever it is submitted. A variant in the timing build gave identical bytes in its comparisons and took about 1.0 instead of 1.5 ms in an isolated hardware test. The neutral reference picture takes the width and height of the eye, 3,036 square at full size, and is compared with a game picture of 2,560 × 1,440. Both shorten the pair or the work beside it, so occupancy should not rise at a fixed level. This also helps when a starved card and the pressure rule act together, because it relieves the first and is doubled by the second.

CHECK.stop[a,b] Judge in this order and stop at the first failure. First the output, identical for the extraction and within an agreed picture error for the reference, including pairs of neighbouring poses. Then the direct cost, at least 0.35 ms less for a game frame alone on the card and at least 0.7 ms less for the stages before the first eye. Then the span, at least 1 ms less in both pairs of an A B B A session. Only then scenes per second, with late draws and lost slots not above their controls. If the direct cost falls and the span does not, the leverage above is wrong and both candidates close.

OPEN.sampling[a,g] Draw the gap between samples at random from three, four and five. If the excess of the sampled pairs stays, the stamps cause it. If it vanishes, a rhythm does.

# EXP-05 | Would the cheaper interface scan stay exact
> design | hudblank HudExtract blank cell skip identical bytes ultrawide windows names keyboard minimap disproof acceptance | EXP-04 HUD-01 LAB-01 NEXT-01

@a B src/HudExtract.hlsl 219-259
@b B src/HudExtract.hlsl 390-426
@c B src/HudExtract.hlsl 428-546
@d B tests/HudBlankTests.cpp 60-62,130-160,278-292
@e B src/HudExtract.cpp 455-500
@f B docs/HudWork.md 20-45
@g B src/HudExtract.cpp 113-150

## Why the shortcut is equivalent

CODE.first[a] Both programs already leave the evidence of a 4 by 4 cell at zero when none of its texels differs from the picture beneath by more than the change threshold. The trial also notes whether either pass of names changed any of the sixteen texels.

CODE.skip[b] It leaves the cell before the second loop only if no texel changed, no name changed, the cell is outside the minimap and outside the sheet of letters, and windows are either absent or cover every row of the cell. It still writes depth, the actor bit and an empty statistics cell.

INFER.same[a,b,c] Under these conditions the full path cannot write ink. The name branch uses the same threshold as the note. The window test uses the same limit as the first loop. The remaining change is at most the change threshold, which is below the lower limit for counting a texel, and the evidence that could force an opacity is zero. The dimmer needs fifteen changed texels. This argument uses cells and thresholds only. It contains no width, height or aspect ratio.

## Cases that were asked for

INFER.layers[a,b,c] A control painted between two runs of names reaches the output only where the second run changes a texel. That sets the note and keeps the full path. A control over a nameplate changes the final picture and keeps it as well.

LIMIT.windows[b,e,g] The window comparison is active on every frame with a picture from before the windows, not only while a window is open. The shortcut needs a window layer over the full height. That layer exists up to 5,461 rows, because three such layers have to fit into 16,384. All usual sizes are below it, 3,440 by 1,440 and 5,120 by 1,440 included. A higher picture gets a strip of a third, every cell then takes the full path and only the saving is lost. Pictures above 12,582,912 texels or 8,192 on a side are refused by both programs.

LIMIT.content[b,f] The saving comes from untouched cells. It shrinks with every open window, with a dimmed screen and with crowds of names, and must be measured in such scenes too.

LIMIT.keyboard[e] The keyboard opening of the headset is drawn later by the headset thread and is not an input of this program. It can change what the player sees and cannot change the bytes compared here.

LIMIT.coverage[d,f] The identity test uses synthetic frames at 321 by 273 and at 319 by 265 with a scaled world. The larger 2,560 by 1,440 case belongs to the timing option. No ultrawide size and no recorded game picture is in the test. The argument above does not need them. The claim that it works in the game does.

## What would disprove a general version

CHECK.pair[a,b,c,e] Run both programs on the same live inputs with separate histories and compare the ink, the cells and the memory of every frame byte by byte. One differing byte refutes the shortcut. Cover an inventory across the skill bar, a tooltip over a nameplate, two runs of names, the minimap on and off, a dimmed dialog, a scaled world, 3,440 by 1,440, a width that is no multiple of four and a change of size while playing.

CHECK.compiler[a,c] The two paths compare the same difference in different code. Inspect that the compiled comparisons use the same operations. A fused or reordered operation could move a texel that lies exactly on the threshold. Include frames whose differences sit on the threshold and one step to each side.

CHECK.gain[b,f] The isolated test took 1.48 to 0.94 ms on an empty interface and saved little on a dense fade. If the live gain for a game frame alone on the card is under 0.35 ms with an ordinary interface, close the candidate even though it is exact.

# EXP-06 | Comparing the same interface frame before timing it
> history | blank HUD hudproof early exit witness Mask Names WindowCells VQ HUD-ink equality history scaled veil | EXP-05 EXP-07 EXP-08 LAB-01 FAST-04 CTL-20
@a H tests/HudProof.h 14-77,92-122,138-222
@b H tools/BenchHudProof.py 13-74,75-115
@c H tools/BenchEvidence.py 1-70
@d H docs/HudWork.md 34-58
@e E HUD01

## Two separate propositions

CODE.same[a,b] The comparison takes a live set of HUD inputs and evaluates the two alternatives separately, including independently carried history. Delayed counters are drained before the verdict. The comparison job is not representative of ordinary cost. Its result is equality over the exercised pixels and states. It is never counted as a faster variant.

MEASURE.output[b,e] At the observed 2560 by 1440 desktop size and 1821 square simulated eyes, 128 completed comparisons covered 1,499,463,680 ink texels across the outputs, 58,982,400 cells and 35,760,408 relevant history values. No recorded contradiction or differing element appeared. Four witness frames had 785,357 skipped decisions. Those decisions are a sample, not one addressable skip per source pixel.

LIMIT.contents[b,e] Interface flags and actual visible content must both be counted. Windows was set on 128 frames and Names on 45. WindowCells and NameCells were both zero. The instrument saw veil content. It saw neither the scaled path nor a resume. Never infer that a player name overlapping the inventory was exercised from a positive feature flag. Repeated captures of this unoccupied scene do not answer that question.

CODE.identify[b,c] The reader revalidates the requested plan and closed record, identity strings, restoration, controls, per-take claims, original log prefix, isolated suffix and actual OpenXR extents. An internally consistent local receipt records the originally verified host. It cannot reproduce a vanished executable or provide external attestation. Keep its digest, source revision and worktree digest together.

CHECK.stop[a,b,d,e] Stop immediately on disagreement, stale or missing counters, missing ownership, lost projection or any unknown arm. A different supply of rows requires a new coverage witness, not a relabelled one. The performance decision is separate. Leave the shortcut out of the production path if it does not meet the stated cost threshold.

# EXP-07 | Did blank interface cells buy new worlds?
> history | D096 blank skip GPU HUD ABBA spotlight 3036 age 90 queue overlap | EXP-02 EXP-05 EXP-06 EXP-08 FAST-03
@a E D096
@b H tools/BenchPlan.py 10-23,61-104
@c H tools/BenchScore.py 55-114
@d B tools/BenchReport.py 30-126
@e H docs/HudWork.md 15-46

## Read the two orders separately

MEASURE.scenes[a,b,c,d] Fixed Mode on map 1043, worker, strict 90 Hz, 3036 square eyes, 2560 by 1440 source, scripted glances, A B B A in one live client with simulated views. Use seconds 4 through 29 excluding 29. The two pairs met workload checks for 22 and 25 of 25 seconds. New scenes increased by 0.3450 and 0.4001 per second. Their mean 0.37255 is below the declared floor 0.509253. The median first-display age improved 4.9 ms, below its 9.85 ms floor.

MEASURE.other[a,d] Submissions increased by 1.2 per second and missed refreshes fell 1.34 percentage points on average. The two exposures in each order share a launch. No independent headset sample or user-visible frame count is implied.

LIMIT.proxy[a,c,e] The direct interval estimate was 0.20864 ms saved against a 0.35 ms screen. Enlarging the separation from adjacent overlapping intervals changed the estimated saving to −0.03012 ms. This screen depends on the selected exposure and is not a direct timer on one isolated HUD dispatch. Never pool the 60 percent equality observations with the 100 percent cost run.

CHECK.decision[a,d] Hold the candidate. A repeat with the same workload and more samples of the same weak comparison has low value. A materially different way to skip the work, a different verified mask occupancy or an independently timed shader with enough impact to exceed the scene threshold would justify a new decision.

# EXP-08 | Which game jobs still matter while a world is held?
> history | Q-003 Q-004 HUD cursor pointer names poses foreground age adSample adPose sdBegan game job skip D092 D095 D096 | EXP-02 EXP-09 BUS-11 HIST-14 HUD-04 CTL-10

@a E U092
@b E U095
@c E U096
@d B src/GamePicture.h 5-42
@e B tests/DrawBatch.h 929-934,2271-2272,2491-2499,2790-2796
@f B tests/AnimationCapture.h 413-419,672-698
@g B tests/PoseBlend.h 345-348,402-405,858-868,1114
@h B src/Bridge.cpp 307-335,424-459
@i B src/Session.cpp 914-926,951-976,2163-2173
@j B src/Addon.cpp 1486-1507,1621-1627,2512-2546
@k B src/PointerDepth.h 59-84,99-127
@l B src/HudExtract.cpp 254-270,445-475,490-508

## Count selected worlds and other consumers separately

RECORD.scope[a,b,c] The three U records recheck twelve simulated Fixed Mode takes on map 1043. Each has strict 90 Hz timing, 3,036 square eyes, a 2,560 by 1,440 initial source and scripted glances. The following counts audit coverage across those takes. Compare treatment effects only within each launch.

CODE.span[d,e,j] A game stamp begins at an observed depth-only binding among the early draws and ends at the post boundary. Its CPU issue and finish enclose other work. Full-scene staging and the source timestamps are separate evidence.

MEASURE.join[a,b,c,d,e] Find a unique game CPU interval enclosing both scene begin and seal within 0.002 ms. Across the complete takes 6,590 of 6,626 selected worlds joined. The other 36 lay beyond the stamp boundary. Looking past the scoring window separately preserved 36 scored game jobs whose worlds first appeared after it.

MEASURE.exclusions[a,b,c,e,f] Of 28,554 game jobs issued during scoring, 23,049 had no selected world or full-scene vertex staging and lay between consecutive joined scene IDs. Every one copied actor constants. No whole job survives a rule preserving every such copy.

CODE.actor[f,g] The actor sample clock identifies a goal. Its blended content clock can be older. Using the pair’s goal time for a containment search avoids treating an interpolated time between poses as another captured pose.

MEASURE.goals[a,b,c,g] A displayed goal time fell uniquely inside 4,449 of those 23,049 jobs. This associates clocks. It cannot establish which copied rows reached a visible character.

## A newer hand or name can travel independently

CODE.sample[h,i] A bridge sequence can advance with a camera, a pointer depth tile or a newer HUD layout. The display prepares that overlay separately from the selected worker pair and can update the pointer from live input.

MEASURE.held[a,b,c,h,i] Across six stock takes, 8,573 of 10,767 observed bridge changes occurred while the selected world was unchanged. Each transition counts once even if serials jumped.

MEASURE.cursor[a,b,c,j,k] Within each take, two coverage reports about ten seconds apart recorded 337–1,109 additional pointer-depth prefetches, 335–1,100 retargets and 227–318 corrected camera matches. Early name passes grew by 173–385. These asynchronous samples establish activity without assigning a cursor event to any one game job.

MEASURE.names[c,l] D096 has per-job HUD evidence. All 8,991 candidate jobs dispatched extraction and bound history. Each immediate successor also reported a dispatch and bound history. There were 5,844 name passes and 7,470 accepted layouts, including 349 with labels. Another 1,521 layouts have no correlated result.

LIMIT.safety[a,b,c,l] D092 and D095 lack that direct HUD key. Binding history does not prove a given texel mattered. Unknown layouts cannot establish an empty screen. The zero eligible count says nothing about replaceable commands inside a retained job.

CHECK.reopen[a,b,c] Require a producer ordinal and every pose, bridge, pointer, HUD, history and subsequent picture consumer before considering suppression. Stop if any use remains unresolved or a later image changes.

# EXP-09 | Can earlier completion actually advance the next world?
> history | Q-003 Q-004 Q-005 Q-006 gate slack first overlap completion world age scenes candidate desktop30 workcost hudblank | EXP-02 EXP-04 EXP-08 TIME-01 BUS-09 HIST-17

@a E U092
@b E U095
@c E U096
@d B tools/QueueTiming.py 15-24
@e B tools/StereoCycle.py 23-58
@f B tools/SceneDelivery.py 21-88
@g B src/WorldThread.h 638-641,668-722
@h B src/WorldPace.h 36-55,58-76
@i L src/WorldThread.h 691-704
@j B tools/BenchScore.py 63-110,112-197
@k B tests/PoseBlend.h 345-348,402-405

## Overlap and waiting measure different constraints

RECORD.series[a,b,c,j] Compare 02 against 01, then 03 against 04 within each strict simulated 90 Hz launch. Use the full interval from second four up to second 29. Historical workload checks matched 24 and 24 of 25 seconds for D092, 23 and 25 for D095, 22 and 25 for D096.

MATH.age[a,b,c] Let a be submission time less the selected scene’s start and d the next submission gap in ms. Sum d times the quantity a plus half of d, then divide by total elapsed ms. This weights the held selection continuously through each observed gap. Scanout and the final unobserved hold remain unknown.

MEASURE.overlap[a,b,c,d,e] Subtract each GPU row’s own shift and union the candidate game intervals inside each complete worker span. Include zeros. All 5,615 complete spans had a displayed match. Thirteen partial spans were excluded. Across six stock takes the means span 14.85–18.50 ms per pair, still 11.94–15.19 after trimming 0.8 ms from each end of each merged intersection. Elapsed overlap clears the 1 ms screen but includes idle time and interleaving.

CODE.schedule[f,g,h] The next start needs worker availability and its earliest permitted time. Before the ordinary deadline a builder can still block a start. The measured GPU span, easing and available supply can change the next deadlines.

MATH.bound[f,h] Suppose the prior completion r comes x ms sooner with gate f, job order and other constraints fixed. The advance of the necessary time is max(r,f) minus max(r−x,f). When r precedes f the answer is zero even if x removes all overlapping work.

MEASURE.slack[a,b,c,f] All 2,557 adjacent stock completions preceded the next first gate by at least 5.26 ms. Of these, 2,335 also had positive overlap after completion, request and build before the gate. Build completion may precede future readiness.

## What changed in the two orders

MEASURE.limit[a,k] D092 reduced candidate overlap by 10.36 and 11.39 ms per pair. Weighted world age fell 85.63 and 90.20 ms. Yet p95 blend-clock age at first submission of fresh pairs rose 21.07 and 10.67 ms, and p99 world holds grew 11.46 and 22.11 ms.

MEASURE.charge[b,i] D095 cut age by 63.18 and 71.74 ms while overlap rose 2.28 and fell 0.99 ms. Missed slots increased 7.42 and 8.14 percentage points. Even removing every candidate intersection in the fixed-gate calculation allows only 0.399 and 0.378 ms per pair through that bound across 560 and 563 joined transitions.

MEASURE.blank[c] D096 cut age by 5.68 and 5.03 ms. Worker spacing fell 1.15 and 1.28 ms while new worlds rose 0.345 and 0.400 per second. The saved verdict remained inconclusive.

INFER.units[a,b,c,h] At 17 worlds per second, shortening each effective world cycle by 1 ms yields about 0.294 more worlds per second. A game job has a different denominator. No universal conversion from desktop work follows.

CHECK.next[a,b,c,g] Isolate a retained job’s replaceable work and measure whether the sampled charge or another downstream constraint actually changes. Stop on worse holds, actor age, coverage or display deadlines.

# EXP-10 | A fast middle can hide more missed worlds
> history | desktop30 D092 D092I scheduling fps sustained fresh first-use latency long holds desktop22 | EXP-02 TIME-01 FAST-03 FAST-08

@a E D092
@b E D092I
@c B tools/BenchScore.py 96-113,134-167
@d T2 tools/BenchOrbit.py 77-121,159-199
@e T2 src/Addon.cpp 2570-2606
@f T2 src/CardTime.h 437-447
@g T2 tests/MotionAuditRun.h 264-277,305-318,559-569
@h E TCLK01

## Which interval was exposed

RECORD.comparator[a,b,c] D092 is the strict 90 Hz Fixed diagnostic at 3,036 square per simulated eye with prescribed glances. Arm A has no delay setting. Arm B requests a 30 ms period partway through the take. Keep the original 4 to 29 second result for the original comparison. D092I rechecks the narrower 8 to 26 second interior on those exact receipts. The earlier receipt lacks a later desktop-unchanged field. Do not retrofit a modern pass.

MEASURE.samples[b] In chronological order A1, B1, B2, A2, submissions per second were 82.154, 85.439, 85.270, 81.767. Distinct scene changes per second were 17.354, 20.692, 20.872, 17.299. Median capture to first submit in milliseconds was 191.710, 96.959, 94.062, 193.000. The two treatments reached a new world sooner and more often in this window.

MEASURE.counterexample[b,d] The same four intervals held a single scene for over 83 ms on 0, 16, 14 and 0 occasions. Longest observed intervals were 78.375, 111.305, 111.271 and 78.166 ms. The observer clips each edge of the window. A clipped hold exceeding the threshold proves at least that much delay. A shorter one cannot bound an unseen continuation. No trailing partial hold crossed the threshold in this case.

MATH.distance[a,b,c,d] Differences of the two arm means in the interior give +3.4555 scene changes per second and +3.394 submissions per second. At 90 Hz eight requested display intervals occupy about 88.89 ms. A strict greater-than 83 ms screen differs slightly from the original greater-than-or-equal-to 7.5 periods. Keep both definitions and name the denominator. A headset submission may reuse a world, a pair or both.

## Reopening the mechanism

CODE.setting[e,f,g] The limit column is the requested period at issue. The actual delay also requires an active run, a suitable in-world view, an unpaused map and positive time left in the period. The test can set a period and never sleep when a job is slow. A control with the same observed timing can collapse the contrast.

CODE.separation[d,g] T2 adds an optional 22 ms simulator comparator. Both arms record the same camera events. Require at least 100 intervening source intervals in the interior, first and last issues within 100 ms of the edges, no step over 250 ms, at least 95 percent of treatment steps in 20 to 24 ms and at most 5 percent in controls. If pressure cannot be distinguished or a control exceeds three long holds, leave the queue question unresolved. If either treatment exceeds three with usable controls, reject it.

LIMIT.answer[a,b,h] The narrower comparison is exploratory. It supplies no new hardware, map or physical-headset replication. D092 rules out general adoption of a fixed delay despite its faster average. T2 is an offline checked measuring route. No live T2 trial underlies this chapter. No fixed delay entered the player.

CHECK.alternative[d,e,g,h] Exhaust event replay before another live comparison. A credible controller must protect the next eligible source at the same time as protecting the display. Reject a proposal that simply shifts lateness onto actors, peripheral coverage, controls or long holds. Record actual job intervals, both orders, first use, tail, emitted poses, projection continuity and workload at the same conditions.
