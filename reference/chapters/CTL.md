# CTL-01 | Who can steer the game camera on this frame?
> player | steering focus Mumble gameplay progress age permissions | CTL-02 CTL-03 HUD-01 LIFE-01 XR-04 IO-14 SRC-06
@a P CMakeLists.txt 173-193
@b P src/Addon.cpp 485-495,802-806,1324-1346,1353-1394
@c P tests/LabControl.h 169-173,868-889
@d P tests/LabEyes.h 187-198
@e P src/CameraDrive.h 13-24
@f P tests/LabHeadInput.h 82-117,279-313,458-518,1020-1027
@g P src/MumbleUi.h 5-14
@h P src/DragAxis.h 162-180,2801-2837

## Follow the live branch

CODE.build[a,b,f] GW2VRCore gets GW2VR_LAB through gw2vr_renderer as well as GW2VR_PLAYER_RELEASE. Its shared renderer includes the tests directory. Start in Addon capture, follow labControl.steer into HeadInputFor.tick, and take follow when automatic is set. The sticky and manually initiated calibration branches have different admission rules.

CODE.request[b,c] The add-on sets lockHeading and desk together and enables automatic aim on a walking restart. Walking requires captures, continuous auto-refresh and show, excluding closed, merged and walkPacket states. The separate currentPair predicate checks that the view is open, showing and unpaused with shown strictly greater than mapThrough. These predicates answer different questions.

CODE.route[b,h] In ordinary gameplay the candidate window requires immersive capture, walking with avatar follow, a recent world under 400 ms old, a swap chain and a reason to arm the mouse route. Text input can disqualify it. A sheet can separately claim the window for desktop interaction. Active checks foreground, unswapped buttons and a renewable deadline of 400 ms.

CODE.feedback[b,c,d,e] Steering checks projected output, heading lock, desk mode, continuity, a current pair, avatar state, finite observer yaw, turn memory and live refresh. A blocking menu or paused map takes precedence in steer. For automatic control, progressAge rejects missing or future progress, progress older than 250 ms or scene age above 650 ms. The latest world callback must be younger than 150 ms.

INFER.clocks[c,d,e] When available, displayedAgeMs replaces ageMs. The 250 ms clamp for automatic prediction happens after testing the original age. A 400 ms old scene with progress 100 ms ago can pass this test. A 200 ms old scene with no progress timestamp fails. Neither example guarantees recent world callbacks.

## Recheck at the input consumer

CODE.context[f,g] The game window must still own focus. Swapped buttons, text entry, Escape and captured mouse input can intervene. Mumble sampling requires gameplay, matching process, stable nonzero tick, map ID and usable avatar and camera directions. Each vector must have length within 0.025 of unity and horizontal magnitude above 0.1.

CODE.flags[f,g] Map bit 1, missing focus bit 8 and text bit 32 block the reading in that order. Competitive bit 16, combat bit 64, map type and mount have extra restrictions on the manual calibration path. Applying those same restrictions to automatic tracking would misdiagnose a stopped turn.

CHECK.split[b,c,e,f] Hold projection, Mumble and pose valid. Independently advance world age through 149 and 150 ms, progress through 250 and 251 ms, then scene age through 650 and 651 ms. Record the first reason plus focus. Background can supersede a world reason. A change in visual tracking alone cannot identify which input gate opened.

# CTL-02 | Which head sample survives recenter or tracking loss?
> player | head pose ticket epoch sequence velocity prediction stale tracking | CTL-01 CTL-04 XR-05 OXR-08
@a P src/Session.cpp 762-779,905-929,1788-1805,1962-1967
@b P src/HeadSample.h 10-58,61-99,100-121
@c P tests/LabHeadInput.h 351-369,519-524,560-608
@d P tests/HeadSampleTests.cpp 26-45,46-87

## Separate time, identity and coordinate frame

CODE.locate[a] The renderer asks for VIEW relative to LOCAL at the eye prediction time. Eye orientations can differ. The head query requires both tracked bits in view state, successful location, and position and orientation each valid and tracked on the returned space. A failed optional query invalidates input. This function returns without throwing away the eye images itself.

CODE.clocks[a,b] GetTickCount64 supplies the acquisition stamp in milliseconds before the call. The prediction timestamp travels as displayTimeNs. The first clock bounds age on the game thread. Differences in the second supply velocity intervals. Subtracting the two as absolute values has no defined meaning in this code.

CODE.ticket[a,b] A disabled feed returns ticket zero. Changes of enabled state and invalidation clear data and advance the ticket. Publication rechecks the nonzero token under a mutex after calculating the candidate. A locate already running when the session recenters can complete without its result being accepted.

CODE.continuity[b] An enable transition advances the epoch. Clearing an already invalid sample without such a transition need not advance it. Every valid publication increments a separate sequence, even with the same millisecond stamp. Compare epoch for continuity and sequence for new data. A stale ticket and a stale pose are distinct failure cases.

CODE.orientation[b] Squared quaternion norm must differ from one by less than 0.002. The code normalizes, removes anchor yaw and retains roll. It derives yaw and pitch in radians, positive left and up. Horizontal forward magnitude at most 0.0001 rejects a direction too near the pole for a stable heading.

## Rate and age failures have different effects

CODE.velocity[b] Computing a rate requires increasing positive prediction time, acquisition gap under 60 ms, prediction interval from 3 to 45 ms and both pitch magnitudes below 1.35 radians. Yaw wraps across a full turn. Rates over 10 rad/s yaw or 8 rad/s pitch fail the rate check while the orientation may remain valid.

CODE.filter[b] Once a prior rate exists, each axis uses a weighted average of the old rate and new difference quotient. Old weight is 8 ms at a reversal or when speed falls below half, otherwise 22 ms. New weight equals the prediction interval.

CODE.consumer[c] Automatic follow rejects a future stamp and poses older than 85 ms. For a forward game tick after a gap above 125 through 265 ms, fresh tracking can permit resetting the estimator inside the orbit. A longer stall or backward tick disengages. A stopped coupling guard can leave sampling enabled for the pointer.

CHECK.race[a,b,d] Save a ticket, invalidate before publication and attempt to reuse it. Then publish two fresh orientations with the same uptime and advancing prediction times. Expect rejection, then two distinct sequences. Repeat the prediction timestamp on a third publication. A retained velocity across that repeat would contradict the feed tests and the rate predicate.

# CTL-03 | How a clear pixel becomes a free-look drag
> player | free-look pixel patch orbit acquisition click capture retry | CTL-01 CTL-04 CTL-05 HUD-01 IO-17 OS-08
@a P tests/LabHeadInput.h 415-424,723-780,781-825,919-928
@b P src/Addon.cpp 1845-1876,2120-2131
@c P src/Bridge.cpp 70-84,211-239,240-263,264-296
@d P src/OrbitSites.h 5-35
@e P src/DragAxis.h 1510-1540,1828-1859,1860-1901
@f P tests/LabHeadInput.h 375-394,449-457,458-472,880-883

## Spend permission once

CODE.error[a] At rest, both absolute errors below 0.026 rad yaw and 0.052 rad pitch permit staying aligned. A valid rate growing that error above 0.8 rad/s yaw or 0.65 rad/s pitch in magnitude reduces the corresponding threshold to 0.009 or 0.018 rad. Gripping or preparing a moving grip can bypass alignment.

CODE.guard[a,b,f] A new ungripped start waits for game menus and protected skill taps. The controller requests clear pixels. Addon can obtain them from a same-frame Settings probe on the same window or inspect the back buffer directly. Patch consumes the request, waits 55 ms after a negative result and allows one immediate second steering pass on success. Follow consumes the result at entry.

CODE.resources[c] The comparison requires pending world data, common device and two single-slice, single-mip, single-sample textures at least 480 by 320. Only recognized RGBA8 or BGRA8 variants qualify. Neither dimension may differ by more than a factor of two. Failure to create, stage or map the comparison data can look exactly like an occupied screen.

CODE.pixels[c,d] With an offset destination the test examines 21 sites around center. It compares a 48 by 16 back-buffer tile to the corresponding world patch, reconstructing bilinear samples when scaled and accounting for swapped red and blue. More than three byte levels of difference in any RGB channel marks one pixel. At most four changed pixels qualify.

LIMIT.readback[c,d] Copy regions are stacked before two blocking Map calls. This is a possible game-thread wait even during a failed start. Matching RGB does not prove the area is clickable. An invisible hit target can pass. A post-effect changing unrelated pixels can reject the entire grid.

## Observe the queue and the response separately

CODE.queue[a,e] The initial command requests a five-unit horizontal or vertical displacement. A wake-up carries an epoch. Queued data holds the displacement. Delivery rechecks active window, client bounds, site membership, deadline, buttons and cursor. It reserves a follow-up move before returning a left press displaced 14 client pixels horizontally from the selected center.

CODE.retry[a,d,e] With an owned visible cursor, a missing capture can repeat the endpoint at 45 and 95 ms inside the original 135 ms budget. Neither repeat adds a press. A timed-out visible site can be marked missed. Selection prefers the first clear untried bit and recycles rejected sites when none of the clear ones remain untried.

CODE.feedback[a,f] Once the cursor hides, feedback starts at measured game angles. Subsequent motion uses tagged relative input. Lack of response more than 210 ms after the first send triggers recovery. Misses can increase the retry interval to 2400 ms. Handoffs and recent grips get shorter early retries.

CHECK.isolate[a,c,d,e] Simulate all sites blocked except one with four changed pixels, then change a fifth. Verify selection and absence of a queued press on the second case. Separately keep a qualifying site but leave the cursor visible. A repeat that increments press count or shifts the original deadline would isolate an acquisition defect.

# CTL-04 | Camera prediction and gain learning during a hold
> player | CameraDrive prediction calibration gain counts damping delay | CTL-02 CTL-03 CTL-07 CTL-08 TIME-01 IO-15
@a P tests/LabHeadInput.h 256-261,395-401,803-825,849-857
@b P src/CameraDrive.h 425-446,454-500,501-557,563-594
@c P src/CameraDrive.h 155-198,230-257,258-318
@d P src/CameraDrive.h 350-385,390-418
@e P src/HeadCalibration.h 8-43
@f P tests/LabHeadInput.h 448-457,880-928
@g P src/CameraDrive.h 36-62,64-100

## Track what the command is trying to match

CODE.units[a,b] The automatic path starts from measured game yaw and pitch after capture. The fallback 0.15 degrees per count on each axis converts to signed radians per count, negative X and normally negative Y. Stored measured gains can override either axis. Start accepts absolute scales from 0.0001 through 0.009 radians per count and requires fresh tracking.

CODE.duplicate[b] Update rejects a changed tracking epoch, stale pose, changed origin beyond the allowed tolerance, invalid age or broken camera clock. A repeated game tick yields no new move. A new game tick with an unchanged head sequence can still account for camera travel against outstanding commands with zero command limit.

CODE.foreign[a,b] In the opening samples, up to three unexplained movements can be excluded while samples is at most four, provided yaw stays within 22 degrees and pitch within 18. The caller marks this travel as stray. Outside that allowance unexpected motion breaks the drive. Mere rotation after a drag starts is weak calibration evidence.

CODE.horizon[b,g] The filtered path smooths capture delay capped at 160 ms and acquisition age capped at 35 ms. Initial trend lead has an 11 degree bound. With valid rates, interval and learned horizontal timing, the advanced horizon can reach 230 ms. Its yaw bound tops out at 38 degrees, tilt at 13. Desk-rate compensation adds a separate term bounded by 20 degrees.

