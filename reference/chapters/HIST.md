# HIST-01 | When an old world may serve a new eye pair
> player | SceneGate SceneContinuity BackgroundAge delayed staleAfterMs maxAge hold mapThrough canHold withholdDisputed | BUS-01 EYE-01 EYE-11 HIST-02 HIST-04 TIME-01 XR-01
@a P tests/LabControl.h 231-259
@b P tests/LabEyes.h 82-88,150-184,188-211,633-657
@c P tests/LabEyes.h 791-809,953-975,1133-1154,1217-1252
@d P tests/LabEyes.h 1295-1303,1312-1326,1361-1395,1406-1443
@e P src/SceneGate.h 10-30

## Four times and two different gates

CODE.time[a,b,c] A new live scene gets liveTime_ from the incoming capture. Adoption and progress get the current tick. Preparation compares now against liveTime_. The held record separately saves pairTime_. Walking sets staleAfterMs to the larger of 650 ms and integer 1000 / max(1,refreshHz) plus 250 ms.

CODE.import[b,e] Missing ticket vertices or a missing requested comparison view marks an import incomplete. An existing live view can survive this refusal. The optional withholdDisputed path starts off. If enabled, fit conflict can withhold at most two disputed imports while the shown walking capture is no older than half the stale threshold and elapsed withholding is under 250 ms.

CODE.exhaust[b,e] Once the conflict gate runs out of allowance it stays spent until an undisputed call resets it. Withholding can cut the incoming animation journal. A complete disputed import can update progressedAt while leaving the old world intact. Progress alone cannot identify adoption.

CODE.background[b,c] In the background the age limit rises to at least 1500 ms. On return the extension clears when age is within the ordinary bound or 2000 ms have passed since background observation. An active chase above ordinary age can be flagged delayed even before the extended threshold makes it late.

## Separate continuity from permission to act

CODE.bridge[b,c] SceneContinuity needs a nonlate sample in the same generation first. A late one can bridge only with capture and adoption in order, less than 1000 ms since adoption and less than 2000 ms since capture. The caller requires preferred submission, live chase, sequence above one, valid player, visibility and no menu, retired map, failure or discard.

CODE.block[c,d] Blocked or unbridged late continuous views outside manual mode are stale. Hidden or stale preparation releases the consumed sequence, sets shown to zero and returns false. A delayed live pair can still draw, but suppresses new history measurement, hand readiness and the ordinary heading publication path.

CODE.hold[c,d] canHold requires the current saved sequence, nonempty live geometry, visibility, continuous remembered views and no failure, discard or panorama. A stale eligible scene skips the usual beginPair and animation update. hold restores timing, options, observer, orbit, heading and offset, marks replay delayed and relocates the orbit using the supplied eyes.

CHECK.clocks[b,c,d] With 650 ms ordinary limit, an established generation, capture at 1000 and adoption at 1400, compare now 2399 and 2400 ms while active. The former can bridge. The latter reaches the adoption cutoff. Inspect stale, hold eligibility and pointer readiness independently. A visible held view cannot establish a fresh interaction pose.

# HIST-02 | Matching feet, camera and orbit to one pair
> player | WalkAvatar WalkTravel WalkFollow WalkAnchor SeatPose CameraTrack OrbitSample WalkingPosition lateFeet | EYE-02 HIST-01 HIST-03 HIST-12 CTL-01 XR-01
@a P tests/WalkAnchor.h 18-48,70-80,104-166,173-198
@b P src/CameraTrack.h 199-243,245-268,275-293
@c P tests/LabEyes.h 735-787,1252-1288,1349-1352,1534-1547
@d P tests/WalkAnchor.h 203-227,267-301,331-345,469-523
@e P tests/WalkingPosition.h 9-31
@f P src/Addon.cpp 2204-2225
@g P tests/DrawBatch.h 1808-1814
@h P tests/LabControl.h 240-254,829-836,1038-1052
@i P src/Addon.cpp 2163-2167,2216-2223

## Distinct measurements of movement

CODE.feet[a,g] WalkAvatar::read uses the linked position only with a camera and outside a map screen. The avatar must lie within 42 metres of the camera. At world finish WalkTravel can compare consecutive reports up to 500 ms apart. Horizontal motion of at least .004 metre with vertical change no greater than horizontal plus .025 qualifies as lateral.

CODE.step[a] Over up to 85 ms the ordinary step requires total distance at most min(.60,.04 + .020 × elapsedMs) metres. Longer intervals allow up to min(8,.04 + .020 × elapsedMs) for movement classification. A report may carry previous view and travel without populating a short step. The optional several report check also considers learned speed.

CODE.track[b] CameraTrack::record joins samples only across the same generation with positive spacing through 65 ms, or 100 ms for mouse pan, finite desk angles changing by less than .55 radian and compatible spatial motion. A rotating arm can preserve continuity despite camera travel. at rejects negative ages, ages above 100 ms and generation mismatch.

CODE.align[a,b,c] SeatPose resets on mode or generation change. Updated desk and position require a valid finite desk sample no earlier than the packet or prior tick. WalkFollow separately accepts newer feet only within min(8,.5 + .04 × elapsedMs) metres of scene position. An admissible earlier update can survive a missed report within one generation.

## Build a level tracking frame

CODE.origin[c,d,f] Mode choice maps Fixed to origin zero and Orbit to two. The observer uses forward (−sin yaw,0,cos yaw) when desk yaw exists. Otherwise the first adequate horizontal camera direction can lock. The helper also supports origin one with a saved arm. Orbit can use a current camera position within 42 metres of the avatar.

CODE.orbit[c,d] The pair uses a tracked arm when aligned and recent enough, otherwise an arm read from the captured camera and player. Orbit combines both eye quaternion directions. It rejects near vertical ambiguity, clamps pitch from −60 to +55 degrees and limits descent against the starting height before placing a common observer.

CODE.coordinates[c,d] place converts the observer into the source basis and measures its distance from the frustum sides. apply aligns the individual eye to the level heading and source camera, then adds local X and Y and subtracts forward translation from eye Z. Original eye separation remains in the adjusted poses.

CODE.position[c,e,h,i] In P the game-facing path follows the avatar. A developer control can select the nonchasing WalkingPosition path. Its translation tests apply only on that latter path. The newer camera must be within 100 ms of now and 200 ms of capture with nearly unchanged orientation, field of view and aspect. Accepted translation is limited to min(1.5,.12 + .012 × elapsedMs) metres and uses the same Z reversal.

CHECK.reports[a,b,c] Inject a valid newer camera without feet, then a compatible feet update, then a generation change. Observe desk, tick and chosen seat separately. A current desk can coexist with scene feet. A previous generation's cached feet must never move the new observer.

# HIST-03 | Fitting a fixed seat around obstacles and turns
> player | SeatFit BoomRay BoomProbe BoomContact BoomField turnArc PanWindow frameTurn collision | HIST-01 HIST-02 EYE-07 CTL-01 XR-01
@a P tests/WalkAnchor.h 211-245,352-374,385-460
@b P tests/LabEyes.h 1273-1303,1385-1395,1413-1421
@c P tests/BoomClearance.h 11-61,75-99,106-163
@d P tests/BoomClearance.h 170-242,245-266
@e P tests/BoomProbe.h 48-106
@f P tests/NativeStereo.h 2750-2756,2990-3001,3062-3065
@g P src/CameraTrack.h 16-57

## Where an unobstructed camera would go

MATH.room[a,b] Fixed chase asks SeatFit to fit the observer to camera optics and zoom. With t = tan(fov/2) × min(1,aspect), room is max(0,reach × t / sqrt(1+t²) − absolute side − .20) metres. The initial requested setback is min(18,.85 + .4 × room + .74 × max(0,room − 2.5)).

CODE.fit[a] The pivot uses a rise from .25 to 12 metres when available, otherwise 1.65. The base fit constrains height with the lower lens slope and reserves room for the setback. A wide frame can add up to 1.1 metres. A separate full zoom blend follows the desk arm above three metres of reach, easing to full influence by five.

