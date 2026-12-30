# LIFE-01 | Which state says the player is in the world?
> player | MumbleLink tick phase character select world loading map gap | LIFE-02 LIFE-03 LIFE-06 LIFE-07 CTL-01 HUD-01 SRC-07
@a P src/GamePhase.h 12-36,39-58,61-87
@b P src/MumbleUi.h 7-14
@c P src/Addon.cpp 2242-2250,2258-2269,2336-2344,2399-2419
@d P src/Addon.cpp 1713-1720,1742-1757,2176-2191,2491-2518
@e P tests/LabControl.h 73-87,98-110
@f P src/TravelScreen.h 7-25
@g P tests/UxTests.cpp 185-214

## Public game phase is a time-filtered estimate

CODE.sample[a,c] Each pulse reads GameLink and exchanges two draw flags accumulated by moment callbacks. The flags are set for WORLD_FINISHED and UI_FINISHED before the lab control checks thread eligibility. GameLink reads tick at byte four and map, UI and process at offsets 28, 48 and 80 from context byte 1108. A null link yields a zero record.

CODE.tick[a,b] Phase starts at Starting. A nonzero process ID must match this process. The first tick seeds comparison. A subsequent different tick establishes entry. While the PID matches and that change is at most 300 ms old on the phase clock, UI bit one selects Map, otherwise World. Both count as playing. A stale still value cannot establish the first world.

MATH.clock[a] Each positive time increment contributes at most 100 ms. Draw accumulators rise by that amount when evidence is present, fall by four times it otherwise, and saturate between zero and 5000 ms. Away from either bound, growth needs more than 80 percent supporting time under those capped intervals. A two-second wall-clock hitch contributes at most 100 ms.

CODE.inference[a] Before first entry, a second of accumulated world or UI evidence, or three seconds of posts without service, can infer CharacterSelect. After entry with stale tick, service plus 3000 accumulated ms of world drawing can infer the same phase. With no world draws, Loading needs 300 ms, or 1000 ms when already at CharacterSelect. A cutscene can resemble a logout.

## A picture has a different state

CODE.panel[d,e,f] LabControl tracks overlayThisPost, worldThisPost and a retained mapInterface. It can hint WorldMap without a current world. Outside gameplay with no world and geometry wanted, it can hint Loading. Addon also considers Phase::Map without a current world. Verified panel layers override these hints when categorizing the actual picture.

CODE.sequence[c,d,e] The post callback finishes existing panel and HUD observations, pulses phase, captures the outgoing frame, then arms the next panel observation. A nonordinary screen or a withheld world discards pending world projection. A callback can therefore contribute to phase evidence without delivering a usable stereo input.

LIMIT.log[a,c,d] The phase-change log contains old and new names, tick age, link ownership, drawing evidence, map and cursor state. It fires on a phase change. It cannot count every overlay frame or certify the submitted image. The text-entry shortcut gate also reads the game UI only while playing.

CHECK.cross[a,c,g] Reproduce the UxTests sequence with a stale own tick, a moving foreign tick, then a new own tick. Only the last should establish World. Freeze the tick through one long hitch and then many short posts without world draws. Compare phase clock age against wall time. An instantaneous jump to Loading on the single hitch violates the capped clock.

# LIFE-02 | Automatic startup, cancellation and retry accounting
> player | headset watch countdown auto start lost blocked held reconnect | LIFE-01 LIFE-09 HUD-08 XR-01 XR-14 OXR-01 USER-03
@a P src/HeadsetWatch.cpp 9-40,42-65,69-96
@b P src/HeadsetWatch.h 13-32,34-42
@c P src/AutoStart.h 12-50,54-104
@d P src/Addon.cpp 2204-2239,2344-2366,2379-2390
@e P src/Addon.cpp 1681-1711,1983-1992,2133-2158
@f P tests/UxTests.cpp 218-258,259-290,291-305

## The watch is a hint from the desktop