CODE.target[b] Framing offsets enter after prediction. The pitch target clamps to minus 60 through plus 55 degrees. Nominal step limits use 250 degrees/s yaw and 150 degrees/s pitch. Filtered, sufficiently large, supported yaw errors can use 460 or 570 degrees/s. Reported lastError excludes the lead and pan terms.

## Distinguish feedback from calibration

CODE.models[c] Per-axis estimation tries elapsed-time smoothing and fits response against prior motion and recent command history. The discrete response fit tests delays zero through two. A longer travel fit requires at least 32 contributing observations and sufficient energy. Candidate gains are range checked at 0.02 through 0.50 degrees per count.

MATH.command[b,d] The residual equals error minus 0.9 times the sum of pending and coasting. The step uses 78 percent of that residual, limited by time and remaining angular budget. Below 0.25 degrees of residual the output is zero. A command cannot exceed 48 counts per axis. Seven unconfirmed steps can stop following.

CODE.learn[a,e,f] Answered means over 0.18 degrees on either axis after stray removal. Durable estimates within this controller can come from ten or more clean responding samples or a quiet release. The release requires 200 ms settled, feedback within 125 ms and signed travel of at least 25 degrees yaw or 12 pitch on the corresponding axis. Restarting automatic aim clears settledGain.

CHECK.test[b,d,e,f] Feed identical commands to a mock camera with one-frame delay, then two, then no motion. Inspect recent, pending, responded, delay and failure independently. Repeat one head sequence across two advancing game ticks. A second new move from the duplicate, a settled gain from the unresponsive axis, or indefinite unconfirmed accumulation would be distinct defects.

# CTL-05 | A right press can still be a click after motion
> player | button press drag tap right left raw cursor jitter menu | CTL-03 CTL-06 CTL-07 CTL-11 HUD-01 IO-11 IO-17
@a P src/DragAxis.h 1090-1128,1153-1218,1260-1324,1328-1344
@b P src/DragAxis.h 1545-1583,1603-1677,1681-1706
@c P src/DragAxis.h 347-368,609-676,2498-2520,2540-2559
@d P src/DragAxis.h 22-66,1707-1726,2621-2651,2717-2747
@e P src/DragAxis.h 2412-2445,2456-2476,2780-2795
@f P tests/RightClickTests.cpp 138-203,208-239,316-327,560-575

## The press is provisional

CODE.order[b,e] The message hook gives the desktop surface and Settings widget a chance before the world path. A sheet can exit early. On applicable right-down, splitMessage tries to reserve the original event. If reservation fails the usual branch leaves a native press. A hand to the side on a desktop surface has separate retention logic.

CODE.lease[a] A renewed grip permit lasts 110 ms. Receiving can tolerate a further 150 ms, while holding requires a current permit and physical right-button state. The window must be isolated from conflicting buttons, modifiers and active Settings input. Shift alone is permitted. A pending pick, a physical left press or an unrelated hidden cursor can defeat acquisition.

CODE.motion[a,d] The grip can collect relative travel for the same window and device up to 50 ms before the message. It accumulates signed X for steering and absolute X plus absolute Y for distance. The admitted branch strips raw right edges and zeros relative displacement before the game consumes the packet. A return stroke can cancel the requested angle while increasing measured travel.

CODE.thresholds[a,b] World travel above three counts can set drag. With a valid hold, motion or 120 ms can confirm steering on world or near text. A true panel requires motion above its 48-count slack. The visible, untagged cursor fallback instead checks maximum displacement from the down point against half slack under its own conditions.

## Classify release separately

CODE.tap[a,b] For short holds within slack, tap returns true before comparing the turn counter. Slack is eight for the world and 48 for panels including nearby text. The initial interval is strictly below 220 ms, extended to 600 ms for a panel away from text. The release still requires isolation and an available delivery path.

CODE.long[a,b] After that shortcut, an intervening turn rejects the tap. A panel away from text allows travel within slack regardless of duration. World holds require at most three counts and less than 1500 ms. Near text uses the same duration cap and panel slack. A reserved right plus left chord can instead return both presses to native handling.

CODE.left[c] A qualifying left press can acquire a 180 ms anchor. Both client axes within three pixels count as close. Raw travel for a world left press uses accumulated signed deltas before declaring a drag. Drag clears the anchor. A close release still matching generation, epoch and mode can retain the click for 100 ms.

CODE.level[d,e] Level turning separately zeroes vertical displacement in eligible relative raw records while a camera button remains down and the cursor is hidden. The message route can center Y on mouse moves. A stationary press inside the small click radius is exempt on that route. Absolute raw movement is excluded from the relative filter.

CHECK.matrix[a,b,f] Compare five counts of wobble on the world at 80 and 300 ms with no intervening turn. Then use 20 counts for three seconds on a solid panel and beside thin text. Expect click, rejection, click, rejection. Inspect paired edges, coordinates, hover order and remaining reservations. A drag flag alone cannot decide these cases.

# CTL-06 | WASD, head look and turning the character
> player | WASD strafe arrowTurn grip SplitTurn sensitivity movement facing | CTL-04 CTL-05 CTL-07 CTL-08 IO-16 USER-09
@a P src/Settings.h 56-61
@b P src/VrMenu.cpp 720-731
@c P tests/LabHeadInput.h 47-63,230-249,407-413,640-695
@d P src/SplitTurn.h 13-50,52-131,136-175
@e P src/DragAxis.h 1207-1259,1305-1323,2717-2727
@f P tests/LabHeadInput.h 199-228,258-261,707-720,895-904
@g P tests/StrafeTests.cpp 75-88,489-505,680-696
@h P tests/LabControl.h 41-53

## Three directions move independently

CODE.binding[a,b,e] The default arrowTurn is false. Look around freely while strafing requires Turn Left and Turn Right on the respective arrow keys and A and D bound to strafe in GW2. The emitter sends arrow down and up messages. The option cannot establish that the game has the expected bindings.

CODE.roles[c,d,f,h] A right grip supplies signed mouse travel for desk rotation. SplitTurn sees body heading and desk direction. Head yaw goes into source-camera control and separate trace measurements. Manual travel detection also observes W, A, S, D, right hold and drag. That observation is independent of which game actions those keys invoke.

MATH.counts[b,c,d,f] The independent turn scale is 0.22 degrees per count times the percentage, clamped by the caller to 25 through 200 percent. Stroke angle reverses X sign. At 100 percent, plus 50 counts asks for minus 11 degrees. During a grip the source-camera sensitivity estimate cannot change that request.

CODE.before[c,e] Motion is drained once and expires after 250 ms. While picking, the stroke expression skips the drain. Before the owned free camera is hidden, cumulative unobserved desk advance clamps to plus or minus 30 degrees. The hand can move the view before the game can accept a turn key.

## Account for the body response

CODE.permission[c,e] Issuing a turn during the grip requires confirmation, the current grip ID, hidden owned orbit, no pending release and neither physical arrow held. A separate finish path can run for less than 1.6 seconds after release if isolated with the free camera still held. Releasing an emitted direction avoids forcing up a physically held arrow.

CODE.response[d] The model starts at 70 ms lag, 120 degrees/s and a 4.8 degree tap. It estimates lag from a clean response and speed after over 110 ms of continuing response. Wrapped desk-minus-body error is corrected for predicted travel already in flight. Beyond 150 degrees the preferred stroke direction can disambiguate the wrap.

CODE.stop[d] Ordinary release requires about 40 ms down and sufficiently little remaining demand. More than 300 ms without response releases and blocks with a 500 ms retry timer. A fresh stroke can shorten this wait. A backward timestamp or gap above 265 ms halts the state. Following includes a post-release interval of lag plus 120 ms.

LIMIT.trace[d,f] Split grip summarizes at least three samples. Free look during right hold requires at least twelve unsteered samples, at least ten degrees of head sweep and over half a metre of lateral or forward displacement. Lateral and forward integrate relative to the initial body heading, excluding individual jumps of two metres or more.

CHECK.compare[b,d,e,g] In a simulated straight strafe with desk initially aligned, vary head yaw alone, then replay the identical right stroke under opposite head sweeps. Check for zero unwanted turn commands in the first case and equal body commands in the second. If arrows are emitted correctly yet movement differs in play, verify the actual game bindings separately.

# CTL-07 | Detecting accidental body turns and sharing left drag
> player | safety coupling body guard recovery free-look left drag | CTL-01 CTL-04 CTL-05 CTL-06 IO-15
@a P src/HeadResponse.h 10-85,93-118
@b P tests/LabHeadInput.h 148-166,318-350,505-562,635-640
@c P tests/LabHeadInput.h 681-693,826-849,919-928
@d P src/DragAxis.h 1353-1374,1380-1433,2737-2746,2780-2790
@e P src/LeftTurn.h 9-27,45-104
@f P src/Addon.cpp 531-540
@g P tests/LabHeadInput.h 92-99,448-457

## Decide whether the game is honoring free look

CODE.watch[a,c] A sent yaw command arms observation. The check unwraps body rotation to degrees from consecutive Mumble headings. A gap above 250 ms since the last command ends the watch. Intentional body-following steps restart the baseline. The physical hand total supplied to this frame precedes its new stroke because the observed body sample already exists.

MATH.link[a] For motion to count as linked, camera and body must have the same sign. Same-direction physical hand magnitude is subtracted from each. The remaining absolute camera motion must reach six degrees and body motion eight. A 12 degree camera turn and ten degree body turn qualify with two degrees of matching hand travel but fail with three.

CODE.windows[a] The recent baseline rotates at 125 ms and the quick test permits up to 250 ms. A quick match differing by over four degrees is ambiguous. The slower test resets its baseline when camera and body diverge by over three degrees. A separate proof recognizes at least 15 degrees of camera motion with body and hand changes held within one degree.

CODE.recheck[a,b,c] From Normal, prior independence, ambiguity or a short-window warning while mounted earns a 200 ms quiet period and a move to Verifying. A qualifying new proof can restore Normal. Another warning while verifying, or a first warning without those mitigating conditions, stops the controller. During quiet the controller discards accumulated mouse intent.

## What can recover control

CODE.proof[b,f,g] While stopped, a native physical left free look can provide evidence without a synthetic test. It requires at least three advancing ticks and at least 15 degrees of camera change. Gaps over 100 ms, changed map, backward tick or body drift over one degree reset that evidence. This moves to Verifying. Recenter separately reinitializes automatic aim when selected.

CODE.left[b,d,g] Sharing a real left drag requires level mode, an armed controller, an eligible native hidden drag and the same map. The left gesture has its own ID. Horizontal counts expire after 88 ms and an approved correction has an 85 ms lease. The raw consumer verifies that the permission and current gesture still match.

CODE.gain[e] With no learned X gain and an aligned head, LeftTurn can accumulate a baseline motion sample. A measured ratio requires at least 48 net counts, at least 75 percent of total travel and a sane negative gain. Otherwise it can use the supplied fallback. The correction adds real X to modeled pending travel to avoid attributing the whole response to the headset.

LIMIT.pause[b,e] A motion estimate already established can continue updating desk intent while tracking is stale. Synthetic correction is interrupted. Coupling blocks sharing for that gesture. A readable pose or moving desk is therefore insufficient evidence of resumed automatic control.