CODE.ray[b,c,f] The obstacle probe runs on a valid visible Fixed observer. Its pivot is 1.65 metres above the avatar. It requires requested length strictly between 2.5 and 36 metres. A 65 square depth view starts 1.8 metres along the arm with tangent extents .95 and .34. The geometry filter excludes nonretainable, variable coverage and screen reading calls.

## Read evidence without stalling the eye

CODE.read[c,e] Only a changed ray or new scene after at least 72 ms can submit another sample while none is pending. The fence is polled without flushing. Mapping needs a matching ray and age at most 240 ms. Matching requires direction dot above .86 and pivot distance under two metres.

CODE.contact[c] Invalid depth clears the field. Values at most .002 are ignored. Remaining points use .08 / depth in metres. A matching field up to 340 ms old looks along the arm in a radius clamped from .32 to .84 metre. The fifth nearest qualifying point sets reach minus .70 metre clearance, floored at the probe start.

CODE.steady[d,e] A path change beyond .025 metre at either endpoint resets contact evidence. The first 160 ms count as moving. After an established open path, a shorter candidate needs at least four consistent samples spanning 320 ms. BoomLimit accepts shortening immediately, holds expansion for 380 ms and eases outward at .0027 metre per millisecond with a 50 ms step cap.

CODE.pan[b,c,g] On contact, optional turn clearance needs stronger evidence including field age at most 165 ms and a seated distance above three metres. The allowed arc is at most .149 radian. Both eye offsets must fit .40 metre when limited. PanWindow advances by at most 32 ms and half the remaining arc, capped at about 4.5 degrees.

CHECK.five[c,d,e] Put four isolated samples across the arm, then add a fifth at five metres from the pivot. Expect the open sentinel then 4.30 metres from field distance. Trace measured reach and applied seat separately. A stable open path may postpone shortening even with that fifth point.

# HIST-04 | Turning a manual panorama into walking history
> mixed | AngleSweep nearStart orbitRange replaceFront seedWalking SceneAngles seedWalk panorama | EYE-07 LIT-07 LIT-13 HIST-01 HIST-05 HIST-10
@a P tests/AngleSweep.h 12-53
@b P tests/LabControl.h 785-795
@c P tests/OrbitCapture.h 18-44
@d P tests/LabEyes.h 703-724,1069-1110,1133-1148
@e P tests/NativeStereo.h 405-444,2011-2059,2069-2095
@f P tests/NativeStereo.h 2101-2175
@g P tests/SceneAngles.h 12-36,49-87,92-118
@h P tests/SceneAngles.h 123-163,164-216
@i P tests/ViewHistory.h 74-76
@j P CMakeLists.txt 688-690
@k P src/Addon.cpp 2163-2168
@l P tests/LabControl.h 62-67,245-254,888-895,925-941

## One anchor and four extra angles

LIMIT.entry[j,k,l] The developer panel is the entry point for manual angle combination. The lab option defaults off and its definition targets GW2VRLab. P resets merge to false. The subsequent sweep and merge steps document the developer route. Walking storage also serves ordinary play.

CODE.sweep[a,b] In merge mode at world finish, LabControl sets the distance limit to 42 metres. AngleSweep holds up to five cameras. Its automatic candidate needs at least 35 degrees from every saved direction. It needs 220 ms of stability with consecutive observations at most 180 ms apart, within .9 degree and .15 metre of the candidate.

CODE.append[d,e,g] The incoming camera must transform to the front within 42 metres. Geometry and world plus depth append independently. mergeFull can mean both failed or the transform was unusable. A saved picture can outlive a failed mesh admission. Neither mergedCount nor the lighting flag alone proves matching side coverage.

CODE.mesh[e] Geometry requires distinct nonempty packets, matching encoding and device, a rigid pose, no rolling views or still shelves and no earlier merge in the newcomer. Up to 4800 calls fit with the front. The four-angle path allows 896 MiB total payload against the helper's ordinary 256 MiB. Calls with tokens other than unlocated become hidden.

CODE.front[c,d,e,g] nearStart requires under ten degrees and under three metres from origin. Front refresh needs valid old and origin transforms. It refuses loss of required primary lighting, a failed picture rebase or a decrease in picture count. inheritAngles validates every composed transform and the combined budgets before moving saved geometry.

## Rebase two different histories

MATH.range[c,d] With direction dot at most −.45, project the displacement onto the difference of front directions to estimate orbit radius. Accept one to 25 metres with squared residual no greater than max(4,.09 × radius²). At walking handoff walkAdvance clamps radius times the closer percentage to zero through twelve metres.

CODE.seed[d,f,i] Walking handoff attempts seedWalking before recentering and enabling continuous remembered turns. Acquisition must be known, in order and within 120 seconds. An angle within 42 metres must pass turned and have a rigid visible composed pose. Only retainable unlocated noninstance calls qualify. Each choice minimizes its maximum forward dot with current and selected directions subject to .819153, record, byte and three-view limits.

CODE.rear[d,g,h] SceneAngles separately picks one most rearward saved picture with dot at most −.45, matching generation and dimensions, within 42 metres and 120 seconds. Both histories assign the handoff time to seeds. Updates test travel from the handoff and rebuild rearLight_. The color draw tries this rear pass before ordinary views.

CODE.storage[h] A walking picture needs valid optics, transform, far plane and a pixel count from 1 to 16000000. Ordinary slots number min(4,floor(32000000 / pixels) − 1) less one for a retained rear. A nearly identical pose can refresh a slot. A distinct pose displaces the oldest when full. Sky backup prefers the youngest admitted view within two seconds and twelve metres.

CHECK.asymmetric[d,e,g,h] Use an otherwise admissible rear view with matching depth and dimensions but a mesh over budget. Inspect picture count and mesh count separately. At sixteen million pixels a valid rear leaves zero ordinary slots. Dropping that rear makes one ordinary slot available again.

# HIST-05 | Choosing recent views when the player pivots
> player | ViewHistory rollAngles AngleOrder spanHistory wide narrow edgeOnly rolling stale eviction | HIST-02 HIST-04 HIST-06 HIST-07 HIST-08 EYE-07
@a P tests/ViewHistory.h 13-37,44-76
@b P tests/NativeStereo.h 434-444,1922-1934,2011-2011,2204-2273
@c P tests/NativeStereo.h 2291-2356,2359-2370,2382-2408
@d P tests/NativeStereo.h 2439-2483,2491-2540
@e P tests/AngleOrder.h 13-38,44-76
@f P tests/SceneryMotion.h 11-20
@g P tests/SceneryCatalog.h 10-32
@h P tests/HistoryResources.h 11-15

## Bound time, displacement and the observer

CODE.travel[a,b] rollAngles needs two compatible, nonempty replay packets without saved manual angles, a relative camera transform and a valid step. Travel uses feet if both samples have them, otherwise camera displacement. Age must be zero to 12000 ms, the forward dot finite and travel at most 25 metres. With feet, the camera can move at most 84.01 metres plus that travel.

CODE.step[a] A step further limits travel to max(6,1 + .04 × elapsedMs) metres. Missing either feet sample and a dot at most .96 bypass this extra limit. turned uses dot at most .819153. Either a turn or one metre makes an angle visible. Either a turn or seven metres makes it distinct.

CODE.retain[b,c] An existing valid wide angle close to the departing view normally prevents another full copy. A replacement can qualify when the departing view contains measured stationary calls, the old unseeded view has none, dot exceeds .9781476 and displacement is under three metres. Without separate still retention, missing identities without a resident copy can justify a narrow angle.

## Spend the slots on different directions

CODE.coverage[a,d] ViewHistory::fringe tests seven rays per screen edge. Valid eye angles may widen each test edge toward the eye tangent. A ray counts if it projects forward and strictly inside the old lens. This is a directional coverage estimate. It contains no actual occlusion, translation, material validity or hole size.

CODE.plan[d,e,h] With spanHistory enabled, two valid feet samples under .65 metre apart, no still adoption or replacement, an eligible prior view and no valid manual seed, AngleOrder can plan the wide slots. Older candidates need valid feet, travel at most two metres and age at most 4200 ms. A distinct eligible departure can join the plan.