CODE.detect[a,b] HeadsetWatch first tries XR_RUNTIME_JSON in a 1024-wide-character buffer, then the machine OpenXR ActiveRuntime registry value. It lowercases the manifest filename and searches for steamxr, oculus or virtualdesktop. A missing name yields Absent. An unrecognized nonempty name yields Unknown.

CODE.process[a] For SteamVR it tests vrcompositor.exe, reporting Absent on a miss. OculusDash.exe and VirtualDesktop.Server.exe produce Present for the corresponding runtime, Unknown on a miss. Process snapshot failure behaves as a miss. A running process name cannot establish that a headset can be located, a graphics session created or an image shown.

CODE.watch[a,c,d] A change in whether scanning is wanted resets sign to Checking and advances a revision. A below-normal-priority worker discards obsolete scan results and normally waits three seconds between scans. Automatic startup wants scanning only when enabled, inactive and outside Blocked. Its update runs only if the busy state stayed consistent across the pulse.

## A retry interval precedes a new countdown

CODE.start[c,d,e] Eligibility needs CharacterSelect or playing, the exact foreground game window, an acceptable sign, at least 5000 ms since initial update and any retry deadline reached. Present qualifies. Unknown allows one automatic attempt until reset. An eligible Watching update starts a 3000 ms countdown. Losing eligibility cancels it. Success chooses the stored mode and requests startup on the capture path.

CODE.loss[c] NoHeadset uses retry waits of 10, 20, 40 and 60 seconds. Lost uses ten seconds, resetting failure history when the previous run lasted at least 60 seconds. A fifth counted failure enters Held. For a persistent Present hint the shortest first retry after NoHeadset therefore includes about ten seconds of delay and three seconds of countdown.

CODE.stop[c,d] A manual stop or cancellation enters Held. None, Stopped and Closed also lead from Running to Held when the session ends. Other unhandled endings enter Blocked. A continuous Absent interval of at least ten seconds clears failures, retry and the unknown attempt and returns Held to Watching. That absence branch does not clear Blocked.

CODE.override[c,d,e] Switching the option off while inactive clears a nonrunning automatic state. Enabling again can rearm Watching. A manual start calls started, resetting retries and automatic ownership. An automatic NoHeadset error can consequently appear as a waiting message whereas a manual failure is eligible for the stopped warning.

CHECK.retry[c,d,f] Feed the automatic-start state machine Present and ready in front. Interrupt countdown with another foreground window and verify a fresh countdown on return. Cancel and test five seconds of absence versus eleven. Then compare repeated short Lost runs to runs exceeding 60 seconds. UxTests encodes these distinctions. None of these simulated signs verifies actual runtime availability.

# LIFE-03 | Recognizing map, loading and character artwork in draws
> player | PanelCapture pass atlas loading painting map character select | LIFE-01 LIFE-04 LIFE-05 LIFE-07 SRC-09 CAP-03
@a P src/Addon.cpp 1713-1720,1876-1889,2176-2192,2491-2518
@b P tests/DrawSurvey.h 593-624
@c P src/PanelCapture.h 12-41,55-89,90-107,133-155
@d P src/PanelCapture.h 176-209,211-246,249-274
@e P src/TravelScreen.h 7-30
@f P src/Bridge.cpp 348-355,425-440,452-455,539-563
@g P tests/StageTests.cpp 298-330,334-380,844-853

## A picture is captured before a revealing draw

CODE.arm[a,b,d] nextPanel arms capture for the next Present when capturing outside demo with a swap chain and either map evidence, a nonplaying phase or no current world. It passes dimensions, map hint and any staged portrait view. The indexed draw hook observes the active immediate context before issuing the draw. A captured image therefore ends just before the identifying operation.

CODE.limits[c,d] The collector admits full-size single-sample single-array BGRA8 targets in UNORM, TYPELESS or UNORM_SRGB. It abandons inspection beyond 1800 events. Outside the map, no cards or painting after 32 events can end the search when that guard is reached. Its UI stride set is 32, 56, 80 or 64 bytes. Device or extent changes reset texture and model state.