CHECK.provoke[a,b,c,e] Feed the guard first an independent sweep, then a linked burst, then another linked burst before new independent proof. Check state, suppression interval, motion drain and release. Repeat with identical body motion during intentional following. A false alarm confined to that repeat points to the hand or baseline accounting.

# CTL-08 | Fixed and Orbit share heading but move different origins
> player | Fixed Orbit desk yaw seat observer heading optics framing | CTL-04 CTL-06 CTL-09 CTL-10 CTL-14 EYE-02 NAT-06 USER-15
@a P src/Addon.cpp 485-494,1882-1897,2204-2229
@b P src/DeskTurn.h 8-53
@c P src/Bridge.cpp 298-322
@d P tests/LabEyes.h 735-751,1252-1306,1438-1446,1532-1542
@e P tests/WalkAnchor.h 40-48,173-198,211-227,469-523
@f P tests/WalkAnchor.h 267-301,331-345,375-394,445-460
@g P src/StereoFraming.h 32-63,69-103,113-146
@h P tests/LabHeadInput.h 425-432,723-735,843-852
@i P tests/WalkAnchorTests.cpp 847-879,1178-1195,1531-1551
@j P src/Session.cpp 1235-1245

## Establish the seat before adding head motion

CODE.select[a,d] Selecting Orbit writes cameraOrigin 2, Fixed writes 0. Entering Depth takes a separate branch. At pair preparation the renderer asks whether character follow is available, chooses a desk heading and samples the observer. A pending start or interrupted world affects heading independently of the selected origin.

CODE.heading[a,b,h] DeskTurn.mode returns Disabled when the driving conditions fail. A captured grip, shared left drag or tracked hold without native turning selects FreeLook. Otherwise Relative follows changes in game yaw. A settling camera can continue holding heading after active head motion stops. Suspend forgets the previous sample, while reset also forgets desk yaw.

MATH.turn[b,c] Horizontal game front becomes minus atan2 of X and Z, provided horizontal length exceeds 0.05 and is at most 1.025. Confirmed desk rotation is accumulated before sampling. Relative adds actual minus previous yaw modulo a turn. A FreeLook preview can offset the returned angle without committing it to stored yaw.

CODE.order[c] Bridge.publish records tracking under poseLock before trying to take its shared packet lock. A skipped texture publish can coexist with a newer tracked desk direction. Missing world data removes the current front from present. A missing front returns an unset angle even if a suspended desk still remembers yaw.

CODE.feet[d,e] WalkAvatar rejects absent Mumble or camera, a map picture and feet over 42 m from the game camera. WalkFollow can use newer feet for a captured scene in the same generation. The permitted displacement grows as 0.5 m plus 0.04 m per millisecond, capped at 8 m. A stale or unreasonable update can leave the captured avatar in use.

## Explain translation and camera bias

CODE.fixed[d,e,f] Fixed begins with a provisional seat 2.8 m back and 1.9 m high in the desk frame. SeatFit attempts to replace it using the zoom sample and optics. Its return value is ignored at this call. A separate obstruction check can shorten the result. The eye transform rotates into the source frame and applies local translation.

CODE.orbit[d,e,f,j] Orbit starts from the game position or an accepted recent camera position. It uses a matching arm or reconstructs one from the captured camera. The two eye orientations determine a combined horizontal direction and pitch. Reach must exceed 0.05 m. Combined horizontal magnitude at most 0.10 rejects the pivot, and below 0.50 the result blends back toward the prior position.

CODE.framing[d,f,g,h] The framing estimator uses the Fixed seat, game lens and stereo field. Available angular budget is half the game vertical field minus 25 degrees clamped to zero through ten. A sweep can reserve extra yaw up to eight degrees subject to a trailing-edge coverage test. This changes source aim. It does not redefine the requested head orientation.

CHECK.different[d,f,i] With feet, zoom, obstruction and desk fixed, rotate only the headset. Compare the observer position before individual eye translation. Fixed should remain anchored. A valid long Orbit should trace an arc. Repeat near the pole and with a zero arm before treating a rejected pivot as a tracking failure.

# CTL-09 | Wheel evidence, fitted range and wall clearance
> player | Fixed zoom wheel collision reach boom seat smoothing | CTL-08 CTL-10 LIFE-01 IO-15 USER-15
@a P src/DragAxis.h 2430-2437,2683-2691
@b P src/Addon.cpp 1415-1441
@c P tests/LabControl.h 175-210,755-762
@d P src/WheelZoom.h 10-24,30-68,73-93
@e P tests/WalkAnchor.h 352-417,418-460
@f P tests/LabEyes.h 1258-1306
@g P tests/BoomProbe.h 48-80,82-106
@h P tests/BoomClearance.h 11-31,144-162,191-241,245-265
@i P tests/WalkAnchorTests.cpp 254-298,311-349,695-742
@j P src/Settings.h 49-61
@k P src/VrMenu.cpp 540-552
@l P src/Settings.cpp 35-37,56-60,201-204

## Treat the wheel as evidence of intent

CODE.event[a,b,c] Eligible vertical wheel messages and foreground raw wheel records set a timestamp. Addon exchanges the value once and calls updateZoom for origin zero. The controller consumes its orbit sample separately. There is no multiplication by wheel delta here. Multiple notches before the exchange can count as one scroll frame.

MATH.arm[c,d] Let flat be the horizontal length of the unit game front. Project camera minus avatar onto the negative horizontal front and divide by flat squared to recover arm reach. Rise equals vertical separation plus reach times front Y. Reject flat at most 0.05, reach below minus 0.25 m or combined reach, rise and side length above 42 m.

CODE.context[b,c] Eligibility requires projected nonsheet input without ImGui mouse or text capture, active window, walking, current pair, valid world and game input. A focus-pending wheel can survive up to 150 ms for reentry. A changed world resets zoom. A mount change pauses it. Losing geometry or disabling Fixed clears the published target.

CODE.gesture[d] The first valid orbit seeds the target. Later changes require a wheel at most 200 ms old when admitted. The gesture expires after 700 ms overall, 225 ms before movement or 145 ms since movement. Gaps above 250 ms pause sampling. A pause cancels the gesture and retains the target.

CODE.direction[d] The difference from target must reach the larger of 0.025 m and 0.3 percent of target reach. Before movement, the first qualifying direction is saved for confirmation. A second agreeing sample can change the target. A brief camera collision alone can leave it unchanged.

## Follow the target all the way to the eyes

MATH.smoothing[d,f] Per-pair smoothing uses a fraction of one minus exp of negative elapsed milliseconds divided by 42. Reach, rise and side converge separately. Duplicate times spend no further step. A backward timestamp or gap above 250 ms snaps to target.

CODE.range[e,j,k,l] Match GW2 zoom controls the fullZoom blend. Legacy wheelZoom remains in the stored fields for rollback. Origin one normalizes to Fixed with wheel control. The compact fit reserves 0.20 m, limits requested setback to 18 m and floors base setback at 0.85 m. The full-range blend fades in between three and five metres of reach. Continuous option changes move the blend parameter over 400 ms.

CODE.obstacle[f,g,h] The Fixed boom probe requests a 65 by 65 depth image for a changed path or eligible new scene after 72 ms, subject to an outstanding request. It polls without flushing, then attempts a nonwaiting read for matching data within 240 ms. The field rejects age above 340 ms. Five qualifying hits can set range using the fifth closest minus 0.70 m, floored at 1.8 m.

CODE.release[g,h] Contact filtering precedes the final limit. A tighter accepted limit holds against expansion for 380 ms. With no sample for over 900 ms the limit can reopen. Extension advances at 0.0027 m per millisecond with elapsed step capped at 50 ms. Probe failure can return without shortening.

CHECK.split[b,d,f,i] Compare the logged game reach, wheel target, fitted back and fitted height. Test an isolated clipped sample, sustained wheel movement, duplicate pair time and return from a map. Changed native reach with steady target, changed target with easing and a fitted seat shortened by contact are three different outcomes.

# CTL-10 | From eye midpoint to a depth-corrected game pixel
> player | PointerRig ray depth patch projection avatar registration | CTL-08 CTL-11 CTL-13 SRC-05 NAT-05
@a P src/Addon.cpp 313-352,1792-1820,1829-1844,2447-2474
@b P src/PointerRig.h 10-64,94-112
@c P src/PointerProjection.h 8-47,108-149,157-194,200-215
@d P src/PointerAim.h 105-144,149-189,205-243,270-315
@e P src/PointerDepth.h 13-49,50-98,101-167,172-245
@f P src/PointerPatch.h 30-52,68-88
@g P src/PointerField.h 9-15
@h P src/Session.cpp 951-976,1233-1275

## Construct one common ray

CODE.rig[b,h] PointerRig starts from a tracked pose, ordinary left and right eyes, desk heading, seat and feet. The arm is seat minus avatar. Origin adds the rotated eye midpoint with OpenXR Z reversed. Keeping arm and origin separate allows room-scale translation without interpreting that movement as a new zoom setting.

CODE.identity[a,b] The game-side reader checks a valid current pose and a rig no older than 120 ms with matching bridge generation, tracking epoch and Orbit flag. It also needs an active registered window, pending depth, locked desk, current walking pair and no turn. A projected frame can therefore have no registered game pixel.

CODE.lens[b,c,d] The common frustum takes the tighter angular bound of each eye on each side. Each magnitude must be strictly between 0.20 and 1.52 radians. It subtracts 0.025 radians before taking tangents. The desk lens caps horizontal tangent at 88 percent of the smaller common side. A fresh mapping starts at inverse range 1/20 per metre.

CODE.direction[c,d,h] A valid UI placement supplies a curved surface point for direction even before deciding whether that pixel is interactive. Otherwise the ray uses the desk lens. Edge compression starts at a normalized side ratio of 0.97 with the panel and 0.75 without. The projection then seeks a usable desktop contact within the finite game frustum.

## A patch belongs to the draw that produced it

CODE.prefetch[a,e,f] At WORLD_FINISHED the add-on obtains feet, records world resources and can prefetch a patch for the previous hand. Three staging slots accept single-sample R32_FLOAT depth. Each can hold up to 512 by 800 values. Matching device, registration ticket and a new pixel still inside the copied box allow retargeting without another copy.

CODE.collect[e] Collection sorts reads newest first, discards old serials and ages above 90 ms and maps without waiting. Unavailable draw registration can defer a young read under 60 ms with fewer than two serials elapsed. A later accepted result can use corrected draw-camera data or count a registration fallback.

MATH.depth[d,e,f] A normalized value strictly between zero and 0.998 with physical depth above 0.08 m yields its reciprocal in inverse metres. Other in-range values can yield zero. Invalid or missing samples yield minus one. Measurement limits the inverse step to 0.024 per metre before a further projected shift limit of 0.03 in normalized screen space.

CODE.continuity[a,d,e,g] Retention checks epoch, mode, lens change below two percent, feet within 2.5 m and additional pose and time tests. Using an observation tightens feet displacement to 0.6 m and checks hand proximity. The final contact must quantize to the chosen pixel. Hidden follow can retain estimates without renewing input authority.

CHECK.boundary[b,d,e] Hold generation steady, move the hand outside the prefetched rectangle, then change only the tracking epoch. The first change should provoke a different copy or fallback. The second must invalidate the old rig. Distinguish both from a valid ray with no recent measured depth by logging serial, registration state and contact separately.