MATH.score[d,e] The planner first seeks the largest pairwise gap, then the largest minimum gap to accepted directions. Gap is one minus direction dot. It also scores uncovered ray fraction, alignment with the inferred turn, proximity and normalized age. The other selection loop adds travel, 256 within 22 metres and 10500 ms, 32 for a turn, 160 for a seed behind −.5 dot and 64 plus new ray count if positive.

## A reservation still needs visible calls

CODE.limit[b,c,d] Three wide and four narrow slots share a 3840 record ceiling including primary and still calls. Activation limits located calls to 128 and 500000 indices, narrow stationary calls to 256 and 600000 indices and instances to 192 calls and 1200000 expanded indices. Identity claims, visibility and supersession can still hide individual calls.

CODE.expire[b,f,g] When located or stationary rolling calls exist, beginPair ages nonseeded frames past 12000 ms and latches located expiry on reversal or age above 1600 ms. Expired edge-only frames lose visibility. Admission at scene change and expiry during repeated pairs are separate decisions.

CHECK.turn[a,b,c] With identical orientation, fixed feet and two metres of camera travel, expect visible, nondistinct and zero feet travel. Move only the feet seven metres in 50 ms. The same camera pose still meets the visibility rule, but the step now fails. A missing edge can begin at the whole-history gate.

# HIST-06 | Registering a camera against the captured draws
> player | CameraFit ViewRegistration Placement Metric worldFeet longWay corrected travel inliers conflict | CAP-01 BUS-01 EYE-03 HIST-01 HIST-02 HIST-07
@a P tests/RigidScene.h 30-68,76-135,160-187
@b P tests/RigidScene.h 214-254,256-304,320-339
@c P tests/RigidScene.h 340-407,418-450
@d P tests/RigidScene.h 481-526
@e P tests/RigidScene.h 529-563,565-618,630-633,657-670
@f P tests/DrawBatch.h 1143-1187

## Read a transform from the material packet

CODE.place[a,e] CameraFit examines up to 1536 rigid candidates with at least twelve indices. Placement searches the first 1024 bytes of vertex constants at 16 byte boundaries for a full four by four matrix in either orientation. It checks the source depth scale and bias before accepting a model in camera coordinates.

MATH.basis[a] For each of the first three rows, take X times horizontal lens tangent, Y times vertical tangent and W. The norm gives scale and the normalized vector gives one model axis. Reject pairwise dot magnitude above .0002. The fourth row uses the same components divided by unitsPerMeter for position. Nearly orthogonal columns with lens estimates within .2 percent can refine both tangents.

CODE.votes[a,b,e] Absolute proposals snap suitable world axes to signed coordinate axes and compose the inverse local transform into that basis. Relative proposals require a unique previous landmark with matching scale and a plausible new pose. A disputed preceding camera suppresses relative matching. Skinned placements instead contribute possible actor locations.

## Check independence and motion

CODE.agree[b,e] Consensus collapses equal keys, finds a candidate by cancellation and verifies at least three quarters agreement with multiple programs. Absolute estimates need four agreeing keys with axis and position tolerances .00012 and .012 metre. Relative ones need eight within .0004 and .025 metre, including three origins more than two metres apart. Accepted axes are orthonormalized after averaging.

CODE.select[b,e] Direct evidence takes priority. Relative-only corrections can run at most three consecutively. If both sources qualify they must agree within .0008 per axis vector and .065 metre. Metric estimates a scale correction using a reported orbit pivot, guards learning while moving and has a separate heavily supported whole-inch turn case.

CODE.witness[b,c,d] A calibrated direct solution with twelve inliers gets wider motion limits. Compare proposed and reported pivots after allowing a corresponding player step or a fraction along it. Other witnesses include a matching previous camera, a pose between reports and a turn about the pivot. The longWay switch enables additional swept cases. Even a witnessed correction requires orientation, plausible pose and reach over one metre.

## Follow the accepted coordinate frame

CODE.output[d,e,f] A correction writes the camera matrices, records slip and can publish an updated view. Matched lighting and effects inherit the camera, as can a same-time supplement. worldFeet permits a corresponding player shift within room or a previous-travel adjustment when behind. Landmarks and actor centers enter world coordinates under the chosen pose.

LIMIT.dispute[e,f] An unresolved direct solution can set conflict if neither the relative fit nor the direct result supports the report. The direct translation tolerance depends on calibration. Conflict, correction and the presence of inliers answer different questions about a moving edge.

CHECK.independence[b,e] Repeat one agreeing shape key eight times from one program. Expect no absolute consensus. Repeat with four different keys and two programs in tolerance. Consensus can now succeed. Hold reach below one metre and still expect no camera correction.

# HIST-07 | Proving a missing object belonged to the scenery
> player | Catalog Fringe MotionHistory MotionPermits ObjectSpace RigidBlock unlocated liveOnly stationary signature | HIST-05 HIST-06 HIST-08 HIST-09 HIST-11 EYE-07
@a P tests/DrawBatch.h 1143-1187
@b P tests/RigidScene.h 30-53,133-135,160-187
@c P tests/SceneryCatalog.h 10-49,54-135
@d P tests/SceneryCatalog.h 142-178,181-242
@e P tests/SceneryMotion.h 11-40,42-100,120-164
@f P tests/SceneryMotion.h 172-246,249-279
@g P tests/NativeStereo.h 1118-1139,2301-2349
@h P tests/StillScenery.h 174-195

## First distinguish placement from shape

CODE.chain[a,g] On a nonempty primary mesh the worker runs registration, landmark catalog, motion evidence, part association, animation selection and instance planning. An angle merge or empty mesh resets these trackers. At replay import, an opaque call without skin or a vertex sample can be retainable. Instances need at least two members for this flag.

CODE.key[b,d,f] signature combines stride, index count, vertex byte count and sampled index and vertex shader data. By default it also samples available local vertex bytes. MotionHistory omits that last sample. A matching key groups plausible copies. Position or independent evidence is still required to retain a particular copy.

CODE.catalog[b,c,d] Catalog tracks up to 2048 records and at most sixteen copies per key. It seeks unique scale and pose agreement within .00035 per axis and .022 metre. A rigid, nontransient draw needs fixed coverage and at least 36 indices. Candidates must be within 96 metres of feet, outside 3.25 metres of feet and actor centers and over one metre from camera.

CODE.confirm[c,d] Confirmation needs three observations spanning at least 150 ms, a view with .15 metre interior margin and camera displacement above .18 metre or forward vector change above .012. Reversed time, gaps over 400 ms, discontinuous sequence or more than six metres between feet samples resets continuity.

CODE.absent[c,d] An unmatched confirmed record can yield a missing token only without conflicting copies. Its age must be at most 1600 ms and foot travel within five metres. A pivot still covered with .15 metre allowance, a new occupancy within .35 metre or exhaustion of 96 occupancy checks prevents carry.

## Test an independent object transform

CODE.block[e,f] MotionHistory accepts groups up to 32 and 3840 records overall. It considers noninstance mesh draws with at least twelve indices. For rigid, nontransient samples ObjectSpace searches the first 64 float4 rows for two distinct near-orthogonal transforms four rows apart after an earlier transform. A decoded pivot near the player can disqualify the draw.

CODE.bits[e,f] Same-row agreement is exact for each block. A persistent bit mask must narrow to precisely one unchanged block, with three samples over at least 100 ms plus view displacement over .09 metre or direction change over .006. Two unchanged blocks remain ambiguous.

CODE.loss[e,f,h] Conflict can suppress the whole group's missing records. Otherwise a ready absence can persist twelve seconds within 25 metres of recorded feet. A matching placement with sufficiently recent onset can retire it. A placed pivot inside the central 95 percent of the lens flags exposure for still retention.

CODE.claim[c,e,g] Skeletal and transient geometry receives liveOnly. With active motion tracking, ordinary unlocated noninstance geometry needs stationary evidence or becomes liveOnly too. Located and stationary permits each admit a missing identity once. An earlier successful claim can therefore hide a later copy.

CHECK.ambiguity[e,f,g] Feed three well-spaced observations with camera movement and two invariant blocks. Expect no stationary tag. Vary exactly one block without changing the shape or row. Once ready, omit that draw while keeping unrelated mesh evidence. Check its absence list and permit consumption before blaming eye culling.