CODE.loading[d] During the first twelve events, a stride-56 six-index draw using a source at most eight pixels on both axes can start a swatch. A later qualifying source at least 512 by 256 on the same target establishes artwork. Wide strips at least 512 pixels across and at most 64 tall stay with the matte. The next eligible UI draw permits a saved loading row even under a stale map hint.

CODE.map[c,d] A map tile sequence uses stride 72 and six indices. Switching the painting target restarts the card count. A stride-32 draw back on the painting saves row zero before labels. A later stride-32 transfer from the painting to a different full target arms mapCopy. A subsequent eligible draw on that destination saves row one after the transfer.

CODE.portrait[d] Character artwork also uses stride-72 cards. A large prior card and at least two accumulated cards allow the first bank. A second bank waits for the first and nextMiddle, initially ten. A completed portrait adjusts nextMiddle to half the previous card count rounded up and constrained to three through 96. The actor boundary fills any absent early banks.

## Publish only a complete set

CODE.complete[a,c,e,f] Rows stack vertically, each occupying a whole image. done requires a matching row count and every bit in the filled mask. Bridge accepts an atlas only on a nonstereo packet with matching panel class, dimensions, device and BGRA8 UNORM format. The final game picture travels separately as plane zero and the atlas as plane one.

MATH.capacity[e,g] Width may reach 16,384 and stacked height 16,384, with total pixels capped at 48 times 1,048,576. A six-row 3840 by 2160 portrait uses 49,766,400 pixels and fits. A six-row 4096 by 2160 portrait stays below the height cap but exceeds the pixel cap. Empty dimensions and mismatched classes fail.

CHECK.sequence[b,c,d,g] StageTests marks synthetic draws with distinct values. It expects the fourth painted value under loading and map rows eight and twelve before the top controls. Split the swatch and artwork across targets or split a partial map across frames. Neither should publish layers. Verify the original game render target remains bound.

# LIFE-04 | How a layered picture keeps one clickable rectangle
> player | panel surface map labels relief portrait room stored pane | LIFE-03 LIFE-05 LIFE-07 HUD-06 HUD-13 DEP-02 XR-06
@a P src/Session.cpp 423-452,514-540,799-815,1047-1058
@b P src/CurvedScreen.cpp 35-89,95-117,122-165
@c P src/CurvedScreen.cpp 294-325,375-413,417-440
@d P src/PanelSurface.h 10-29,33-59
@e P src/TravelScreen.h 9-30
@f P tests/StageTests.cpp 814-853,878-916,933-953,1014-1034

## What survives a missing layer

CODE.pane[a,c] storePane ignores the same sequence and generation twice. It first stores the final color in a private image. Failure clears the pane, layer images, identities and cursor. A successful color store updates sequence and generation and attempts the atlas separately. A rejected atlas resets PanelImages without canceling the successful flat image.

CODE.texture[c,e] PanelImages checks row count against validLayers, full stacked dimensions, BGRA8 UNORM, one sample and one array element on input. It copies each horizontal strip into mip zero of a corresponding texture-array slice then generates mipmaps. Transparent add-on sheets skip this layered path even when a stack is available elsewhere.

CODE.passes[c,d,e] One loading row plus final picture yields two passes. Two map rows yield three. Both five-row and six-row portraits use five physical surfaces. The sixth row carries the second actor eye. CurvedScreen chooses row three for left and five for right on stereo portraits, otherwise four for the shared actor snapshot.

## Distance and composition must agree

MATH.ratio[d] Center distance is the norm of horizontal forward distance and vertical height after tilt and translation. Above 0.05 m the plane factor is one plus requested offset divided by the larger of center distance and 1.45 m. The factor scales nominal metres, forward and lift together. Below that floor on the denominator the realized physical relief shrinks.

MATH.offset[d,f] With sufficient center distance, loading foreground comes 0.142 m forward. Map labels and controls come 0.048 and 0.156 m forward. Portrait sky, middle and near artwork sit 0.290, 0.196 and 0.104 m behind the actor. The controls sit 0.184 m in front. These offsets include the built-in gain of two.