# CTL-11 | Logical hand, submitted ring and game hover
> player | pointer speed hand hover GetCursorPos PresentedPick click deadline | CTL-05 CTL-10 CTL-12 CTL-13 HUD-01 IO-13 IO-17
@a P src/PointerHand.h 107-142,238-305
@b P src/PointerPace.h 13-43
@c P src/Addon.cpp 1340-1346,1787-1819
@d P src/DragAxis.h 382-414,448-486,683-727,772-809
@e P src/DragAxis.h 913-958,977-1078,1545-1583,1905-1966
@f P src/PointerPresentation.h 9-57,79-95,100-135
@g P src/Session.cpp 965-976,1255-1275,2073-2087
@h P src/HeadView.h 259-280
@i P tests/LabEyes.h 732-734,2136-2156
@j P tests/PresentedPick.inl 75-105,110-151

## Identify which position is being observed

CODE.hand[a,d] The logical hand can survive a hidden camera cursor or a physical cursor restore. PointerHand.message writes screen coordinates for wheel messages and client-relative coordinates for ordinary mouse messages. Movement clamps to the client rectangle and records the excess as spill. A stale game restore can be acknowledged without repositioning the OS pointer.

MATH.speed[a,b,c] Relative motion uses the selected percentage divided by 100 times a curve from one to 2.4. The curve spans 0.35 through 3.2 counts/ms, with different attack and decay times and fractional rounding carry. At 125 percent the nominal low and high multipliers are 1.25 and 3. A gap above 120 ms resets the estimate.

CODE.live[a,d,g] The rendering side can replace the grid hand with a newer logical position of matching generation. When free movement is allowed, a recent OS displacement under 30 percent of client width can adjust the estimate. The output remains between the first and last pixel centers. This late update does not itself deliver a game message.

## Prefer the point both eyes agreed on

CODE.publish[f,g,h,i] PointerPresentation expects eye zero followed by eye one with identical nonempty pick data. Time, sequence, generation, tracking epoch, hand travel, mode, hand pixel, dimensions, source camera and local contact must agree. Panel contacts and nonpositive depth are ineligible. After xrEndFrame, the renderer publishes a pick only for the projected geometry path with two agreeing observations.

CODE.route[d,f] submitPointer grants a 90 ms field. A free mouse move inside the active client first tests panel ownership. A matching panel click can pin the route. Missing current HUD data returns FromOverlay. In mapHover only Panel immediately preserves the hand pixel. Other routes attempt world resolution.

CODE.reproject[f] The submitted ring remains eligible through 100 ms only with exact hand pixel, dimensions, motion and matching input identity. Its saved point transforms into the current input camera, requiring forward depth above 0.1 and on-screen projection. A changed hand can use the current ray instead. An expired rig disables both registered choices.

CODE.poll[e] The GetCursorPos route starts from the real return value and limits intervention to the game executable. A matching action target takes precedence, then a sampled right click, then eligible free relative-hand logic. A free poll can reuse the last hover if travel still agrees. Game cursor polling need not equal raw OS position.

CODE.delay[e] For a recent pick frame, eligible left clicks can wait for camera release plus 62 ms or the cast catch-up deadline. Reserved right taps have their own release-plus-62 ms check. A queued hover can be refined before delivery. Foreground loss changes whether the pending click is still owed.

CHECK.replay[e,f,j] Use the sloped-ground fixture with unchanged pointer and a rotating source. Change travel by one, then restore travel and age the ring to 101 ms, keeping the rig fresh. Expect a ray in both cases. Next expire the rig. Returning the old projected pixel would confuse the three leases.

# CTL-12 | Ground skills have several independent timing controls
> player | targeting skill cast lead settle key ring ground drop | CTL-03 CTL-10 CTL-11 CTL-13 HUD-01 USER-09 IO-16
@a P src/Addon.cpp 352-364,1342-1346,1394-1395,1415-1417
@b P src/PointerAction.h 30-59,70-129
@c P src/DragAxis.h 280-301,902-912,1971-2035,2040-2079
@d P src/DragAxis.h 2081-2129,2335-2359,2430-2452
@e P src/AimLead.h 10-30,78-160,183-187,232-250
@f P src/AimLead.h 253-318
@g P src/CastSettle.h 10-35,44-60
@h P src/GroundDrop.h 17-81
@i P src/PointerPresentation.h 60-94
@j P src/Settings.h 109-115
@k P src/VrMenu.cpp 731-739
@l P src/LiveSwitch.h 25-35,110-120

## Predict the source camera

CODE.eligible[a,b,c] An action edge needs gameplay, world-pointer permission, active foreground, compatible mouse state and a current input field. Repeat keydowns are excluded. Eligibility covers digits, letters except WASD, specified numpad and OEM ranges and F1 through F12. These are key classes. The code has no skill identity from GW2 here.

CODE.choice[a,e,j,k,l] Ground skill aim selects automatic, one frame, two frames or off. The player uses AimLead.share with the learned value. Automatic starts at half a frame with the switch enabled. The learned median keeps nine bounded shares from zero through two and adds two half-frame samples until five observations exist.

CODE.motion[e] Frame duration uses a middle order statistic over up to eight intersample gaps. An identity change, nonincreasing time or gap above 250 ms resets the estimate. Prediction requires a camera interval at most 180 ms, turn at most 12 degrees, displacement at most 3 m and detectable motion. Applied advance caps rotation at six degrees and translation at 1.5 m.

LIMIT.estimator[a,e,f] Repeated camera states can age the lead down to zero. Learning compares the cast camera to subsequent camera steps and estimates a fractional interval. The result is an estimate of camera drift. It cannot measure where the server placed a skill or whether a client action succeeded.

CODE.drop[a,c,h,i,l] With the feet adjustment enabled, sampled depth can support lowering a world aim. GroundDrop searches downward in 0.03 m steps up to 6 m for a consistent surface. Lowering requires matching generation, lateral mismatch below 0.7 m and downward displacement above 0.12 through 7 m. Occlusion can instead yield a hidden estimate without applying a drop.

## Separate delivery delay from the hold after it

CODE.settle[c,d,g,j,l] Settle is off by default. Its wait branch requires owned orbit, a ground keydown, no existing reservation and a pick frame within 250 ms. The code returns camera-up, retains the key and requests a finish when cameraRests or 100 ms elapsed. The ten-message queue and 140 ms limit bound how additional events wait. Mouse input or crowding can hurry delivery.

CODE.delivery[b,c,d,g] Finish can reproject the saved point and refresh the hover before queued events resume. The ordinary action target lasts 40 ms and a delivered target can retire sooner at a frame boundary. A separate CastPoint can hold a projected hover for up to one second. A panel can clear it after 450 ms.

CODE.ring[b,c,d,j,k] The optional ring guard arms for three seconds, additionally excluding Q, E, F and V. Escape, another nonrepeat press of the same key or left placement shortens remaining time to at most 150 ms. The separate tap wait can delay a new camera press for 250 ms and learns repeated long holds per key.

CHECK.distinguish[a,c,d,e,g] Compare the same mock stationary aim with settle disabled and enabled, then vary lead while turning. Record hover coordinates, elapsed time to forwarded key, camera-up order and ring release. A changing target pixel and a delayed key are independent effects. Repeat with W and F to distinguish eligibility from ring exclusion.

# CTL-13 | What the gold beam and contact ring actually encode
> player | pointer beam gold ray uncertainty shader contact depth | CTL-10 CTL-11 CTL-12 HUD-01 DEP-06 EYE-03 FX-08
@a P src/HudDraw.h 47-80
@b P src/Session.cpp 951-976,1233-1275
@c P tests/LabEyes.h 2136-2156
@d P src/HeadView.h 249-280
@e P tests/LitStereo.h 6460-6510,6511-6532
@f P src/GoldPointer.h 6-16
@g P src/GoldRay.hlsli 5-65,66-101,102-146
@h P src/GoldRay.hlsli 154-213
@i P src/HudPlacement.h 108-140
@j P src/PointerPress.h 38-95,105-169
@k P src/PointerProjection.h 157-194

## Select the surface before drawing

CODE.surface[a,b] The overlay control test rejects display-only output, missing mapping or missing grid. An explicit Panel route uses the sheet when it has width. World bypasses the panel. FromOverlay consults current HUD coverage. An accepted control replaces cursor UV with the original hand grid. Otherwise the renderer attempts a fresh spatial contact.

CODE.gate[c,d] Both drawing paths suppress a delayed pair's pointer. The ordinary path checks observer, mapped sample, lighting, mode and capture age within 150 ms against pairTime. HeadView checks the analogous pair state against now. A panel route without a control cannot silently fall through to the world beam.

CODE.transform[a,e,i] World drawing validates a Texture2D R32_FLOAT depth view at mip zero, a positive far plane above 0.08 and the source-to-anchor transform. A control uses its own eye transform, a sentinel UV X of minus two, unit contact and disabled pulse. The emitter can move around the neutral coordinates 0, 0.34, 0.76 according to panel placement and hand position.

## Resolve the visual contact

CODE.layout[e,f,g] GoldPointerParams is 208 bytes. The draw binds the constants to vertex and pixel slot one and depth to the vertex stage. It submits 18 triangle-list vertices, or 42 when the edge pulse is active, without a depth-stencil target. Contact depth participates in projection. This draw does not depth-test the beam against the scene.

CODE.depth[g,k] For the ordinary shader branch, a registered ray with nonzero held depth keeps its contact. An unregistered held contact can accept measured depth when at least three axial neighbors agree. Measurement requires positive depth below 0.998 and over 0.08 m. A negative contact can represent a direction with no finite surface. Zero indicates no contact.

CODE.uncertain[g,h] UI or accepted depth has zero uncertainty. For measured depth versus a positive held estimate, uncertainty increases smoothly across relative disagreement of 0.018 to 0.065. Other unsupported cases can reach one. The shader feeds this into the shaded emitter. The contact ring has separate stroke and center shading. Neither supplies a numeric accuracy guarantee.

MATH.size[e,g,h] Vertical focal length in pixels is target height divided by the vertical tangent span. The emitter radius clamps 0.053 times this length to 16 through 86 pixels. The ring radius separately clamps 0.0058 times it to 3.15 through 12. A change in resolution can affect one clamp before the other.

CHECK.compare[c,d,g,j] Keep the hand stationary while changing head orientation at an interface boundary. Inspect paired route, hand travel, contact and reconstructed direction. PointerPress distinguishes displacement above 3.01 pixels, surface switches and direction changes above two degrees. Then vary held depth with an unchanged hand. A projected ring shift alone cannot establish a lost physical click.

# CTL-14 | Updating a turn after the worker has drawn the world
> player | PairTurn PanWindow lateOrbit presentPan CameraTrack mousePan turnArc | CTL-04 CTL-08 CTL-09 CTL-11 XR-11 BUS-10 EYE-11
@a P src/Bridge.cpp 298-322
@b P src/CameraTrack.h 16-58,85-114,207-244,245-268
@c P tests/LabEyes.h 1385-1395,1406-1423,1453-1466
@d P src/WorldThread.h 367-373,790-803,849-856,874-880
@e P src/Session.cpp 892-925,929-940,951-964,986-994
@f P src/HeadView.h 163-200
@g P tests/WalkAnchor.h 230-262,308-343
@h P tests/WalkAnchorTests.cpp 1002-1031,1036-1077,1078-1093,1094-1132

## A newer turn can still belong to an older pair