# HIST-08 | Filling an instance group at the edge of the lens
> player | InstanceHistory InstancePlan placements rows SV_InstanceID groups instances lifetime margin | HIST-05 HIST-07 HIST-10 EYE-04 EYE-07 FX-09
@a P tests/InstanceHistory.h 13-25,33-68,72-118
@b P tests/InstanceHistory.h 121-157,159-212
@c P tests/InstanceHistory.h 218-250,253-282
@d P tests/RigidScene.h 30-53,176-187
@e P tests/DrawBatch.h 1171-1187
@f P tests/NativeStereo.h 1150-1174,1922-1925,2338-2347,3328-3338

## Establish that extra rows are meaningful

CODE.layout[a] InstanceHistory accepts 48 or 64 byte instance rows with every float4 present once, aligned, in slot one with step one. Shader reflection must show no SV_InstanceID input. A reflected failure, unreadable parameter or duplicate row offset prevents extension. The input shader must be able to use the appended data without depending on its new ordinal.

CODE.exclude[a] A group needs one through 192 instances with exact byte count and twelve through 480000 indices. Skinned, transient, refractive, overlay, screen-dependent, split and singlePlacement cases are among the exclusions. The key extends a shape signature without sampled local vertices by layout, raster state, stride and sampled pixel shader code.

CODE.observe[b,c,d,e] Planning begins on the scene worker. Instance translation is scaled into metres through the recovered model and mapped to world by the camera. The composed model origin must be within one metre of world origin. One invalid transform cancels that draw's observations. Group and sample ceilings are 1024 and 8192.

CODE.unique[b,c] Equal group keys in the new set or duplicate rows within one group break correspondence. A prior transform must agree within .0005 per axis vector and .18 metre with compatible scale. Rows sort by bytes. Exact correspondence also needs the world center within .18 metre. A changed or newly introduced current row cancels offers for the group.

## Restore only the edge that left the source

CODE.witness[a,b,c] Stability requires at least three observations across 150 ms, a .25 metre interior observation and direction displacement above .006. At least one continuing stable row must witness the group. The check of that witness uses its prior count and time before adding the current observation. Continuity resets on equal or decreasing time as well as long gaps and sequence changes.

MATH.margin[a,b] For source coordinates q, let gap = max(abs(q.x) − q.z × tanX, abs(q.y) − q.z × tanY). An absent stable row needs q.z above .5 metre and .15 metre < gap < 2 × q.z. It must be at most 1600 ms old, with feet travel within five metres, over five metres from current feet and beyond 3.25 metres from actors.

CODE.order[a,b,c] Prefer smallest gap divided by q.z. A nearby new pose can still veto reinstatement. The plan stops admitting at 384 extra placements or 480000 extra indices and regroups accepted bytes by draw, retaining the oldest last-seen time per group.

CODE.bind[f] Where the importer builds the extended buffer it appends old rows after live rows. Extra instances count only for current draws with merged history enabled, outside private depth and through 1600 ms from the oldest member. Independent rolling instance submissions have their own count and index limits.

CHECK.rows[a,b,c,f] Keep one stable witness and remove a second stable row just beyond the edge. Check the planned byte suffix and submitted instance count at ages 1600 and 1601 ms. Add a new current row to the group and repeat. Expect no extra suffix for that changed group.

# HIST-09 | Keeping individual static draws after a turn
> player | StillScenery StillLimits keepScenery keepStill hiddenScenery survey shelf slotted compaction | EYE-07 HIST-05 HIST-07 HIST-10 HIST-11
@a P src/Settings.h 118-121
@b P src/Addon.cpp 559-566
@c P tests/LabEyes.h 274-282
@d P tests/NativeStereo.h 1871-1920,2180-2200,2240-2258,2990-3038
@e P tests/StillScenery.h 13-38,39-85,87-101,107-141
@f P tests/StillScenery.h 155-219,221-279
@g P tests/StillScenery.h 294-345
@h P src/LiveSwitch.h 25-31,79-79
@i P tests/SceneryMotion.h 11-20

## Separate retention from visibility

CODE.mode[a,b,c,d] Experimental keepScenery defaults off. Configuration feeds a flag sampled when the replay packet is initialized. A rig can separately enable it. During rollAngles, keepStill excludes prior edge-only frames and uses adoptStill. This path can replace narrow collection even if an allocation failure leaves no shelf.

CODE.harvest[d,e,f] A shelf holds calls copied from one departing camera. The motion permit must mark the stationary identity absent. Retirement, an existing shelf copy, an instance stream, surface, refraction or failure of retainable vetoes collection. The harvest removes recognized light textures at slots 14 and 13. An affected slotted draw requires stable lighting at replay.

CODE.bounds[d,e,f] Defaults allow 1500 calls across 96 shelves, 192 MiB and three million indices. The current scene tightens these limits to at most half its remaining rolling records and one third of remaining bytes. Buffers and views are charged when first held and released at the final drop. Texture size is an estimate from dimensions, format, array and mip presence.

CODE.evict[e,f,i] Each adoption recomputes camera transforms and removes invalid views or draws lacking permission. Unmeasured draws have 1600 ms. A measured one can reach the twelve-second motion limit. Oldest shelves leave first under pressure. The newest can also be removed if it exceeds the total allowance by itself.

## Decide whether an absent object has actually gone

CODE.expose[e,f,h] A measured center safely inside a lens scaled to .97 can count as exposed. A motion permit can also flag exposure from its pivot. With hiddenScenery off exposure can retire an identity until its absence ends. The switch starts on, permitting an inPicture mark and later comparison with primary depth. Without that comparison an inPicture call is skipped.

CODE.survey[d,e,f,g] A shared survey has 4096 slots. Rebuilding the slot map preserves measured extents. beginPair can update exposure after delayed measurements arrive. measureHistory can submit a waiting shelf probe before ordinary retained angles. The latter first accumulate two reuses and may have additional orientation and size gates.

CODE.compact[d,g] One invocation of compact visits the newest shelf yet to be compacted. It sums 16 byte aligned vertex spans per source buffer. A copy requires source bytes at least twice this sum plus 65536. Successful copies update offsets, resource charges and stream binding changes. A failed allocation can leave an oversized source page resident.

CHECK.gone[d,e,f,h] Keep an absent measured identity centered in the current source. With hiding off inspect retirement and a later attempt to admit it. With hiding on inspect inPicture and comparePrimary independently. An absent retained call, a stored but skipped call and a triangle rejected by live depth can all produce the same empty patch.

# HIST-10 | Pricing retained views against memory headroom
> player | SceneryBudget HistoryPressure HistoryResources supply shareHistory shareAngles sharePages compactHistory releaseViewLights | BUS-01 HIST-04 HIST-05 HIST-09 LIT-02 TIME-01
@a P src/SceneryBudget.h 10-42,46-74
@b P src/Settings.h 117-121
@c P src/Addon.cpp 556-567,841-854
@d P tests/HistoryResources.h 9-15,25-78,82-98,102-125
@e P tests/NativeStereo.h 1537-1538,1615-1615,1678-1710,1766-1772
@f P tests/NativeStereo.h 2226-2232,2277-2299,2377-2434,2523-2535
@g P src/LiveSwitch.h 25-31

## Negotiate a ceiling first

CODE.supply[a,b,c] SceneryBudget accepts 512, 768 and 1024 MiB. Other values reduce to 512. The default request is 768. During capture Addon samples resources on entry and after intervals of at least 10000 ms. Effective capacity is the lower valid request or supply. Ending capture returns active resource allowances to their baseline.

MATH.tiers[a,c] Supply uses the minimum of unused local GPU budget, system commit headroom and available memory, all in MiB. Invalid or overdrawn inputs yield 512. A tier above base requires 2048 + twice its excess over 512 plus another 512 when promoting from below that tier. Thus promotion to 1024 requires 3584 free and staying there requires 3072.

CODE.reason[a,f] Each reservation charges only after checking slot, record and memory limits in that order. Multiple constraints can fail while only slots increments. peak truncates charged bytes to MiB. extended counts cases where charged exceeds both the primary alone and the 512 MiB baseline. A high setting need not increase useful history.