CODE.sample[a,b,d] The front mesh determines the projected point. Per-eye rays intersect the scaled lower surfaces and undo curvature and bulge for their image samples. All layers share the same neutral angular coordinates. PanelSurface::hand selects map label distance unless on a menu. Other cases target the front pass. This permits a single original game client coordinate system.

CODE.delta[b] change ignores maximum encoded RGB difference below 0.0009. Otherwise linear colors and an estimated coverage reconstruct a premultiplied difference. Map adds a label delta between rows and then controls relative to the last row. Portrait compares controls to neutral row four, handles sky support and fades the outer rim. Imperfect separation is possible where neighboring paintings differ only slightly.

CHECK.lean[b,c,d,f] Project a known marker from several passes with zero lean and then lateral displacement. StageTests expects less than 0.001 neutral shift, a worst marker error below 0.6 pixels across its checks and measurable separation when leaning. Deliberately mismatch strip width and verify the array resets. A flat fallback retaining an old stereo eye would violate storage isolation.

# LIFE-05 | A character model can be stereo inside painted scenery
> player | portrait preview stereo model calibration lighting replay fallback | LIFE-03 LIFE-04 LIFE-07 EYE-01 SRC-09 XR-06
@a P src/PanelCapture.h 98-132,140-185,249-267
@b P src/PortraitView.h 8-34
@c P src/PortraitStereo.cpp 18-64,127-187,189-225,228-298
@d P src/PortraitStereo.h 32-51,54-63
@e P src/PortraitLighting.cpp 38-80,85-123,130-172,175-204
@f P src/Session.cpp 1056-1058,2211-2216
@g P src/Addon.cpp 2176-2191
@h P tests/StageTests.cpp 544-554,574-628,724-754,765-803

## Identify a preview and recover its depth response

CODE.order[a] After painting cards, the collector tracks the first model batch by index count, first index, base vertex and stride through depth-only and auxiliary passes. A four-index stride-20 draw into full-size R32_FLOAT can expose the preview depth input. On the original painting it accepts a matched batch or a stride-40 or 56 draw over twelve indices as the actor boundary.

MATH.eyes[b,f,g] Staged portrait status feeds the next capture a measured PortraitView. The default horizontal offsets are plus or minus 0.032 divided by 1.8. Measurement requires finite positions, center distance at least 0.1 m and physical half-baseline between 0.016 and 0.05 m inclusive. Common lateral and projected vertical displacement is limited to 0.145 m before adding signed eye offset. Division uses at least 1.45 m distance with vertical bulge correction.

CODE.sample[c,d] Calibration accepts a full-size, single-sample R24_UNORM_X8_TYPELESS depth view at mip zero. A bound compute shader or any of the first three compute unordered-access outputs blocks the dispatch. A single 16 by 16 thread group samples a weighted 64 by 64 region around normalized (0.5, 0.465). Weight sum must exceed 30 for a measured mean of one minus depth.

MATH.transform[c,d] Focus is one minus 0.98 times that mean. A mean strictly between 0.001 and 0.5 yields gain min(700, 4.92 divided by mean), otherwise zero. Observer offsets receive a 1.4 multiplier and horizontal aspect correction. Prior reads the earlier mean and Store updates it. A valid dispatch alone can therefore yield zero disparity.

## Refuse an unsafe replay as a unit

CODE.targets[c,d] start copies a matching BGRA8 UNORM painting into both private targets and clears both depth buffers. Replay requires a callable indexed triangle list and at most 512 draws, with no existing geometry shader, geometry constant buffer at slot zero, stream-output target, extra color output or conflicting writes. Noncard geometry needs a compatible depth view, state and shader link.

CODE.light[a,e] Auxiliary surface replay can use a prior lens only when the preceding batch identity matches. Fullscreen resolve and shading require a single eligible output, matching source resources and a replaced slot zero. They rebuild eye-specific distance and lighting images. A model draw referencing detected lighting fails if that lighting was not built or appears twice. The first qualifying sequence may only prepare the next frame.

CODE.commit[a,c,d,e] Failure or exception during active replay calls finish. Completion requires active replay and a depth-writing model draw. At the final blit the collector attempts rows three and five for the two eyes, falling back to a shared portrait if the pair cannot be completed. Decorative cards use the painting path. The neutral row remains available for control separation.