CODE.clock[a,b] Bridge records the latest desk and display.pan before the texture queue lock. CameraTrack joins a prior sample only for a matching generation, positive elapsed time up to 100 ms with mouse pan or 65 ms otherwise, finite headings differing by less than 0.55 rad modulo a turn and spatial continuity. The adjacent record retains the turn clock. A cut starts another clock.

CODE.pivot[b] Ordinarily camera separation must stay below 6 m. With valid old and new arms and established feet, feet displacement must stay below 6 m and either the cameras remain close or the vector of reach, rise and side changes by less than 0.5 m. This admits a fast arc around a stable pivot while rejecting many teleports.

CODE.prepare[c,d] The world worker sets displays false. A usable pan window needs active aligned seat following without delay, a positive safe arc, Fixed or valid Orbit, tracking with feet and an exact source-tick and desk match to the chosen seat. A boom contact can reduce that arc. The seat sent with the pair retains the window.

MATH.advance[b,c,d] Before drawing, frameTurn can spend at most 32 ms of the forecast and never advance segment age beyond 100 ms. Clamp the angular increment to the smaller of 0.07853982 rad and half the safe arc. A restricted arc also needs each eye position within 0.40 of the origin in seat units. Accepted contact motion subtracts its magnitude from the remaining arc.

## Refresh the pose without rewinding a correction

CODE.meet[b] Pan windows need the same positive clock and ordered samples. Through 80 ms separation either endpoint can supply steering, defined by a positive drag timestamp at most 100 ms before its sample. Above 80 through 160 ms both must still be dragging, the first steering and the later drag newer than the first sample and at most 80 ms before the later sample.

CODE.latch[b,e] PairTurn can hold the last admitted desk after the newest candidate ages out. Across a changed request the held value survives only with forward request time, advancing picture sample and a match to its reference. Mode or generation mismatch, delay, invalid tracking or regressing samples can clear the latch. The adjusted heading feeds the displayed pointing rig.

MATH.room[f,g] Late orbit requires each eye displacement below 0.28 m in the scaled room frame. Pivot motion through 2 m is preserved and larger motion eases toward 2.7 m. A further desk adjustment uses remaining translation under 2.94 m for orbit or 1.44 m otherwise. Its limit in radians is min(0.06981317, remaining arc, min(1, room) / (max(0.01, radius) + 0.15)).

CODE.commit[f,g] The first 70 percent of the allowed turn is linear. Larger turns approach the limit smoothly. Commit the rotated observer, desk and both eye transforms only if all steps succeed. Rotating around the avatar changes the seat as well as the forward vector. A stationary physical headset can still require a translated warp.

CHECK.expiry[b,h] With picture time 3000 ms admit 0.04 rad at 3076. Offer 0.08 at 3087 and 3099 without renewed dragging. Expect the original correction. Then change clocks and require rejection. In the sustained-drag case, vary just the later drag timestamp to separate a genuine renewal from a replay.

# CTL-15 | Keeping a cast on one observed contact
> mixed | Q-009 E instant keyup target split hover PresentedPick CastPoint Retained publication world skill hand | CTL-10 CTL-11 CTL-12 CTL-13 EYE-11
@a I src/PointerPresentation.h 12-76,103-150
@b I src/DragAxis.h 461-507,2032-2094,2383-2401
@c I src/CastSettle.h 35-73
@d I tests/StrafeTests.cpp 1078-1175
@e E AIM01

## Identity crosses input, presentation and simulation

CODE.order[a,b] In development revision I the window thread first decides whether the client has a panel at the physical hand coordinate. The panel owns the original client pixel. World routing with a generation requires a current rig. A compatible binocular observation wins, otherwise the updated producer map may resolve a new ray. The resolver can return the contact it actually used alongside the pixel. A version checked after a second read of the shared pick cannot establish that identity.

CODE.retain[a,b,c] WM_KEYDOWN may retain the hit, including a validated adjustment from a body down to its feet. The subsequent WM_KEYUP passes a CastPoint into the same hover route. A live retained contact gets a new pixel from the current projection and is marked Retained. It must never be lowered a second time. An intervening publication can be geometrically valid and still refer to a different target. The normal click route and a new key retain their own decisions.

CODE.expiry[b,c] The window thread has a one second upper hold for the original contact. Resolve refreshes the pixel without extending the deadline. Expiry, incompatible rig or failed projection clears the held point. A panel at release clears it immediately. On the ordinary panel path a separate 450 ms guard applies. A held click has a 62 ms hover catch-up condition. These intervals belong to different transitions. None is a promise of server-side skill execution in that interval.

## What was proved

MEASURE.release[d,e] In the initial release fixture a stationary hand agreed on target A in two of six schedules. Replacing A with B or clearing the observation between key events made the recorded release disagree with hover in both modes. I passed all twelve schedules comprising the two camera modes, three publication outcomes and two camera-motion conditions. The test projects A again, verifies disagreement between candidate pixels where intended, checks hover and hold, starts a distinct R event and changes epoch.

LIMIT.authority[a,b,c,d] These are native Windows input-path tests with controlled frames. A precise target at dispatch can still be clamped by range, a blocked line of sight, terrain sampling, a target snap setting, a queued skill, or a changed game camera during the interval before the game reads it. The ring in a screenshot cannot distinguish them.

CHECK.acceptance[b,d,e] For a moving-cast report join the shown world point, physical motion ordinal, current rig, routing decision, pixel dispatched and subsequent first appearance of the field. Use a stable near patch of unoccluded ground with a range margin. Separate casts during a held turn from those after release. Reject any proposed correction which makes stationary releases depend on a later publication or carries A into a new physically aimed cast.

# CTL-16 | Walking cadence and a turn are independent
> mixed | Q-008 Q-007 feet strafe WASD step bounce jitter direction corner clock earlyStep MotionSegment | CTL-06 CTL-08 CTL-14 CASE-04 CASE-05
@a P src/FootTrack.h 25-76
@b M src/FootTrack.h 14-96
@c M src/MotionSegment.h 9-55
@d M src/CameraTrack.h 197-219,234-268
@e M tests/CornerMotion.inl 1-85,93-179
@f E STEP01

## The discontinuity

CODE.before[a] P selected cadence continuity using the direction of the incoming step relative to the previous segment. A dot product greater than 0.4 times the product of lengths qualified. Crossing that boundary changed both the direction and the time model. During irregular sampling, treating a late observation followed by an early observation as a new clock can make a very small change in direction produce a large change in displayed speed.

CODE.separate[b,d] M keeps the scalar period through a turn while an established period exists and the arrival interval is at most 110 ms. It rejects discontinuous inputs at the record boundary. Direction separately controls how much old velocity survives. Carry is the dot product divided by the product of lengths, clamped to zero through one. A perpendicular input has no forward carry. A reversal inherits no old speed along its new path.

MATH.braking[b,c] When the distance is too small for the requested rise and brake ramps, shrink both durations by length divided by the summed ramp distance and omit cruise. This preserves integrated length with the chosen endpoint speeds. It avoids an unrelated start speed as a short remaining segment crosses the threshold. The starting blend also decays with the fraction of prior speed remaining, so approaching a complete stop does not suddenly select a different start.

MEASURE.corner[e,f] The private probe uses a 7 m/s path. With intervals 64 then 16 ms, the right-angle turn produced 20.789 m/s before and 6.952 m/s after in the ordinary feed. Including the early observation changed 19.957 to 6.952 m/s. The equal 40 then 40 ms control remained at 7 m/s. The checked-in corner test measures a different display instant. It ran 160 gesture schedules with both camera origins in the subsequent K run. Reading its maximum projected displacement as a speed from the private probe would mix clocks.

CHECK.boundary[b,c,e] Start with --corner. Include bare movement, both brief button holds and steering, forward and lateral changes, moving and stationary heads, and the early position feed. Scan both sides of the old cosine decision with identical sampling times. Check integrated distance, speed change, first visible motion, pauses and time to settle. Averages alone conceal a single large excursion.

OPEN.live[d,e,f] Current evidence covers the camera proxy for the moving feet. It cannot assign a double-rendered shirt, a delayed animation or a visible ground shimmer to that proxy. Compare an environment marker against the root motion and the first actor pose of the same world before reopening this timing decision.

# CTL-17 | Crossing a travel limit in just one eye
> mixed | stereo IPD asymmetric one eye 1.5 m 3 m yaw lean baseline warp view cut orbit translation half invalid | EYE-02 EYE-11 CTL-08 CTL-14 CASE-04
@a P src/HeadView.h 163-208
@b V src/HeadView.h 163-226
@c V src/EyeWarp.cpp 246-280
@d V tests/WalkAnchorTests.cpp 1096-1141
@e V tests/HeadThreadScene.inl 373-416
@f E WARP01

## One acceptance decision for two views

CODE.metric[b,c] The warp projects the fresh position minus the drawn position into the drawn basis. The Euclidean norm must be strictly less than 1.5 m, or 3 m for verified orbit motion. Use the same calculation in the placement preflight and the warp. Deciding with a cheaper centre distance can disagree across a binocular pair.

MEASURE.split[d,f] At a tested 0.30 m lean and either sign of 6.0831 degrees yaw the travel estimates were approximately 1.499311 and 1.500668 m in opposite orders. One old origin plus one new origin produced 1.562660 m between the eyes in the synthetic example, versus the configured 0.064 m. Both signs reproduced it. No human exposure rate is inferred.

CODE.recover[a,b,c] V tries normal paired placement first. If either eye fails, move both proposed eyes to the rendered midpoint preserving the new half-separation vector. Recheck the narrower allowance. If that also fails, restore both rendered positions. Invalidate the observer on this emergency path and restore the displayed desk reference. Fresh rotations remain available. A pointer using an invalid world origin would be a separate input fault.

CHECK.sweep[b,d,e] Run WalkAnchorTests and HeadThreadTests --warp. Sweep positive and negative yaw, inside and beyond the ceiling, both camera modes, several spacings and asymmetric origins. Require a common accepted pair and an invalidated observer on emergency fallback. Confirm an ordinary adjacent pair can recover. An assertion about nominal IPD alone cannot establish common origin.

LIMIT.unsolved[b,c,e] This guard bounds mismatched translations at placement. It cannot invent pixels revealed by disocclusion, authorize a late orbit through a wall or compensate a delayed submitted scene. A large yaw accompanied by missing scenery needs a separate visibility investigation.

# CTL-18 | A count, a stop and a released desk turn
> mixed | Q-008 mousePan turn ease silence forecast 30 ms 65 ms grip CameraTrack pan boundary delayed release | CTL-04 CTL-05 CTL-14 CTL-16 CTL-17
@a P src/CameraTrack.h 131-185,201-243
@b K src/CameraTrack.h 131-199,225-276
@c K tests/PanBoundary.inl 1-137
@d K tests/StrafeTests.cpp 1039-1076,1211-1249
@e E PAN01

## Why adjacent timestamps can disagree

CODE.before[a] P could take a faster short-stroke branch only at exactly zero remaining speed. A tiny new count with a large outstanding correction qualified at zero. The same count a fraction earlier could follow the entire previous ramp. P also removed the entire forecast at 30 ms of zero input. Both decisions can produce an abrupt change during a continuous drag.

CODE.after[b] K sizes the rise against the larger of the observed stroke and the outstanding arc. It blends into the fast start over the last sixteenth of motion relative to demand and fades the 30 ms forecast over its last 8 ms. The 5.3 degree prediction cap and physical input counts are unchanged. The interpolation reconstructs desk motion only. Feeding headset rotation through the same filter would delay head tracking.