## Price the retained subset

CODE.measure[d,e,g] compactHistory, sharePages, shareHistory and shareAngles begin enabled. Initialization notes selected resource identities and sizes, then seals the table against total payload less bounded field payload. Invalid pointers, zero sizes, an addition beyond 8192 entries, overflow, invalid sealing or allocation failure can disable this accounting.

CODE.charge[d,e,f] Sealing checks summed notes before deduplication. Sorting retains the largest charge for each repeated pointer. Ownership marks textures and applicable streamed pages referenced by calls. With both tables ready, retained draws select needed resources. standalone reduces gross cost by the charges of unused identities when the table supports that subtraction.

MATH.shared[d,f] Marginal charging considers kept live entries. For each, subtract at most its charge, using the largest matching live charge in primary or, with angle sharing, previously reserved views. There is room for seven such views. A matching four MiB charge in two owners earns at most four MiB total against a six MiB candidate entry.

CODE.lights[d,f] releaseViewLights defaults off. When enabled for compact neutral history, substituted light slots outside screen inputs can be removed and the frame marked neutralOnly. Such a frame fails later selection without neutral history. Unused block and light references can also be released after selection.

LIMIT.scope[a,d,e,f] Pointer equality drives these savings. Two views of one underlying image can carry separate charges. The pressure estimate describes admission by this subsystem. It cannot establish total device residency or peak allocation during transfer.

CHECK.hysteresis[a,b,c] Hold each source of free capacity at 3200 MiB. Coming from 512 expect supply 768. Coming from 1024 expect 1024. With the default request both cap scenery at 768. Separate the requested setting, measured supply and actual pressure before attributing missing views to memory.

# HIST-11 | Comparing old triangles against current source depth
> player | comparePrimary measuredZ currentSurface vacant removed nearPlayer avatarMatrix toPrimary sourcePose | EYE-03 EYE-07 LIT-02 HIST-07 HIST-09 HIST-12
@a P tests/LabEyes.h 1627-1661
@b P tests/NativeStereo.h 488-505,2590-2602,2778-2799,2960-2978
@c P tests/NativeStereo.h 2990-3001,3133-3152,3411-3434
@d P src/ShaderLink.cpp 277-314,315-342,345-350,402-436
@e P tests/StillScenery.h 181-195,204-217

## Build an independent source-depth test

CODE.reference[a,b] For a ready captured reference with history, LabEyes asks NativeStereo to keep primary depth. This requires rolling views, the depth resources and a valid lens. A successful pose-labelled reference already exposes its own depth. Otherwise keepPrimaryDepth swaps out the linear input and target. The lens used for comparison belongs to the source.

CODE.order[b,c] comparePrimary requires merged replay, rolling views, measured or saved primary depth, a valid reference lens and no private depth pass. Primary geometry and saved manual views submit first. The depth view is then bound for newest-to-oldest still shelves followed by rolling views and unbound afterward. A flagged inPicture draw is dropped if comparison is unavailable.

MATH.project[b,c,d] avatarMatrix scales retained clip X, Y and W by the two original lens tangents and one, divided by unitsPerMeter. It applies the retained-to-current rotation and translation. For primary comparison the X and Y columns are further divided by current lens tangents. An inside point has absolute X and Y strictly below .999 times forward Z.

## Distinguish duplication, occlusion and disappearance

MATH.depth[d] Sample primary depth at (.5 + .5 X/Z, .5 − .5 Y/Z). For positive reversed depth d the reference lies at .08/d metres. Occupancy requires agreement within clamp(.0025 × Z,.006,.075) metres. Vacancy means the predicted old point is strictly nearer than the measured surface by more than that band. Zero depth counts as vacant.

CODE.same[d] currentSurface requires all three vertices inside and checks the centroid plus three points 75 percent from it toward each vertex. All four must be occupied to reject a duplicate. A partial border triangle cannot be deleted by this test merely because its center matches.

CODE.remove[c,d,e] The slotted mayHide path also enables removed. At least one of those four probes must be inside. Every inside probe must be vacant. A nearer primary occluder therefore prevents this disappearance test from removing an older object potentially visible after a sideways head movement.

CODE.avatar[b,c,d] A valid recorded avatar creates a separate feet-space transform including seed composition where needed. All three vertices must be above .18 and below 4.8 metres, within a two metre horizontal radius and pairwise less than 2.2 metres apart for the near-player rejection. These history branches are compiled out under CURRENT_ONLY.

CHECK.sign[d] Hold four inside probes at ten metres. With d = .008 expect duplicate rejection. With d = .004 expect vacancy and potential removal on the enabled slotted path. With d = .016 expect neither. Test away from the avatar and with winding accepted to isolate this decision.

# HIST-12 | Deciding which draws move with the local player
> player | PlayerParts TravelTrace PartAnchor rider New Proven Refused cohort priority member | HIST-02 HIST-06 HIST-07 HIST-13 HIST-16 FX-01
@a P tests/DrawBatch.h 1152-1176
@b P tests/PlayerParts.h 16-36,53-64,89-144,146-176
@c P tests/PlayerParts.h 177-221,229-264,265-317
@d P tests/PartAnchor.h 9-46,48-85,91-129
@e P tests/PlayerGeometry.h 59-81
@f P tests/AnimationFrame.h 293-302,314-356,891-901,1044-1049
@g P tests/NativeStereo.h 1118-1138

## Find a possible attachment

CODE.inspect[a,b,c] PlayerParts runs after scenery registration. Its exact flag requires inliers without rejected travel. Invalid player, empty mesh or invalid camera axes clear rider flags on draws and late surfaces. A new run or feet displacement over six metres preserves only proven records and restarts their evidence relative to the new feet.

CODE.anchor[b,d] A nonparticle candidate with no instance stream needs a projection, indices and aligned vertex constants. PartAnchor looks for a transform near the feet after the projection rows. It can use up to 128 rows for skin, 40 otherwise. At least three suitable transforms can give a skeleton center. Transient geometry can use sampled indexed positions before falling back to the model origin.

CODE.match[b,c] The coarse window extends five metres horizontally and from −3 to +6 vertically relative to feet. Keep up to 512 nearby items and 1024 records. Match equal shape keys greedily below two metres, up to 24 pairs per group. A proven part compares in player coordinates. A refused nonskeleton compares in world coordinates.

CODE.new[b,c,e] Skeletons are judged before other items. A new skeleton within .75 metre horizontally can start attached. A nearby rigid piece must also beat competing bodies. Before eight settling updates it needs a tighter .6 metre radius. Late draws cannot start this way, but a matching open late part within .1 metre of an attached ordinary part can inherit New.

## Ask how far the object moved

MATH.travel[d] TravelTrace compares player displacement v with estimated world displacement w of the part. After at least .25 metre it measures share = dot(w,v) / dot(v,v). With exact evidence, motion within .04 metre of stationary yields Still, while error within .1 + .3 × length(v) and share at least .6 yields With.

CODE.uncertain[c,d] Remaining cases below one metre stay unknown. At longer distances share from .7 to 1.4 can establish With and share at most .5 can establish Still. Evidence accumulates travelled path, separation and spread in horizontal radius. Proven parts can survive more contrary travel than new ones.

CODE.prove[b,c] Promotion needs travel together for .25 metre in the ordinary case or one metre for an off-axis skeleton. Strict cases such as previously distant parts need six metres and twelve supporting steps. Strict or off-axis body promotion requires radial spread at most .25 metre. Unseen records expire after 120 updates if proven, 30 otherwise.

CODE.assign[c,f,g] A cohort gets the strongest rider status of its skinned members. The sorted feed uses cohort or membership for player ownership. Priority is a separate early classification. A stationary motion tag blocks animation selection even if the object has a plausible animation slot.

CHECK.neighbor[c,d] Move the avatar .5 metre past a nearby stationary object and a carried piece with exact registration. The first should yield Still, the second With. Repeat with exact disabled and no earlier movement evidence. Neither half-metre observation alone should resolve the sign.