CHECK.preview[h] StageTests compares hidden surfaces, an expected 14-pixel synthetic disparity within one pixel, exposed background on opposite sides, lean and roll, and original target restoration. Remove the shader link or prepass for one frame, then restore it. Expect a shared portrait in the missing frame and a fresh pair afterward. Test lighting mismatches separately from geometric disparity.

# LIFE-06 | Suspend a world, keep an instance, or retire both?
> player | pause map debounce shard instance interruption gameplay continuity | LIFE-01 LIFE-07 LIFE-09 BUS-12 CTL-01 XR-11
@a P tests/MapPause.h 11-54,59-71
@b P tests/LabControl.h 71-87,98-111,724-757,771-785
@c P tests/LabControl.h 320-376,382-385,414-424,446-479
@d P src/Addon.cpp 1876-1889
@e P tests/LabTests.cpp 223-251,252-268
@f P tests/LabEyes.h 791-803

## A map name alone cannot establish continuity

CODE.identity[a,b] WORLD_FINISHED reads a map ID, shard, instance and process from the Mumble context. A nonzero map and our process are required. All four fields must match for continuity. Mount and map-open state travel alongside the identity. Changing mount can prioritize learning. Opening the overlay suspends capture while leaving the underlying identity intact.

CODE.interrupt[b,c] Either a map pointer or the finished world's map bit can post overlayOpen even from a rejected callback. Accepted observations also reject incomplete worlds, including those missing a camera, linear depth or context, invalid dimensions outside one through 16384, a nonpositive or nonfinite far distance or invalid lens. Subsequent observations wait while change bits remain pending.

CODE.retire[b,c] The tick exchanges accumulated changes, invalidates completeWorld and mapReady and clears continuity. Changed identity, a changed surface on the armed context, or a renderer change can retire the capture outright. Ordinary interruption can pause only an established walking capture with valid identity. Establishment requires more than one capture or permission to recapture the first.

## A missing heartbeat differs from an explicit interruption

CODE.heartbeat[a,c] Gameplay for the feed needs a Nexus link, its IsGameplay flag and a fresh complete world this tick. A false flag with link present can be bridged for strictly less than 180 ms from the first qualifying dip. This requires continuing, complete, valid, unparked, established, unpaused and nonmap observations each younger than 150 ms. A missing link or sample breaks that bridge.

CODE.age[a,c] With gameplay or continuity and a nonfuture timestamp, the unpaused feed accepts age through 1000 ms. Otherwise a known established world can pause. A first calibration still in flight with a prior nonfuture observation, valid identity and no map can also pause through this path. Missing prerequisites retire it. The explicit change-bit path has its own stricter establishment test.

CODE.pause[b,c,d] pauseWorld stops scheduling, ends the surface collection, remembers any interrupted refresh and records the last uninterrupted capture. Polling continues while paused. Addon can suspend the desk during a withheld walking frame. A paused feed needs mapReady, gameplay and a world strictly younger than 150 ms to resume. Failed import or failure to restart the interrupted refresh retires the world.

CODE.heading[f] Missing projection during a screen can release the heading signal while preserving alignment under lockHeading in continuous avatar-follow mode. An unlocked interruption clears orbit, alignment, walk, seat and boom state. A full recenter also forgets scenery. A still-visible image alone cannot establish heading continuity.

CHECK.edge[a,c,e] Hold identity fixed and replay complete observations 179 then 180 ms into a Nexus dip. On resume bracket ages 149 and 150 ms. Change only shard and repeat with perfect timing. A resumed old instance in that case implicates identity handling before debounce or display.

# LIFE-07 | The world map closes on a usable view
> player | map grace room stage character painting held world fade theater | LIFE-03 LIFE-04 LIFE-06 LIFE-08 HUD-08 DEP-01 BUS-12
@a P src/VrStage.h 14-42,46-82,83-115
@b P src/Addon.cpp 1876-1889,2415-2419
@c P src/Bridge.cpp 452-455
@d P src/Session.cpp 514-540,1848-1898,1938-1952
@e P tests/StageTests.cpp 173-212,213-246,250-275