CODE.release[b] Joining a new observation requires the same world, a positive interval no greater than 100 ms, a continuous avatar or arm and an angular change below 0.55 rad. An active drag may cross 65 ms. A later non-drag observation with unchanged heading may let an already warm held desk path settle. That observation starts a new input clock. Settling an existing heading does not renew the drag lease.

MEASURE.envelope[c,d,e] K passed the boundary test which had recorded 44 failed assertions against the prior header. The largest logged held difference across a 20 microsecond input perturbation was 0.0144 degrees. In 20 display profiles the worst p95 speed change across profiles rose from 16.57 to 17.36 degrees per second. The largest p95 angular error fell from 2.80 to 2.78 degrees. Accept the correction for the discontinuity. Keep the speed change regression visible for further work.

CHECK.replay[c,d,e] Use --pan-boundary for the sign, tiny count, wrap, stop, expiry and discontinuous-world cases. Also run --input-grip, --response, --moving and --display. A lost drag or a click emitted by a recognized turn disqualifies the candidate. A smoother interpolation in CameraTrack is insufficient if the submitted view returns to the heading baked into the last pair.

OPEN.output[b,c] When the camera clock retires between two display refreshes of one world, reconstruct both refreshes against the same request. Inspect the applied desk after wall and eye checks and the next actual submission. Keep submission, request, held packet and sample time distinct. A cached request alone grants no right to move the view.

# CTL-19 | A release can rewind only the displayed picture
> mixed | Q-008 PairTurn late correction displayedDesk same request release retire camera clock 65 ms | CTL-14 CTL-17 CTL-18 EYE-11
@a K src/CameraTrack.h 31-58,83-115,232-272
@b J src/CameraTrack.h 63-142,261-305
@c J src/Session.cpp 907-951,987-1010,1789-1810,2073-2097
@d J tests/WalkAnchor.h 228-267
@e J tests/WalkAnchorTests.cpp 885-1008
@f E PAN02

## Same packet, two distinct decisions

CODE.split[a,c] CameraTrack can estimate a smoothly continuing angle while the same finished stereo image goes through a different presentation decision. The frame shows a bounded late adjustment relative to the desk stored at draw time. On release after a long input gap the new camera clock disqualified that adjustment. Simply displaying the original angle moves the world backward even if the latest estimator moved forward.

MEASURE.release[e,f] The fixture holds the headset still and presents one request twice, at offsets 52.52 and 65.02 ms. Release at 64.99 ms advances another 0.1979 degrees. At 65.01 ms the K view goes from 31.445 back to 28.094 degrees despite a target of 32.890. Both signs reproduce the reversal. The test reports 0.3678 m displacement in Fixed and 0.8187 m in Orbit. Those lengths come from two particular camera arms, not a headset translation measurement.

CODE.lease[b,c] J carries the exact retired packet time only for an unchanged heading behind the same release. A fresh pair, loss of focus, recenter or failed presentation revokes the submission witness. A proposed adjustment alone grants no repeat. After successful frame submission, the display stores the magnitude actually used. Either eye failing the warp cancels that pending allowance.

CODE.same[b,d] Reuse requires the same request, same source sample, a later fresh clock reading, matching retired drag, no renewed drag, and the original accepted reference still meeting the picture. Reuse keeps that reference. It does not adopt the later desk estimate. Existing pose, wall and room checks still apply, with a ceiling at the last submitted adjustment. One unacknowledged display call consumes the remaining witness.

MEASURE.result[e,f] All four long-gap cases kept the previous yaw and position in the revised fixture at the printed precision. All four early releases retained the ordinary forward step. The negative tests cover missing submission, another request, an altered clock, restored room after a restricted turn, new movement and stale input.

OPEN.next[b,c,e] A successor drawn from a later camera sample may still arrive at a different angle. A test which presents only the old image cannot settle handoff smoothness. Vary the successor's sample time independently of its first display time. Compare the previous visible angle against the first projected angle of that exact successor. Do not extend the old turn across a request change to hide a measured discontinuity.

# CTL-20 | Late mouse coordinates need the matching move
> mixed | Q-009 PointerHand refreshPointerHand travel ordinal route aim click hover rig stale tracking loss | CTL-10 CTL-11 CTL-13 CTL-15 CTL-19
@a T src/Session.cpp 943-984,1235-1276
@b G src/PointerHand.h 26-67,93-140,149-202
@c G src/DragAxis.h 583-629,822-850
@d G src/PointerPace.h 47-60
@e G src/Session.cpp 906-976,1240-1270,1909-1968
@f G src/PointerPresentation.h 13-55,103-157
@g G tests/PointerParity.inl 1-168
@h E AIM02

## Reproduction and control

CODE.window[a,f] The game samples a hand coordinate. A later stereo submission can update the coordinate from live motion before it draws the ring. If the sample still carries the earlier movement ordinal, the subsequent click sees a reason to reject the contact it just displayed. That rejection is correct after further physical motion. The bug is publishing a new coordinate with old evidence.

MEASURE.next[g,h] In an isolated input fixture, advancing the hand by eight counts and supplying the next camera produced a difference of 8.06 client pixels in Fixed and 19 pixels in Orbit between the displayed ring and the fallback ray. The former assignments lost the submitted identity even in a zero-distance control. Separately, an invalidated head sample with an intact old rig could still deliver and hold a cast. These comparisons are deterministic cases. They cannot estimate live frequency.

CODE.motion[b,c,d] G stores the raw ordinal with the accepted relative point in the same hand state. A display can advance the private grid's travel only when this is still the latest movement, the preview maps to that exact client pixel, and the extent, epoch, mode and generation are compatible. A queued counter by itself confers no authority. An extrapolated system pointer may still preview without claiming that travel.

CODE.route[c,d,e] Both render paths refresh the private grid before aiming the overlay. When the pixel changes, refresh panel ownership using the current input and click rules, falling back to the overlay on incompatible state. Same-pixel ownership stays pinned. The grid inside the captured game packet remains unchanged, so a later display can repeat the calculation without changing capture history.

CODE.loss[e,f] View loss clears the world rig, the presented contact and the head sample. This prevents a fresh game field from treating the previous world ray as current. The desktop interface still owns eligible panel pixels independently.

MEASURE.green[g,h] The G test uses the shared hand refresh and explicit invalidation. All four raw-advance controls used the shown pixel and retained its point. All four invalidation checks rejected stale world delivery. The test also rejects false ownership after a return to the same coordinate, a pending count without its point, a newer epoch, a preview or an incompatible field.

CHECK.exposure[c,e,g,h] For a live report align the game sample, raw move, actual accepted hand point and ordinal, panel ownership, grid handed to each eye, display result and input event. A scene sequence advancing while the displayed world ID stays constant establishes a chance for reordering. It does not establish a user click, much less a missed cast. Regression tests must keep the explicit return-to-coordinate rejection and prove the first genuinely new movement can still steer the next target.

# CTL-21 | Depth Orbit distinguishes manual turns from camera lag
> mixed | Depth Orbit follow turn key press order strafe click E hand camera delay walking edge stop pitch | DEP-09 CTL-01 CTL-02 CTL-04 CTL-20 USER-03 DEP-06
@a G29 src/DepthOrbit.h 68-111,113-165
@b G29 tests/LabHeadInput.h 491-510,519-578,782-833,958-1008
@c G29 src/CameraDrive.h 391-423,517-530,581-606
@d G29 src/DragAxis.h 494-514,884-912,1018-1058,2574-2593
@e G29 tests/DepthOrbitTests.inl 113-149,150-229,231-323,324-411
@f G29 tests/StrafeTests.cpp 1-15,168-192,343-373,402-438
@g E DO29

## Center and ownership

CODE.offset[a,b] Place a copy of the VIEW sample. Subtract head offset from the current camera once to preserve the view on entry. Measure subsequent native rotation. Ignore up to 150 ms of a borrowed command's remaining response when inferring a new center. Keep the center when a menu, missed pose, map overlay or temporary whole-screen view interrupts steering. A new map starts its own center.

MATH.turn[a] Discard the first 1.5 degrees per axis. Over the next 3 degrees ramp the derivative from zero to the full gain. Beyond that multiply the remaining magnitude above 3 by 0.55 in yaw or 0.5 in pitch. A 33 degree horizontal look requests 16.5 degrees. Cap added yaw at 36 and pitch at 24. The fixed screen itself receives no such transform.

CODE.native[a,b] Arrow input yields the camera. A or D alone can mean strafe. Require a corresponding measured rotation of the body before assigning that key a turn. Carry the same measured body contribution for the gesture. Swapping back to trailing camera deltas early can count one stretch twice. A held mouse is independent. Body motion without the key cannot authorize overriding the free-look guard.

CODE.limit[a,b,c] Preserve the native elevation on a steep view. Let the viewer turn inward from it. Two consistent stalls in one pitch direction limit further effort there until the user returns or the game passes the edge. The control loop tracks the current goal without the geometry visibility lead. At rest it can relinquish its borrowed button while the character continues walking.

CODE.edges[d] The theater returns the native client pixel. A quick cast cannot pass a held selection or a queued down behind the free hover. Keep the handoff order across the transfer and pending tap. Leave the movement keys, modifiers and repeats alone. A correct target coordinate does not establish that the selected target reached the game first.

## Reproductions

MEASURE.order[d,e,f,g] With a borrowed drag, a left press or click and an immediate E, all sixteen original overlapping examples put the key first. Four delays with and without an intervening queue drain now preserve edge order. Four isolated casts also pass. This observation is about delivered messages in a sentinel window.

MEASURE.motion[e,f,g] At 60 game and 90 XR ticks per second with a five-tick camera tail, using two different witnesses produced 13.70 degrees of neutral error. Twenty rehearsals cover two key choices, immediate or delayed feedback and five turns each. The revised worst tilted error stayed below 0.3 degrees. A simulated two-degree-per-second scan moved at most 0.65 degrees in 100 ms.

OPEN.walk[b,e,g] Verify whether the game recenters on a moving avatar when the borrowed button comes up. Measure world picture eligibility, pose, ownership and native yaw together. A log of starts alone cannot localize the failure. Stop on unintended character rotation, lost input or an unsafe press site.

# CTL-22 | Vertical lift, optical pitch and independent Orbit gain
> player | playerHeight playerPitch vertical offset angle offset lean tilt head arm seat pitch gain sensitivity PlayerCamera | USER-18 CTL-21 CTL-23 DEP-09 CTL-10 OXR-05
@a G30 src/PlayerCamera.h 6-71
@b G30 tests/WalkAnchor.h 205-228,277-319,322-368
@c G30 tests/LabEyes.h 733-754,925-935,1284-1302
@d G30 src/DepthOrbit.h 73-85,137-167
@e G30 tests/LabHeadInput.h 332-356,467-478,627-655
@f G31 src/PointerRig.h 22-52,59-103
@g G30 src/WorldThread.h 805-819
@h G30 tests/WalkAnchorTests.cpp 854-922
@i G30 tests/EyeResolutionTests.cpp 593-614
@j G30 src/VrMenu.cpp 525-557
@k E PAD30

## The world and the room

CODE.seat[a,b,c,g] The captured world carries a bounded PlayerCamera with the observer used to draw it. Height uses metres on the game's positive Y axis. The change applied to an existing seat is desired lift minus prior lift. Reapplying +5 m twice therefore requests +5 m total. The existing seat correction remains responsible for a constrained location.