# HIST-13 | Matching repeated bodies and changing garment streams
> player | AnimationCapture PoseGroup PoseLandmarks PoseMembers PlayerGeometry streamKey sourceImage joined cohere | EYE-04 HIST-07 HIST-12 HIST-14 HIST-15 HIST-16
@a P tests/AnimationCapture.h 37-55,85-99,181-208,527-585
@b P tests/PoseMatch.h 10-36,52-70,71-108
@c P tests/AnimationFrame.h 29-63,403-461,891-901,1044-1049
@d P tests/PlayerGeometry.h 12-18,59-81,102-151
@e P tests/AnimationFrame.h 314-356,361-394,480-498
@f P tests/AnimationCapture.h 265-284,305-326,342-357,395-415

## Assign a slot without assuming draw order is identity

CODE.fixed[a,c] A fixed mesh key includes vertex and index buffers, vertex shader and layout, stride, offsets, count, first index, base vertex and format. Up to 1024 nonzero animation slots exist per feed. A straightforward previous link further requires an unambiguous single prior member, compatible immutability, skin status and byte count, identical pixel shader and diffuse view.

CODE.duplicates[a,b,c] A repeated key can form a group of up to sixteen immutable skinned members with matching bindings. Otherwise it can become ambiguous. Group links rely on landmarks. resolve removes provisional repeated rows before reassignment. Incomplete observations or unavailable origin prevent reassignment, even if several constant buffers looked valid.

CODE.landmarks[b,c] PoseLandmarks examines up to 96 float4 rows for at least three near-orthogonal blocks spaced four rows apart with nontrivial spread. It can retain eight translations. distance2 compares a common prefix at equal nonzero starting rows by mean squared displacement. It does not convert those raw translations to metres.

MATH.winner[b,c] Within 120 ms, associate requires mutual nearest matches. Squared distance must be at most min(68,12 + .8 × elapsedMs)². The runner-up on each side must exceed four times the winning cost plus 18². A tie fails even at zero winning error. Incompatible landmark data can abort the group.

## Establish a separate stream identity

CODE.stream[a,d,f] streamKey keeps shader, layout, stride, count and index format while discarding rotating buffers and offsets. Recapture requires dynamic vertex and index buffers, safe aligned ranges and compatible lengths. The geometry copy includes both indices and vertices. Identical bytes for the indices and a newly located center within one metre of the recorded center are required.

CODE.shape[d,e] A piece needs a float3 or float4 POSITION in slot zero, stride 12 through 256 in multiples of four, triangles starting at minimum index zero and at most 12288 indices. The highest index sets the copied prefix. Up to sixteen pieces fit, each at most 256 KiB, with a shared 768 KiB limit.

CODE.local[d,e] Every vertex in that prefix must transform within three horizontal metres and heights −1.25 through five metres of the player. A nondegenerate box center must fall within 1.6 horizontal metres and heights −1 through 4.5. Joining also requires a nearby eligible skin sharing a nonzero source diffuse tag.

CODE.whole[c,e] cohere removes current rows or previous links for an incomplete cohort. joined requires a ready feed, selected cohort rows of valid size, expected vertex lengths and both a stream and a skin. The completeness decision therefore spans distinct bindings even where only one is changing.

CHECK.swapped[b,c,d,e] Swap draw order for two well-separated skeletons and inspect landmark associations. Then collapse their translations to a tie. Expect loss of those associations. For an otherwise valid cloth stream change a single index without changing count. Expect the stream match to fail and inspect the skin cohort too.

# HIST-14 | Sampling poses between full world captures
> player | AnimationCapture Pending bodyRows compact Boundary Early preview opaqueReady splitAfter constant readback | CAP-01 BUS-01 HIST-12 HIST-13 HIST-15 TIME-01
@a P tests/AnimationCapture.h 60-77,100-162,163-180,672-747
@b P tests/AnimationCapture.h 328-422,751-808
@c P tests/AnimationCapture.h 215-261,265-301,590-647
@d P tests/AnimationFrame.h 29-63,82-109,468-475
@e P tests/RigidScene.h 119-127
@f P tests/AnimationFrame.h 767-786,799-844

## Protect the most useful rows

CODE.ring[a,d] Pending offers three regular slots plus two more. Ordinary packets allow 384 rows and six MiB of constants. Opening packets and later slots use a compact limit of 96 rows and two MiB. A row has a nonzero multiple of sixteen bytes through 65536, starts on a 256 byte boundary and consumes its rounded size.

CODE.reserve[a] Opening uses the previous binding table and searches free slots in reverse. Its resident feed must be ready, have pieces and be strictly older but within 1000 ms. Protect player rows before optional copies can consume capacity. Compact captures can retain up to 48 additional single immutable bindings as view witnesses. Insufficient protected capacity or no body rows cancels a compact capture.

CODE.stage[a,b] A cheap argument filter can stop impossible draws before state queries. A surviving candidate still needs mesh correspondence, triangle list, a BGRA8 ordinary or sRGB target and a depth target. Any explicit depth state must enable depth writes and depth testing. Pixel shader and diffuse view must match. Vertex constant slot zero needs zero offset and the expected buffer size.

CODE.rows[b,c] A second occurrence can invalidate a unique slot. Excess repeated occurrences invalidate every member of the binding. Staged copies reserve remaining protected bytes and rows. Publication accepts a row only when seen exactly once and allowed by selection or grouping. A witness can supply only the prefix needed to find a camera.

## Fence, retry and separate an early player update

CODE.fence[b,c] The after-opaque camera can accompany the packet if optics agree. After decals the recorder may end an event for the existing copies. At world finish that fence suffices only if the copy count has stayed equal and nonzero. Otherwise the final event must cover the additional rows. Walking, camera, context, linear depth and a nonmap scene arm sampling.

CODE.poll[c,d,e] collect tests completion without flushing. Normal expiry is 120 ms. Animated packets with vertex data can reach 160 ms. A still-drawing result can retain partial publication state for retry. Geometry mapping requests no wait. A truncated camera witness can use up to Placement::searched, 1024 bytes.

CODE.split[a,c,d] A pending feed with no origin can preview a player packet ahead of full processing if the resident feed is ready and has pieces. When repeated bindings might split a selected player group, collection waits until at least 96 ms from the relevant beginning. Overlap can require traversing two feed links.

CODE.kind[c,d,f] Base denotes the original scene packet. A nonordinary opening yields Boundary, a preview can yield Early and other publications use Update. Compact, Boundary and Early all count as playerOnly. Early releases can leave the rest pending for a fuller publication.

CHECK.latecopy[b,c] Insert one valid copy after the decal event. Expect the ordinary final event to govern readiness. Repeat with no late copies and inspect earlyFence separately from capture kind. Early fence completion alone cannot prove player-only release or presentation.

# HIST-15 | Selecting one character sample for both eyes
> player | AnimationFeed AnimationPair latest completePlayer Proof registered conflict liveOrigin ordinal lastChance relay | HIST-01 HIST-06 HIST-13 HIST-14 HIST-16 HIST-17
@a P tests/AnimationFrame.h 29-50,82-109,168-198
@b P tests/AnimationFrame.h 480-519,530-592,605-665
@c P tests/AnimationFrame.h 767-786,799-844,851-889
@d P tests/AnimationPair.h 97-132,258-280,400-463,464-536
@e P tests/NativeStereo.h 1856-1862,2778-2799
@f P tests/LabEyes.h 1133-1142,1307-1326

## Require camera agreement before extending time

CODE.register[b,c] registerView needs at least four rows, valid player, reference and orbit, with reach over one metre. It examines at most 96 bindings for up to 64 absolute proposals. Registration requires calibration, at least twelve inliers and either correction or agreement within .00004 per axis and .004 metre. A failed correction can retry against the opaque camera.

CODE.dispute[b,c] A calibrated proposal with at least twelve inliers that fails registration and differs beyond .0003 per axis or .012 metre can set conflict. Publication leaves existing offers intact on conflict. A non-Early refusal can also increment withheld. Missing evidence and contradictory evidence therefore have different effects.

CODE.mail[b,c] latest carries general updates. completePlayer requires registered, joined rows within the applicable origin span. A playerOnly packet needs that completion and can wait while its feed is unread. Newer offers require nondecreasing sample time and a higher ordinal in one scene or higher scene otherwise. An Early release must survive link and front-cohort checks.