## Coverage and replacement are separate decisions

CODE.input[b,c,d] Map callbacks provide progress, or one for MAP_OPEN. Each capture exchanges the pending value back to one. Bridge clamps finite input to zero through one and substitutes one on nonfinite input. Session steps VrStage with the classified panel, color availability, last live result, current ability to hold scenery, focus conditions, travel state and incoming and stored layer types.

MATH.open[a] With a colored map and no overriding transition, t is progress minus 0.45 divided by 0.5, clamped to the unit interval. Pane target is t squared times (3 minus 2t). Room target is 0.62 times pane target. At progress 0.70 those targets are 0.5 and 0.31. A map can already update the stored picture with both targets still zero.

MATH.ease[a,d] Each channel approaches its target by at most elapsed milliseconds capped at 34 divided by 220. A single long hitch advances at most about 0.155. No live or held scene forces room to one. A theater screen overrides both outputs to one after the step. Whether a new pane is copied still depends on takesImage.

## Preserve the last verified painting selectively

CODE.portrait[a,d] After portrait layers, an unlayered loading hint or ordinary theater frame with neither travel nor live view gets 425 ms to resolve before accepting a replacement. Verified incoming artwork breaks that gap immediately. Losing the active stage or anchor instead resets stage, stored images, notice, travel and entered state.

CODE.return[a,d] With a stored map, no layers arriving, no travel and no theater, ordinary color can represent the outgoing city. VrStage refuses replacement and keeps the map until live returns. The release latches during that return so a brief missed pair with holdable scenery does not restart the fade. With no live or holdable view the map can cover again.

CODE.uncertain[a] A map hint below 0.95 open can also represent return. At or above 0.95, missing layers under the same hint get 850 ms of grace. Persistent uncertainty then admits replacement color. A plain ordinary return with a stored layered map has no corresponding deadline. A six-second wait can still preserve that map.

CODE.wait[a] Outside those exceptions, ordinary missing-live with a held scene and no travel gets 1500 ms before accepting flat color and targeting room 0.62. Background patience is 5000 ms. Background with minimization or unavailable color suppresses expiry. Returning to foreground restarts that waiting clock. No scene and no live view can accept ordinary color immediately.

CHECK.trace[a,d,e] Log stored layers, incoming layers, progress, prior live, scene, takesImage and both blend values. StageTests distinguishes a long cold return from a missing map pass at full zoom. Repeat the same elapsed time with ordinary and fully open map hints. The replacement decision should differ even when both panes still appear opaque.

# LIFE-08 | What releases a travel painting?
> player | TravelScreen qualify artwork hold arrival materials candidates | LIFE-03 LIFE-07 LIFE-09 EYE-01 XR-06
@a P src/TravelScreen.h 36-68,70-111
@b P src/Session.cpp 525-540,1858-1889,1903-1952,1962-1966
@c P tests/LabEyes.h 807-810
@d P src/WorldThread.h 717-723
@e P tests/WorldTransitionTests.cpp 1095-1122,1123-1146

## Qualification protects against a false loading hint

CODE.start[a,b] The travel record stores sequence, dimensions, timing and flags. The actual image is Session's pane. A newly stored loading frame with geometry selected calls presented. Duplicate generation and sequence with a pane skip the store. A different serial before arrival confirms the hint. A single packet marked with loading layers confirms immediately and also sets artwork.

LIMIT.confirm[a,b] Session passes the incoming layer type to presented after a successful color store. This does not require the separate layer upload to succeed. A verified source can therefore retain the long artwork policy even if only the flat final color remains available. Inspect both source classification and stored layer state.

CODE.qualify[a] Returning color before 120 ms with an unconfirmed hint cancels the hold. After artwork, unlayered loading and map hints classify as Ordinary, protecting against stale flags. A true map or character panel with color resets travel. Deselecting geometry resets it too. Loading with color returns false from hold without itself clearing the saved sequence.