CODE.pitch[a,b,e,f] Positive pitch looks up. Left-multiply the orientation by a desk-right rotation and rotate the positional part about that same axis. Rotating each eye around its own right vector instead would diverge when the optics are canted. Keep the room, HUD, physical OpenXR poses and actual controller aim frame in their own coordinates.

MATH.motion[a,e] Rotate forward and its tangent together. If l and f are horizontal components and u the rotated up component, yaw is atan2(l,f) and pitch is atan2(u,hypot(l,f)). The yaw derivative divides by the square of that horizontal length. Reject a singular heading. Suppress rate extrapolation where the denominator is unreliable or the transformed speeds exceed bounds. A valid instantaneous orientation need not have a usable rate.

CODE.arm[a,b,c] True VR sensitivity changes the path around the avatar. Multiply the sine of half yaw by gain and reconstruct sine and cosine after normalization. This gives the requested central response and continuous wrap at the rear. Pitch gain acts on the arm before its constraint. The physical eye rotations retain unit gain. Near vertical, reduce confidence in inferred horizontal heading.

CODE.frame[b,c,f,g] World production, late eye location and targeting use the seat transform. The pose of an older prepared pair belongs to that pair until replacement. Avoid applying today's slider again to a retained image or adding the headset lean to an origin that already includes it.

## A different camera inside Depth

CODE.theater[d,e,j] Depth keeps its screen in place and uses the native projection. Depth Orbit changes native free look. The nominal response gains are 0.55 for yaw and 0.50 for pitch times the Depth sensitivity, with 36 and 24 degree response limits. The physical screen center determines the neutral pitch. The two True VR offsets can be prepared here without moving this screen.

CHECK.restore[h,i,k] Compare defaults, save and read different gains and both signs of each camera slider. Invalid gain falls back to 100 percent. Height and pitch start at zero and clamp at ±5 m and ±30 degrees. The fixture checks repeated adjustment, opposite signs, canted eyes, a yaw sweep through the rear and identical early and late poses.

OPEN.limits[b,e,h] A numerically coherent seat does not create geometry GW2 never sent. Test a constrained third-person position, short and long zoom and a point behind foreground foliage at both offset limits. Distinguish near-wall correction, missing scenery and an actual disagreement between the rendered and targetable camera.

# CTL-23 | From hand aim to an accepted game or interface click
> player | trigger controller ray handoff mouse cursor pick ray portal instant skill button | OXR-15 CTL-22 CTL-10 CTL-11 CTL-12 CTL-13 USER-18 IO-14
@a G31 src/HandRay.h 9-63,65-133
@b G31 src/ControllerRay.h 8-70,72-124
@c G31 src/ControllerDispatch.inl 11-57,59-130
@d G31 src/ControllerPointer.h 5-16
@e G31 src/PointerRig.h 22-55,58-103,149-176
@f G31 src/TrackedHands.h 10-65
@g G31 src/Session.cpp 343-359,475-528,1013-1038,1295-1313
@h G31 tests/ControllerTests.cpp 165-263,265-323,331-451,452-511
@i G31 src/DragAxis.h 501-549,2550-2598,2809-2858
@j E PAD31
@k G31 docs/Control31.md 7-18,42-71

## Ownership in the room

CODE.contact[a,f] Intersect local negative Z from the OpenXR aim pose with the actual curved panel in the recentered room. Convert from the seat convention back to physical metres. Require a finite tracked pose, a forward contact inside the unit rectangle and agreement within 4 mm when evaluating the panel function at that coordinate. A reverse-side hit cannot pick a menu row.

CODE.deliberate[a] A stationary controller must not steal the pointer. Deliberate movement is measured against a short reference, approximately 16 mm or 1.1 degrees in 350 ms. A new trigger edge can claim a hand. Physical mouse changes reset this history and guard for 90 ms. A trigger already held on tracking return, entry or a surface switch must come up first.

CODE.queue[b,c,i] Window messages carry an internal serial. The protected queue owns actual contacts and coalesces motion. The message consumer checks foreground, age, the physical mouse generation, button state, drag ownership and surface eligibility. A new pose cannot grant a second press while a game click is held. A private click never needs a desktop pointer warp.

CODE.priority[b,c,g,i] Deliver UI movement and presses in their own pixel coordinates. The host may need a frame to observe a new hover. Defer a pending press within its lifetime, veto external desktop occlusion and avoid sending a click through a recognized menu. A gameplay target uses the native camera projection and the ordinary depth resolver. Desktop windows retain mouse input.

## Why a precise UI hit can miss the ground

MEASURE.counterexample[h,j,k] In the G30 geometry test the hand was displaced right 0.24 m, down 0.18 m and forward 0.40 m. The hand and eye-centre rays agreed on the 2.2 m panel and differed by 1.30 m at 10 m forward. Agreement at the panel proves nothing about their continuing direction.

CODE.origin[b,d,e,f,g] G31 publishes a pristine eye rig. The consumer translates a private copy to the accepted physical hand, applying the seat scale, pitch and heading once. The visible emitter uses that accepted pose. Mouse input can recover the original origin without waiting for the next pair. Both routes reject an old mouse token or tracking surface. The accepted sample lifetime is 180 ms.

MEASURE.matrix[h,j] Restoring the hand origin removed the planar error in the controlled case. The analytic sweep compared 15,552 interior points at 3840 by 2160 with a maximum 0.000811 pixel geometric error before rounding. The separate panel sweep checked 3,240 contacts. A hidden client exercised mapped moves and click edges, covering UI and takeover.

OPEN.physical[b,h,j] Verify either hand entering the screen, physical mouse interruption during a trigger, native inventory and world targeting, loss and return of focus and moving ground skills. Controller pose accuracy, actual GW2 skill acceptance, outside-frustum aim and target depth remain separate uncertainties. A controller binding file alone cannot close these questions.

# CTL-24 | Contact size follows binocular range without changing the click
> mixed | contact angle gold cursor ring size distance laser feedback plane window menu giant shrink near far optics G32 | CTL-10 CTL-11 CTL-12 CTL-13 CTL-23 DEP-10 HUD-01 ENV-08
@a G32 src/GoldRay.hlsli 33-70,88-156,185-195
@b G32 src/HudDraw.hlsl 116-161
@c G32 src/Project.cpp 275-329
@d G32 tests/LitStereo.h 6486-6529,6581-6603
@e G32 tests/GoldContactCheck.h 8-56
@f G32 tests/TheaterRayTests.cpp 265-300
@g G32 tests/LitStereoTests.cpp 3679-3737,4165-4211
@h E RING32
@i G32 docs/ContactSize.md 17-62
@j G32 src/Session.cpp 549-558
@k G32 src/panes/PanePainter.cpp 189-203

## Which distance

CODE.after[a,b,c,d] G32 supersedes CTL-13/size for the ring's final radius. The control route, measured depth, registered estimate, sky fallback and per-eye projected contact were already chosen when the six ring vertices change radius. The edge flash, emitter and beam do not consume that new radius. A size change by itself never sends input.

MATH.law[a] Start with r0 = clamp(0.0058 × focalY, 3.15, 12) pixels. For physical range d metres use max(2.6, r0 × (0.78 + 15.84 / (36 + d²))). At 6 m the gain is one. At infinity it approaches 0.78. At the near limit it approaches 1.22. The small-target floor can reduce the visible contrast between two long distances.

CODE.world[a,d] For the native renderer undo each eye's optical offset and divide by its focal length. Multiply the direction by homogeneous forward distance converted into physical units. Restore the signed eye offset before taking the squared norm. A floating pane additionally supplies the inverse normalization of its local spot in the control-only scalar slot. Returning to a world hit restores the original held-depth meaning.

CODE.theater[b,c] Start at the original client UV on the curved panel. Subtract the physical eye and add the baseline back to obtain the head midpoint ray. Scale it by the depth to convergence ratio only for a valid nonpanel contact. Use the original shifted UV for projection. This keeps disparity in the position and avoids disparity in the size. When there is no reliable surface the renderer applies the distant cue while preserving the existing fallback location.

LIMIT.fallback[a,j,k] The dim idle mark or recovery path on a desktop pane still uses the simple pane painter when the primary surface pointer is unavailable. That fallback has no gold beam. Do not use the idle symbol to measure the interactive contact renderer.

## Distinguish visual response and actual targeting

MEASURE.radii[e,f,g,h] Both software renderers, 1000 px vertical focal length, 64 mm separation, gave 6.80, 5.82 and 4.70 px at 2.2, 6 and 24 m in each eye. Empty samples measured 4.55 px in Depth and 4.57 px in True VR. The visible red rim component, excluding the centre dot, stayed within 0.27 px of the independently projected centre for these cases.

CHECK.turn[e,f,g,h] Rotate an eye about 53.13° and move the asymmetric test crop onto the same target. A six-metre contact now has only 3.6 m forward Z. The visual radius must stay within 0.22 px of 5.8. This catches the breathing of a forward-only implementation even where the centre is exact. Include both the pane and world branches.

OPEN.action[g,h,i] WARP uses supplied targets. Physical aim, changing culling direction, accepted movement and skill constraints still need the separate Q-009 and Q-029 checks. A correct ring is not evidence that a teleport succeeded.
# CTL-25 | Quiet at rest without losing part of a turn
> mixed | G38 Orbit checkbox True Depth Fixed camera separate preference head turning vibration damping filter gyro micro motion pivot movement recenter | CTL-08 CTL-21 DEP-09 DEP-12 DEP-14
@a G38 src/OrbitDamping.h 6-74
@b G38 src/HeadSample.h 31-81,102-161
@c G38 src/Session.cpp 842-862,932-961,1003-1045,1316-1347
@d G38 tests/LabHeadInput.h 331-357,633-655
@e G38 src/HeadView.h 148-204
@f G38 src/WorldThread.h 38-57,815-830
@g G38 tests/WalkAnchor.h 203-216,279-356
@h G38 tests/LabEyes.h 731-751,1438-1451
@i G38 tests/WalkAnchorTests.cpp 855-980
@j G38 src/DepthOrbit.h 69-91,138-163
@k E STILL38
@l G38 src/PointerRig.h 24-57

## Correct the pivot once per predicted time

CODE.sample[b,c,d,l] HeadSampleFeed publishes one physical and one steering observation under the same ticket, time and sequence. The physical pose remains the source for the pointer and displayed view. The camera uses a roll-preserving corrected quaternion and angular rates computed from the corrected directions. Do not reuse the raw velocity for prediction after filtering the angle. A change of generation, mode or tracking epoch invalidates the previous correction.

MATH.gap[a,b] Per axis let e be the previous filtered absolute angle minus the new physical one. Wrap yaw on the shortest arc. The new angle is the physical value plus a bounded residual. For small steps the residual is approximately e times exp(−dt / 0.075 seconds). Reduce the retained fraction with travel and with physical speed. A gap of 0.60 degrees or speed of 36 degrees per second bypasses damping on that axis. No permanent subtraction per increment. Reject stale times, a steep vertical look or a jump across a pause.

CODE.pivot[c,e,f,g,h] The request carries the same signed adjustment for both eyes. Correct the binocular heading and pitch used for the camera arm, before sensitivity. First reconstruct the previous pivot with the offset which belonged to the rendered pair. Recompute the new pivot with the current offset. The existing travel limits still apply. Never scale the physical eye separation or apply an offset to each displayed eye orientation.