CODE.relay[b,c] A registered incoming update can carry the preceding feed's origin. During overlap relay walks two mapping tables to rebuild relevant rows for the shown feed. It validates slices and cohort completeness again. An incomplete Early relay stops. A Boundary release goes to its own feed without ordinary forwarding.

## Separate sample time from presentation age

CODE.lanes[a,d,e,f] Pair preparation runs selection before the two eye draws. Selection visits Others and Player against the same scene start, now and previous check. Candidates come from the scene or its immediate successor. The player can prefer a complete alternative over a partial update. A full sample at the same time, scene and ordinal can complete an Early player release by adding a missing player row.

CODE.span[a,b,d] Ordinary capture must be within 120 ms of scene start. For a registered joined candidate Linked permits 240 ms, Own permits 360 and Live permits 1000. Live needs a qualifying origin or confirmation and offering within 160 ms of sampling. These limits bound the sample's displacement in time from the scene.

CODE.age[a,d] Previously shown samples, recent registered samples and one late observation have separate age rules. The late path needs a checked interval and sample age at most 160 ms. A first-observed Live packet can resolve a tie between check and offer. Eligibility still requires a valid relative camera, forward dot over .7 and lens changes below .0001.

MATH.feet[a] The end points must have valid players within 1 + .04 × min(120, sampleMs − startMs) metres. At 120 ms this reaches 5.8 metres. Even the 1000 ms Live span does not increase that spatial bound.

CHECK.time[a,b,d] Hold scene start at 1000, capture at 1400 and check at 1450 with unchanged optics, player and pose. A registered joined sample needs Live proof to clear the origin span. Remove its qualifying offer or move feet six metres. In either case inspect the prior latched sample separately from the rejected candidate.

# HIST-16 | Carrying missing parts through a scene handoff
> mixed | PoseContinuity Handoff carried retained AnimationPair PlayerPresentation joined mixed unequal WorldSplit | HIST-12 HIST-13 HIST-14 HIST-15 HIST-17 HIST-18 TIME-01
@a P tests/AnimationPair.h 97-132,137-151,230-280,301-314
@b P tests/PoseContinuity.h 10-40,42-74,77-113,117-196
@c P tests/AnimationFrame.h 29-50,90-109,168-177
@d P tests/PoseBlend.h 408-431,635-644
@e P tests/PlayerPresentation.h 9-35,38-78
@f P tests/NativeStereo.h 1856-1862,3079-3098,3383-3392
@g P tests/LabEyes.h 1133-1138,1308-1326,1741-1747
@h P tests/WorldSplit.h 1-4,41-60,66-98
@i P src/Session.cpp 1019-1027

## Keep a coherent earlier pose

CODE.inherit[a,f,g] A continuing world can inherit animation across an adjacent feed linked to the actual predecessor. Each lane rebases its blender. A previously selected sample already belonging to the incoming scene needs confirmation. The player side can instead inherit a confirmed complete sample from that scene at least as recent.

CODE.prepare[b,c] PoseContinuity builds a supplement for a newer sample or the same object during handoff. Both scenes must lie in the current or immediately following feed. It considers selected slots owned by the lane and absent from the incoming rows. Cohorts go first. A row can originate in the preceding sample or its earlier retained set.

CODE.time[b,c] A held row cannot come from the future or lag the incoming sample by more than 240 ms. This comparison uses two content times. Crossing into a new scene with earlier retained data additionally verifies original slot correspondence and locates the original camera and player against the new scene.

CODE.whole[b] Every retained cohort needs all selected members, required stream bytes and a single scene, ordinal and sample time. Failure removes the affected cohort and rebuilds offsets. Copied data begins after the incoming constant and vertex payloads. Lookup prefers the direct row. Invalid present bytes fail lookup without retrying the older row.

CODE.carry[a,d,f] Held follower rows can be shifted separately from the new sample using their own actor position. The target displacement must be strictly under eight metres. A lost held binding returns empty. A rider draw with no update can still use a common translation in a qualifying pass.

## Read the evidence at eye submission

CODE.observe[e,f,g] Each priority animation call reports group, stream presence, selected update time or zero and retention. The first eye saves a report. The second consumes it only for nonzero scene and pair times with the matching pair stamp. Replayed presentations bypass this collection.

CODE.split[e] joined needs a group containing both streamed and nonstreamed pieces. Different times within it set mixed. Mismatched totals or differing ordered group records across eyes set unequal. Only consistent observations with a nonfuture represented time can advance presented. The group's zero time falls back to the scene time. Equality is possible even when every piece is old.

LIMIT.term[h,i] WorldSplit in the guarded motion host selects flush boundaries or defers certain handoffs near submission. Its modes and timing counters address command scheduling. They cannot diagnose whether a player cohort split across two animation times.

CHECK.contrast[e] Submit a two-piece group at times 100 and 120 identically in each eye. Expect mixed with no eye mismatch. Then submit both pieces at 100 on the left and 120 on the right. Expect unequal without within-group mixing. Neither pair should update the accepted presented time.

# HIST-17 | Blending a measured pose and seating it at current feet
> player | PoseBlend Stride JointCertificate longGlide seatStride smoothMotion interpolate writePlaced | HIST-02 HIST-12 HIST-13 HIST-15 HIST-16 HIST-18
@a P tests/PoseBlend.h 408-432,453-508,635-684,722-755
@b P tests/PoseBlend.h 832-885,888-983,987-1018,1043-1124
@c P tests/PoseBlend.h 206-249,596-620,1136-1148
@d P tests/JointMotion.h 75-120
@e P tests/PoseConstants.h 13-53
@f P tests/Stride.h 16-52,64-85,87-136
@g P tests/AnimationPair.h 230-257,317-398
@h P src/Settings.h 90-94
@i P tests/LabEyes.h 1312-1326
@j P src/Addon.cpp 559-564

## Build an interpolation only with usable correspondence

CODE.start[a,b,h,i,j] smoothMotion defaults on. Pair preparation feeds its choice to pose updates. Disabling smoothing settles any old interpolation. The same game instant can renumber parts while keeping progress. A new interval requires compatible optics and depth encoding, positive content separation below 260 ms, foot travel below six metres and a valid camera transform.

CODE.compare[b] The starting constants may represent a partly displayed interpolation. Rotate them into the destination view before comparing. A candidate needs compatible row sizes, interpretable transforms and proximity within three metres with or without the relevant motion correction. The two horizontal and vertical basis comparisons each require dot above .3. Joint checks also compare layout and displacement.

CODE.joints[b,d] Some otherwise rejected upright, linked, nonstreamed player rows can use a joint certificate. For each addressed block, compare the next transform to both original and displayed predecessors. Reject invalid scale, excessive skew, determinant sign reversal, squared basis change reaching .09 times the smaller squared length or squared translation difference reaching 16 in block units.

CODE.group[b] A failed member can stop interpolation for all travelling members. Repeated failures can isolate a row when its counter reaches three. The cohort check can still stop a broken group and affiliated travelling parts. A character snapping as a unit can therefore originate in one incompatible piece.

## Interpolate components and choose a duration

MATH.mix[b,c,e] Constant interpolation uses x + (y − x)t when both components are zero or have magnitude strictly between 1e−20 and 1e9, allowing either operand to be zero independently. Other lanes take destination bits. Stream interpolation copies the target and blends only POSITION XYZ. Each tested position component must differ by less than twice unitsPerMeter.

MATH.pace[b,c] Adoption starts from the currently displayed content time. Gap and spread update by a fifth toward bounded observations. Target reserve uses gap plus 1.6 times spread with a twelve millisecond floor and an upper bound affected by longGlide. With remaining content R, span is R / clamp(R / reserve,.8,4). Progress clamps elapsed pair-clock time divided by span to zero through one.

## Separate pose progress from placement

CODE.stride[a,b,f] With eligible sorted player rows and a seat, seatStride can adjust feet from horizontal joint residuals. Part votes use coordinate medians. A step at least 1.6 metres or spacing outside zero exclusive through 100 ms resets the estimate. Contributing evidence includes agreement within .055 metre and a camera residual. Applied phase is bounded to .35 metre along the movement axis.