CODE.timeout[a] Arrival begins on the first qualifying color beyond loading. Unverified travel expires at 20,000 ms from arrival. No returning color means that timer has no starting point. Verified artwork has no corresponding arrival deadline. A new presented image after arrival starts another sequence. A backward clock relative to first or arrival can invalidate the previous state.

## The earliest world can still be hidden

CODE.ready[b,c,d] While travel is active in continuous nonpanorama mode, a projected result on the world thread also needs a current pair with sequence at least two. The direct path checks shown at least two. Arrival materials qualify with overlays disabled, a mode other than solidSurfaces, basic geometry, or both paired and fxLoaded statistics. WorldThread publishes this result in status.

CODE.material[a,b] First ready starts a 500 ms grace period. Missing optional materials within that period clear the candidate and keep holding. A nonready sample also clears the candidate, leaving firstPair in place. At the deadline a ready view can start qualifying even with those materials missing.

CODE.release[a,b] A ready candidate needs another ready evaluation within 125 ms inclusive for inferred travel or 500 ms for artwork. The predicate compares timestamps, with no distinct pair identifier argument. A held projected result is reported as staged. It does not set wasLive, and a nonprojected completion invalidates the head sample. The following stage step still governs visual fade.

CHECK.clock[a,e] Reproduce the WorldTransitionTests cases with one unconfirmed sample, two serials and one verified painting. Advance well beyond 20 seconds with returning color and no ready pair. Only the verified case should still hold. Then feed ready with missing materials at zero, 499, 500 and 512 ms relative to firstPair. Release should occur on the final sample.

# LIFE-09 | When a fresh world is stable enough to calibrate
> player | WorldArrival delay settle lens startup travel rebuild projection | LIFE-06 LIFE-08 LIFE-10 CTL-09 SRC-08 USER-03
@a P tests/MapPause.h 76-113
@b P tests/CaptureProjection.h 9-25
@c P tests/LabControl.h 212-213,235-256,257-291,292-307
@d P tests/LabControl.h 382-410,493-515,617-647,771-777
@e P src/Addon.cpp 803-805,1331-1336,1635-1655
@f P tests/LabTests.cpp 185-222

## Arrival and lens settling run in parallel

CODE.require[a,d,e] queueStart clears arrival history. Pending startup calls WorldArrival::ready only with a qualifying completion flag when a fresh complete world, running control, source readiness, gameplay link, IsGameplay and draw installation coincide. The game post supplies source readiness from immersive capture and display.worldReady. The saved world timestamp comes from a finished moment.

CODE.gap[a] Invalid identity, open map, incomplete observation, zero or future stamp or age at least 150 ms clears the candidate. A different identity, backward stamp or at least 150 ms between qualifying stamps starts a new world with a fresh first timestamp. Repeating the same stamp cannot accumulate arrival time.

MATH.compare[a,b] Projection equality requires identical width and height, both lens tangents and far distance. Scalar tolerance is 0.00001 times the absolute reference value with both operands finite. Comparison uses the retained reference. Two increments of 0.000008 to a tangent near 1.26 can pass individually yet exceed tolerance cumulatively because a matching frame does not advance that reference.

CODE.quiet[a] A mismatched projection restarts steady time. A new world or extent resets lensSteps. Other mismatches with a changed lens increment it up to two. Quiet time is 350 ms until two such steps and 700 ms thereafter. Total elapsed must meet sceneryDelay and either meet quiet time since the latest mismatch or exceed the delay by at least 1500 ms.

## Restarting extends the observation window

CODE.backoff[c,d] A first capture missing calibration or producing markers without new eligible draws can requeue walking. A later nonscan empty frame gets a retry per capture before the needsNewView branch can requeue it. waitForScenery ends the capture, preserves shadow preference, clears retry reporting and doubles the delay up to 2800 ms. A current pair with shown at least two restores 350 ms.

MATH.bound[a,c] At the maximum delay a single lens change at 2400 ms can still allow entry at 2800 ms with 400 quiet milliseconds. Continued lens motion can reach the alternate condition at 4300 ms. This bound applies within one uninterrupted valid candidate. Repeated missing draws or map changes can postpone entry indefinitely.