LIMIT.scope[b,c,d,j] The native controller has its own input admission, pitch limits and prediction. Depth Orbit keeps the neutral region of its theater control and bounds around the sheet. Fixed modes use raw samples. A paused controller can lack a valid tracking ticket. This filter does not remove low scene cadence, restore dropped poses, or damp actual room translation, hand tremor or mouse input.

MEASURE.sweep[i,k] Three camera IDs at 60, 72, 80, 90, 120 and 144 Hz. Inject 0.070 degree yaw at 9 Hz and 0.050 degree pitch at 12 Hz. Worst retained angular RMS 22.82 percent. Maximum final angle error after a two-degree turn across the yaw wrap and one second at rest was 0.000055 degrees. Abrupt sweeps showed at most 0.000020 degrees error. Controlled tracking inputs only. Identical physical samples feed all three IDs.

CHECK.next[e,g,i,k] Validate a quiet name relative to a stationary target. Then make a slow small turn, a reversal and a recenter. Record the offset from the game direction separately from the displayed orientation and the controller response. Do not ascribe moving scenery or stale label resets to this filter without measuring those clocks.

# CTL-26 | Vertical mouse drags and horizontal lock
> mixed | G45 True Depth True VR look up down horizontal axis pitch tilt right left drag Orbit raw motion | CTL-03 CTL-08 CTL-25 DEP-16 DEP-18
@a G45 src/MouseElevation.h 8-95
@b G45 src/Addon.cpp 1472-1480,1521-1541,2102-2110
@c G45 src/DragAxis.h 1212-1229,1393-1436,2906-2925,2972-2992
@d G45 src/Bridge.cpp 488-501
@e G45 src/HeadView.h 187-203
@f G45 tests/WalkAnchor.h 219-242,325-350
@g G45 src/PlayerCamera.h 10-83
@h G45 src/VrMenu.cpp 566-580
@i G45 tests/TrueDepthTests.cpp 27-76
@j G45 tests/MouseHandoffTests.cpp 888-930,1224-1238
@k G45 tests/HeadThreadScene.inl 418-530
@l E PITCH45
@m E PKG45

## Physical direction and observer

CODE.routes[a,b,c,d,h] With Orbit off, True Depth lets GW2 own vertical drag. The bridge measures pitch from the same source camera as the color and depth. With Orbit on, True Depth shares the headset steering path with both True VR cameras. There a physical count goes into a transient pitch accumulator. The raw vertical component is withheld from direct game processing to avoid steering twice. Tagged headset requests keep their own vertical component. The optional lock blocks manual elevation in all four cases. Both Depth theater choices keep their earlier controls.

MATH.pose[a,d,e,f,g] Native pitch in degrees is atan2(front.y, hypot(front.x, front.z)) times 180/pi. Steered pitch subtracts accepted mouse Y times 0.0015 times turning speed in percent. Clamp its sum with camera trim to the range from -60 to +55 degrees. Apply the pitch to the neutral basis, including the interocular vector. Reuse the submitted native pitch when replacing an older pair. Keep the physical OpenXR pose unchanged. Treat the mouse pitch as the neutral reference for Orbit gain.

CODE.boundary[a,b,c] The mailbox accepts recent relative input for up to 88 milliseconds. Revocation clears pending motion. Changing a map, changing the camera mode or recentering resets accumulated elevation. A temporary input pause leaves the settled steered angle intact. Suppression and headset drive require a working input filter. A button press potentially accepted as a tap can overlap the split drag threshold between four and eight counts in the world.

MEASURE.fixture[i,j,k,l,m] Six camera choices and both lock states ran in software. Across 756 simulated pairs with positive, negative and level pitch the maximum origin difference was 0.00000015 metres and the maximum axis difference was 0.00000048. Thirty of 32 selected tests passed initially. The two startup failures passed on isolated rerun at normal process priority without changing the timeouts. Keep both failures in the record.

LIMIT.field[c,i,j,l] The geometric checks cannot establish hand feel, cursor landing, inversion behavior or steady frame pacing. Check a stationary click with slight finger travel before assuming every tap is neutral. Record which input owner received the physical Y count on each side of the drag threshold.

CHECK.next[a,b,e,h,l] If the control appears inert, first check the saved lock. With a stationary headset, separately drag each button vertically, release, reverse and change Orbit. Then lean and pan at once. Identify whether the discrepancy begins at raw motion, observed pitch, pair placement or aiming before altering sensitivity.

# CTL-27 | Stuck elevation after a game camera takeover
> mixed | G46 True Depth Fixed camera death cutscene event horizontal lock stuck high forced steep pitch regrip mouse pan recovery | CTL-26 CTL-08 DEP-16 DEP-18
@a G45 src/Addon.cpp 510-538,1473-1478,1521-1541
@b G46 src/Addon.cpp 467-499,620-625,1560-1575
@c G46 src/LockedPitch.h 8-61,62-158,159-233
@d G46 src/DragAxis.h 19-80,1860-1880,2699-2722,2990-3035
@e G46 tests/LockedPitchTests.inl 1-94,95-207,209-274,275-312
@f G46 tests/LockedCameraInput.inl 1-76
@g G46 src/VrMenu.cpp 566-576
@h E STUCK45
@i E RETURN46
@j E PKG46

## Camera owner and observation

MEASURE.source[a,h] Existing post-drag summaries on G45 showed a game pitch of minus 13 degrees followed by repeated readings of minus 45. One right drag then filtered 42 vertical raw movements and centered 18 client moves in 26 frames. Peak drift was 0.02 degrees. A later unfiltered drag moved from minus 45 to plus 7.97 degrees.

LIMIT.trigger[a,h] These readings show the lock working during a stuck view. They do not establish the event identity or the trajectory between drags. No death indicator was read. A forced camera change, a collision and a changed boom length are distinct hypotheses.

CODE.owner[b,c,g] Use this return only for True Depth Fixed with the horizontal lock on. Depth theater retains its game controls. True Depth Orbit and True VR already have headset steering. The native pitch reference comes from the fresh game camera. Never derive it from the direction the user looks.

CODE.scope[b,c] Acquire a stable angle within a quarter degree over 160 milliseconds. A departure of at least six degrees must settle independently. Invalid input, a map overlay or an interruption can suspend the return. A new map, shard, instance, mount, unlocked camera, mode switch, actual stop or recenter clears the anchor.

## Physical return and safety

CODE.stroke[b,c,d] An existing hidden single-button drag carries a vertical step only after net relative mouse travel exceeds the click allowance. A matching client move needs a preceding real packet. The maximum ages are 80 and 32 milliseconds. Button edges invalidate old steps. A stationary click, a second button and a center repeat cannot generate a new pan.

CODE.feedback[c] Observe two frames after the first small step. Estimate the remaining response from the ratio of successive pitch changes and account for it before requesting further movement. Near the endpoint reserve room for continued motion. Stop at 0.55 degrees of residual, a reversed response or two unanswered attempts. Release the button before retrying a blocked return.

MEASURE.falsifiers[e,i] The fixed estimate failed 27 of 162 sensitivity cases. A single response sample missed 118 of 144 coasting cases. The first tail estimate missed four of 96 interrupted drags. Preserve the slow sweep and the post-release tail as separate checks.

MEASURE.software[e,f,i] The revised tests passed 1008 matched responses, 162 unknown responses, 144 coasting cases, 96 interrupted cases, 36 headset-driven recoveries and 12 combined raw and client paths. These are synthetic inputs. The slowest matched return took 5.8 seconds at low sensitivity and ten observations per second.

RECORD.install[j] The installed five files matched the release fixture. The normal process started the G46 player. Settings survived upgrade and the private recovery copy stays local.

CHECK.next[b,c,g,i,j] At the next natural event compare pitch and the stored angle in the Horizontal lock messages with the actual position of the character. A recovered pitch with continued high placement points to camera position or distance. Never classify a package check as a live return. Reacquire a preferred starting angle by unlocking, adjusting and relocking.

# CTL-28 | Level panning with a deliberate vertical mouse stroke
> mixed | G47 horizontal mouse jitter tilt left right pan True Depth native True VR camera drag pitch | CTL-26 CTL-27 CTL-08 DEP-16
@a G47 src/MouseTilt.h 5-61,63-116
@b G47 src/Addon.cpp 617-630,1505-1535,1550-1583
@c G47 src/DragAxis.h 21-87,139-153,1416-1464,1874-1900
@d G47 src/DragAxis.h 2513-2523,2717-2748,2953-2983,3010-3068
@e G47 src/MouseElevation.h 8-95
@f G47 tests/PanTiltInput.inl 1-80,81-162
@g G47 tests/MouseHandoffTests.cpp 885-937,1218-1250
@h G47 src/VrMenu.cpp 566-580
@i E TILT47
@j E PKG47

## Direction without delayed yaw

CODE.controls[b,e,h] Leave Lock to horizontal axis off to tilt during a pan in either immersive mode. Checking it keeps G46 recovery and the strict vertical lock. A gesture only affects physical mouse elevation. The wheel, head pose, saved camera trim and theater have separate owners.

MATH.stroke[a] Add signed relative Y to the evidence and pull the result toward zero by twice the absolute X. Start tilt only past 12 counts. A long horizontal drag accumulates no debt. During the crossing packet the surplus divided by absolute Y less twice absolute X gives the fraction of the packet actually past the boundary. The denominator is positive at a crossing.

CODE.resistance[a] Pass three quarters of admitted vertical motion with fractional carry. Suppress three counts of reversal. A sideways lead immediately blocks pitch and six counts of that lead end the tilt. A motion gap over 150 milliseconds restarts qualification. No camera displacement is generated by a timer or by flushing rejected motion.

## One physical owner

CODE.native[a,b,c,d] With True Depth and Orbit off, GW2 retains the camera. Replace just the relative Y of a captured physical stroke. A corresponding client message can consume approved travel once within 48 milliseconds, bounded by the observed displacement and its sign. A large cursor restore cannot independently request tilt.

CODE.steered[b,c,d,e] In True VR and head-steered True Depth keep the native hidden drag level. Route allowed Y into the existing pitch mailbox. Split steering qualifies the leading press and subsequent movements under the same grip ID. Left and right steering still consume the original X. Head commands remain tagged separately.

CODE.boundaries[a,b,c,d] Revoking pitch during a late picture or cursor action keeps the physical pan filter active while the immersive session owns the mouse. The route serial, physical button edge or new split grip separates strokes across camera, map, focus and recenter boundaries. Never reuse approved client movement from another stroke.

## Evidence and open tuning

MEASURE.replay[f,g,i] The software fixture rejected all pitch in 12288 sideways and diagonal packets containing 280984 absolute input Y counts. In 24 vertical cases 192 counts produced 135 in the same direction. Another 176 sloped strokes covered signs and batching. Eight button and camera combinations exercised strafing, raw and client delivery. Split steering and tagged head movement have separate checks.

RECORD.package[i,j] The 23 selected checks passed. An isolated upgrade, downgrade, second upgrade and removal verified the release setup with G46 as recovery. These checks do not observe a live headset.

LIMIT.device[a,f,i] Counts per millimetre depend on the mouse. A synthetic stroke cannot determine how far a player's hand must travel or diagnose a change in observed pitch with no admitted input.

CHECK.next[b,d,e,h,i] Compare a broad pan, a deliberate tilt during that hold and a return to level movement with each button. If the view still rises while filtered Y is zero, separate observed GW2 pitch, camera collision, event control and headset pitch before raising the threshold.