CODE.seat[a,g] The requested target must be within eight metres of interpolated feet, goal feet and any valid origin. Otherwise the interpolated target remains. A following part receives its own offset in base-camera axes. Upload packs both lanes, discards old mapped buffer contents and alternates vertex streams. Upload failure disables both sides and clears their history.

CHECK.component[c,e] At t = .25 with numeric endpoints 2 and 10 expect 4. With destination bits encoding a tiny nonzero value below 1e−20 expect its exact bits. Change a nonposition vertex channel as well and expect the destination value even mid-blend.

# HIST-18 | Moving source light with the animated triangle
> player | PoseStencil PoseCoverage PoseStreams poseGap poseVS posePS moved supersededPose poseLight | EYE-03 HIST-11 HIST-15 HIST-16 HIST-17 LIT-02 LIT-05 LIT-06
@a P tests/NativeStereo.h 1732-1752,2590-2601,2778-2799,2808-2816
@b P tests/NativeStereo.h 3079-3099,3176-3179,3223-3252
@c P tests/PoseCoverage.h 19-35,48-98
@d P tests/PoseStreams.h 13-65,67-96,98-131
@e P tests/LitStereo.h 546-569,1850-1856,2020-2021,6745-6751
@f P tests/LitStereo.h 7163-7187,7232-7234
@g P tests/PoseLighting.hlsli 5-20,26-62,64-99
@h P tests/LabEyes.h 1816-1845

## Label the old occupant

CODE.tags[a,c] Pose tags are one byte. Zero means unlabelled. NativeStereo assigns up to 255, first to suitable opaque riders, then priority selected slots, then other selected skin or moving vertex calls, then remaining selected slots. The reference can use D32_FLOAT_S8X24_UINT with GREATER depth and stencil replacement on a pass. Failed preparation disables repeat tagging for that packet.

CODE.change[a,b,c] Moved tags form eight 32-bit words. Updated rows or qualifying rider placement can mark a draw. An unavailable matching stream cancels the update. A direct projected draw cannot simultaneously use paired stream output. The coverage object supplies source depth, labels, movement mask and streams only after successful reference measurement.

CODE.suppress[e,h] In holesOnly mode LitStereo requires the same tagged depth reference, matching frame and compatible label format. A moved mask enables supersededPose. It checks the mapped center's tag when depth agrees, otherwise three neighbors in the fractional direction. Rejected old occupants cannot propose ordinary recovery at the former silhouette.

## Preserve triangle correspondence

CODE.buffer[b,d] A tag can reserve a triangle count expressed in corners, divisible by three. Reservations consume blocks of 192 corners from a pool of 2048. Separate float4 planes hold source and current streams. Each eye resets current matches while preserving reference captures. An unrecorded source cannot acquire a paired destination.

CODE.runs[d,f,g] The transport pass requires moved tags, carried light, stream pairs and recovery support. It builds source offset, destination offset, active count and owner for each block. A block total inconsistent with matched groups prevents rendering. poseVS projects the current corner and carries original clip coordinates. Padding is clipped away.

MATH.sample[g] posePS requires native reversed depth within .000015 times that depth of the rasterized value. Positive source W and Z reconstruct old distance as .08 × W / Z. Four bilinear taps contribute only for matching owner, compatible source and reference depths and no covering effect. Remaining weights normalize the color.

## Search inside the same owner only

CODE.near[e,f,g] Below .025 direct support, neutral material and the enabled neighbor path permit poseGap. It tries radii 1, 2, 4, 7 and 11 source pixels with eight directions. Squared projected offset may not exceed .026. Depth difference must be below clamp(.013 × distance,.03,.16) metres.

CODE.weight[g] Similarity falls with squared difference of square-root neutral colors. A positive match is squared and weighted by depth and inverse pixel distance squared plus one. Lit color receives a material ratio limited from .66 to 1.5. Stop after support exceeds .12. Discard below .004.

CHECK.owner[d,e,f,g] Place differently tagged adjacent garments at the same depth. Move one and deny direct support at its edge. Its neighbor's color must not enter poseGap through a differing owner. Inspect supersession and paired output separately. A true poseLight flag establishes pass submission, even when individual pixels discard.

# HIST-19 | What experimental shadow scenery can restore
> mixed | CasterHistory ShadowBridge ShadowSurface ShadowRenewal calibrateShadows ShadowAffine CasterLayer supplement | CAP-01 EYE-03 HIST-04 HIST-05 LIT-09
@a P tests/LabControl.h 66-66,412-413,545-570,832-866
@b P tests/DrawBatch.h 1110-1121,1194-1202,1613-1649,1766-1771
@c P tests/ShadowBridge.h 101-150,201-225,380-428,435-474
@d P tests/WarpReplay.cpp 878-945,1027-1027,1082-1116,1119-1199
@e P tests/WarpReplay.cpp 1208-1243,1261-1283
@f P tests/ShadowAffine.h 79-85,89-135
@g P tests/CasterLayer.h 25-56,64-81,83-113,119-161
@h P tests/LabEyes.h 1127-1131,1342-1348,1726-1727,1777-1779
@i P CMakeLists.txt 688-690
@j P src/Addon.cpp 2163-2167
@k P tests/LabControl.h 240-261,276-302,826-868,890-895

## Recover additional triangles from depth-only draws

CODE.mode[a,b,i,j,k] P has no accessible control that turns preferShadows on. The developer checkbox is inside the lab panel and starts off there too. Preserving an earlier true value through a reset still requires that earlier activation. Enabling it requires following the avatar, remembering turns, automatic refresh and continuous display outside manual merge. The control suggests High or Ultra game shadows. Its wider capture choice is available before capture. Shadow collection also excludes some overlapping scene work.

CODE.filter[b,c] A candidate draw needs a depth target without a color target, writable depth, triangle list, immutable vertex and index streams and one square viewport normally 1024 through 8192 pixels. Expanded mode can accept 512. Draws need six through 192000 indices in triples and nonnegative base. Cascades, layouts, instance counts and byte allowances further constrain collection.

CODE.fit[b,c,d] Initial capture can fit immediately. Renewal can run asynchronously on a copied sample. Group draws by shadow identity and cascade. Match at most 160 pairs per tile, excluding extended or instanced samples from the initial fit. The camera and light copies require equal indices and stride. Shader positions and raw stride-36 vertices have separate candidate transforms.

MATH.support[d,f] The affine solver tries up to 80 three-group selections. Support requires group RMS error at most .08 metre. At least four supporters and a strict majority are necessary. Hold one supporter out and require its error within .08 metre. Refit all supporters and require the worst group still within that bound.

CODE.emit[d,e] Shader conversion requires a calibrated program family. Raw fallback is limited to certain unshared single copies absent from the camera. Duplicate placements, invalid conversions or points beyond 500 metres can reject a copy. The baseline and expanded output caps are 1800000 and 5400000 corners. Failure can leave primary geometry alone.

## Use a bounded substitute material

CODE.renew[b,c,h] With valid feet, ordinary renewal waits at least one second and, once anchored, requires eleven metres of travel or 90 seconds. Pausing changes this scheduling. Adoption checks the sample's own time against the map pause. An asynchronously recovered mesh carries its original camera and time, even when delivered by a newer scene.

CODE.history[g,h] A newer valid layer can join up to two older ones under 3600000 corners, or 10800000 for expanded or large arrivals. Usability requires age up to 240 seconds and camera translation within 55 metres. An active shadow pair disables ordinary retained geometry for that pair.

CODE.appearance[g,h] CasterLayer draws two-sided triangles into eye depth with GREATER and a .988 factor on reversed clip depth. A normal from screen derivatives, fixed light direction, road and stone colors and distance fog supply the material. The silhouette can survive where detailed game textures are unavailable.

CHECK.cutoff[f,g,h] With eight groups and exactly four supporters expect fit rejection. Separately hold a fitted layer at 55 metres and age 240000 ms, then increase either limit slightly. Check usability before looking at eye pixels. A visible neutral wall says little about ordinary shadow-map lighting quality.