CODE.device[c,d,e] Even after qualification, a closed producer must be retired and allow resetCapture. The swap-chain device must match the watched device and any prior source. A mismatch cancels pending startup with a game-restart reason. Successful setup clears capture counters and starts continuous walking. The ready log additionally requires projection, walking, a current pair and an active avatar.

CHECK.arrival[a,b,f] Repeat LabTests with fixed 100 ms observations, two lens changes then a plateau shorter than 700 ms. Vary only the final interval to create a 150 ms gap. Read first, steady, lensSteps and last. Accepting the plateau too early and inheriting a stale first timestamp are distinguishable failures.

# LIFE-10 | Retry, restore, park and rebuild the view
> player | recovery queueGrace basic geometry effects timeout fallback rebuild | LIFE-06 LIFE-09 EYE-01 BUS-08 XR-12 USER-03
@a P tests/GeometryStart.h 58-116
@b P tests/LabControl.h 16-36,171-173,212-248,257-276
@c P tests/LabControl.h 309-319,487-516,611-647,678-722
@d P src/Addon.cpp 629-634,1331-1336,1635-1655,1995-2012
@e P src/Addon.cpp 2017-2044,2097-2106,2204-2230
@f P src/VrMenu.cpp 874-882
@g P tests/DrawBatchTests.cpp 1755-1788,1794-1801

## Deadlines distinguish progress from a stopped producer

CODE.budget[a,b,c] The ordinary walking timeout is 20,000 ms for the first capture or a scan, 5000 ms through capture three otherwise, then 1500 ms. Nonautomatic capture uses 20,000 ms. The first allowed effect layer needs full geometry, capture above three and a prior reported pair ID at least two and below capture. Its first two capture numbers receive a minimum of 5000 ms.

CODE.pending[a,c] At expiry, GPU waiting, current processing, backlog or a narrowly defined import queue can extend a short budget once to 5000 ms. The queue check needs walking, a post-map report, ready publication, capture above three and nonzero reported ID equal to consumed. It accepts one capture ahead or two with the intervening capture imported. Unavailable source meanwhile refreshes the waiting deadline.

CODE.retry[a,b,c] recoverOrStop logs imported, consumed, displayed, failed and basic state. An unparked, unpaused walking run with full geometry and no prior recovery can restart once in basic geometry. A retry after captures one through three or with pending work is eligible to restore effects. A later failure without pending work can leave effects off through that run.

CODE.restore[a,c] Automatic restoration needs walking, ready source, neither parking nor map pause, at least 24 captures and a reported surface ID of at least 24. Restoration clears basic state but leaves recovered set. Another failure in that state cannot claim a second automatic recovery. A failure outside the retry route, such as unavailable ordinary refresh, can end capture directly.

## What the player can change

CODE.fallback[b,c,d] For ordinary walking, captureFailed ends the geometry producer, clears request and waiting state and requests discard. The post sends wantsGeometry to XR. With VR still running the menu can report Depth and the failure reason. A stopped capture has a separate log prefix. Choosing a True VR mode can start another attempt.

CODE.park[b,d,e] Selecting Depth deliberately can park an existing walking capture when healthy, unpaused and without an interrupted refresh. This disables show and scheduling. Returning to geometry clears parked, resets earliest and restores show and continuous. Other transitions can end the producer or simply cancel a request that has yet to capture anything.

CODE.rebuild[b,e,f] Rebuild the view acts only with running geometry, service available, world ready, no map pause or pending start and captures or a closed producer. It resets startup recovery and scenery delay, ends an open producer and queues a fresh arrival. It does not itself replace the XR session, change the selected mode or reset the player's configuration.

CHECK.queue[a,c,g] Reproduce capture 170 with displayed and consumed 168. Vary imported from 168 to 169 with publication ready. Only the second queue qualifies. Ask twice for grace on the same capture and expect 3500 then zero. Compare restoration at reports 23 and 24 and a second recovery request after restoration.
