# SRC-01 | Reconstruct the game frame from observable boundaries
> mixed | vanilla GW2 order opaque decals surface postprocess UI pass | NAT-01 BOOT-04 BOOT-08 SRC-02 SRC-03
@a P third_party/good_render/good_render.h 28-45,80-95,107-139,179-196
@b P src/host/Present.cpp 18-48
@c P src/host/Host.cpp 324-344,367-386
@d P src/Addon.cpp 2399-2424,2491-2518,2772-2776
@e P tests/DrawSurvey.h 148-182
@f P tests/DrawBatch.h 2620-2653
@g P docs/Live.md 1-13,32-45
@h P tests/PassCensus.h 1-33,308-343

## Choose the observation point

CODE.scope[a,b,c,d] The source offers two useful timelines. Good Render describes points within the game's rendering. The host runs its menu and post callbacks around presentation, with its own drawFrame before the original Present call. The add-on registers world on the first interface and post on the second. RT_PostRender therefore precedes the game's return from that Present.

CODE.opaque[a] The Good Render declaration orders AFTER_OPAQUE before the game's ground telegraphs and AFTER_DECALS after those marks, ahead of water, particles and effects. It describes SURFACE_END as still subject to post-processing. These names specify callback semantics, without enumerating every internal render pass.

CODE.interface[a] WORLD_FINISHED is the exposed world before the game's interface. At BEFORE_WINDOWS the service describes names, nameplates, damage numbers and HUD as already present, with NPC dialog, windows and tooltips still above this point. UI_FINISHED follows the game's UI. Add-on overlays can still change the eventual back buffer.

LIMIT.boundary[a,e,f] A callback name alone cannot prove that a particular color surface contains finished opaque pixels. P explicitly handles an opaque callback arriving before the second geometry pass. It looks separately for a full-size linear-depth draw and checks color ownership before freezing a background. Use the service to identify the interval and the actual bindings to identify the picture.

## Preserve the distinction between a report and a rule

REPORT.earlier[g] The historical 0.2.1 report describes a stationary Steam session using Nexus and Good Render with simulated eyes on a local GPU. One descriptor sample saw 757 indexed calls before the first callback. A separate frame's statistics counted 3,212,957 input primitives before After opaque and 64,609 between After decals and Surface end. These are different observations with different units.

LIMIT.coverage[a,g,h] Those intervals may include support work and other overlays. They establish neither the game's private visibility decisions nor a fixed number of shadow, lighting or post passes. Fully open maps can also yield no moments. An observed instrumented frame is insufficient to specify every unmodified game frame.

CHECK.order[a,h] For a fresh isolated census, record the observed moment IDs, immediate context, thread, intervening draw families and gaps between PostRender boundaries. A repeated or backward moment or changed context makes the census partial. A forward jump can skip boundaries without triggering that error. Keep the missing labels explicit before attributing counts to any named pass.

# SRC-02 | A callback can be seen without being usable
> player | world producer ownership nested callbacks changes map arrival | SRC-01 SRC-03 SRC-06 SRC-08 CAP-01
@a P src/Addon.cpp 2399-2436,2443-2474,2475-2490
@b P tests/LabControl.h 62-97,169-174,724-757
@c P tests/LabControl.h 758-813
@d P tests/LabControl.h 335-386
@e P src/Addon.cpp 1325-1337,2242-2251,2491-2518
@f P tests/MapPause.h 17-36,50-53
@g P src/Settings.h 128-133
@h P src/Project.cpp 12-17
@i P tests/DrawSurvey.h 117-123,154-163

## Separate phase evidence from resource access

CODE.seen[a,e] world first ignores a null moment. WORLD_FINISHED sets sawWorld and UI_FINISHED sets sawUi before capture eligibility. pulse later exchanges each flag with false for phase inference. Multiple callbacks of one kind before the exchange collapse to one bit. A phase log saying the world was drawn does not certify a valid scene.

CODE.owner[b,i] acceptsWorld admits a normal callback on the recorded rendering thread or before a thread is assigned. During the thread-local inDraw guard it makes an exception only for unmapped AFTER_OPAQUE and AFTER_DECALS with a non-null context equal to the armed context. A state query can trigger these notifications synchronously.

CODE.reject[b,f] A rejected callback can still add the overlayOpen bit if a map is supplied or WORLD_FINISHED has the map-open flag in its frame copy. This path reads no graphics resources. It preserves interruption evidence without allowing a different thread to retire producer work.

## Require a usable end of world

CODE.inputs[b,f,h] observe checks for a map at any moment. At world finish it also checks a nonzero map ID owned by this process, camera, linear depth, context, nonzero dimensions no greater than 16,384 per axis, a finite positive far scale and a valid lens. Invalid input records incomplete or overlayOpen. Existing pending changes prevent advancing a new observation.

CODE.identity[b,c,f] With active capture or request, a different map, shard, instance or process sets changedWorld. A changed world size on the armed context during capture sets changedSurface. A mount change within the same valid instance has its own flag. Only a usable finish updates worldProjection, completeWorld and lastWorld here.

CODE.independent[a,b,c,g] Returning early from Control::observe does not exit its caller. During capture a WORLD_FINISHED with settings.wantsDepth can still reach Bridge::onWorld and pointer preparation. The settings predicate includes immersive mode as well as stereo with positive strength. Each consumer applies its own validity tests.

## Resolve changes outside nested drawing

CODE.retire[d,e] At post, capture calls the control tick. It consumes the change bits, clears continuity and handles changed world before changed surface before simpler interruption when the active-state conditions permit. A renderer change can independently retire the scene. This separates recording a change during a nested callback from releasing resources there.

CHECK.split[a,b,d,e] Construct four callbacks with identical screen output. Use an unauthorized thread, missing frame PID, missing depth, then a complete valid callback after a post boundary. Compare sawWorld, acceptsWorld, change bits, completeWorld and bridge pending state. Treat a callback touching producer resources on the first path or a completed scene admitted solely by sawWorld as regressions.

# SRC-03 | Why opaque depth and opaque color have different edges
> player | prepass marker R32_FLOAT trianglestrip normal mask opaque effects | SRC-01 SRC-02 SRC-04 CAP-02
@a P tests/DrawSurvey.h 131-182,384-423
@b P tests/DrawSurvey.h 424-464,542-556,604-627
@c P tests/LabControl.h 781-810
@d P tests/DrawBatch.h 2620-2653,2654-2675
@e P tests/DrawBatch.h 1922-1938,2017-2046
@f P tests/DrawSurvey.h 300-317
@g P third_party/good_render/good_render.h 128-139

## Locate a candidate color interval

CODE.separation[a,b,g] Good Render describes a prepass mask preserved from AFTER_OPAQUE and a separate linear depth image. DrawSurvey describes a second geometry pass separated from normal and mask work by a full-size depth draw. These are different witnesses. One callback can supply valid depth while the color target still lacks the picture needed for later subtraction.

CODE.marker[a,b] During WaitingForDepth the main inspect path seeks a non-instanced count of four. The linearDepth predicate requires triangle-strip topology, an RT0 view of R32_FLOAT, no bound depth-stencil view and exactly one reported viewport at origin with expected width and height. Direct non-indexed draws leave inspect before this path unless already in Color.

LIMIT.signature[a,b] The predicate inspects viewport extent and view format. It does not establish shader identity, texture contents or that every pixel was written. A half-size viewport fails even on a full-size allocation. A matching unrelated pass remains a possible false positive. Verify the subsequent draw population and the resulting matched source.

CODE.transition[a,b] At a successful waiting marker the collector accepts normal candidates, polls preceding animation work, changes phase to Color and counts the marker. It returns without staging the marker as geometry. A delayed attempt checks phase, afterOpaque, armed context, thread and retry identity again after querying to avoid crossing a synchronous notification.

## Inspect both sides of the callback

CODE.snapshot[c,d] In an active waiting capture AFTER_OPAQUE runs batch.opaque then sets afterOpaque. The batch can obtain the camera, depth description and pose here. In single-layer effects mode it freezes an opaque background at this callback only under additional conditions, including known overlay color and depth and a matching current target.

CODE.resume[e] If observeOpaque recognizes that solid work resumed, it discards the earlier opaque state, marks and pending surface-only entries, restarts the material surface state and clears coverage counters. Earlier byte charges remain. This avoids replaying blends that are already in the newly captured background.

CODE.end[c,d,e,f] AFTER_DECALS can ask to begin effects. SURFACE_END can capture another color target and calls surfaceEnd, which turns the phase off and deactivates effects on the armed producer. WORLD_FINISHED separately attempts the matched color and depth copy. These events need not all cause allocations.

CHECK.permute[a,b,d,e] In a synthetic submission move AFTER_OPAQUE between the depth marker and the first solid color draw, then after the solids. Hold geometry and final colors constant. Compare the marker count, admitted draws, frozen target identity and effect contribution. A clear image mistaken for the opaque reference or duplicated early blend distinguishes an ordering error from missing depth.

# SRC-04 | Four pictures at a world finish
> player | RT0 RTV SRV color depth mask dimensions format copies | SRC-01 SRC-03 SRC-05 SRC-09 BUS-01
@a P third_party/good_render/good_render.h 107-139,183-196
@b P src/Bridge.cpp 70-102,156-184,298-306,336-348
@c P src/Bridge.h 109-133
@d P tests/DrawBatch.h 2620-2675
@e P tests/MatchedFrame.h 171-179,226-252
@f P tests/MatchedFrameTests.cpp 121-162
@g P src/Addon.cpp 2458-2474,2481-2490
@h P src/HudExtract.cpp 387-406,423-448

## Name the resources before comparing them

CODE.resources[a,b,h] The world color candidate comes from output-merger render target zero. The opaque linear depth and the prepass mask arrive as shader resource views. The fourth picture is the later window-sized image with interface content. That last picture must be sourced later. The world callback does not provide an already completed screen with menus.

CODE.extent[a] The service defines width and height in pixels of the current bound target. Through WORLD_FINISHED these are scene pixels. In the interface they are window pixels. pixels_per_window_pixel conveys the scale. The mask and linear depth keep scene dimensions, so equal integer pixel addresses across all these images are unsafe under scaling.

CODE.tags[a,h] The interface assigns world alpha a tag meaning. Mask alpha multiplied by 255 gives examples including zero for most surfaces, one for no decals, three for foliage and five for characters. The service describes a copy at AFTER_OPAQUE that survives subsequent target reuse. HUD submission can use this mask even when its current color came from a later stage.

## Compare the two world consumers

CODE.bridge[b,c,g] onWorld invalidates pending world state before checking moment, map, camera, depth view, context and positive finite far scale. It retrieves both backing textures, requires a single sample, mip and array element, normalizes supported RGBA8 or BGRA8 variants to UNORM and accepts R32_FLOAT or R32_TYPELESS depth. A missing target simply leaves the world invalid.

CODE.copy[b,c] Successful collection copies both resources to default-usage shader-readable textures on the context device and records camera, lens, registration and far scale. Reuse compares device, extent and format separately on each texture. The pending flag is a positive far value. It does not certify a valid lens or matching dimensions.

CODE.batch[d,e] Every batch using the opaque callback checks the depth texture's 4,096-per-axis limit before deciding whether to recalibrate. The optional staging allocation comes later. At finish, FramePublisher requires both image extents to equal the metadata, matching producer device and context owner, a valid lens and positive zFar. These checks can reject a matched scene even if the separate bridge has pending images.

CHECK.mismatch[b,d,e,f] Vary one property at a time. Pair a permitted smaller world with a larger final window, then keep world metadata fixed while substituting a different-sized depth image. The first size difference is expected under scaling. The second must fail matched publication with cleared handles. Also test a wrong-device context separately.

# SRC-05 | Convert source camera and depth without mixing spaces
> player | camera projection LH clip metres tangent FOV axial depth | SRC-04 SRC-08 EYE-01 XR-01
@a P third_party/good_render/good_render.h 47-67,107-139,183-191
@b P src/View.h 3-20
@c P src/Project.cpp 12-32
@d P src/CameraCheck.cpp 11-31,44-50,54-83,85-112
@e P src/Survey.cpp 122-151
@f P src/Addon.cpp 2415-2424,2455-2468
@g P tests/CameraCheckTests.cpp 45-80
@h P tests/CaptureProjection.h 7-24

## Establish axes and units

CODE.source[a] Good Render's camera is left-handed, in metres, with positive X right, Y up and Z forward. It supplies position, forward and up vectors, vertical field of view in radians, projection aspect, view, projection and combined matrices. The declared memory convention is column major indexed by four times column plus row. Clip W represents axial view depth.

CODE.eye[b] The local Eye definition instead describes a right-handed view looking toward negative Z with an xyzw quaternion. Its left, right, down and up values are signed tangents. The frame's source camera is the origin for local conversion. Adding the absolute game map position directly to an XR-local pose mixes coordinate systems.

CODE.lens[b,c,h] Lens::perspective returns zero slopes for nonfinite values, vertical angle at or below 0.01 or at or above 3.13 radians, aspect at or below 0.05 or above 16. Accepted slopes are tanY equal to tan of half the vertical angle and tanX equal to aspect times tanY. CaptureProjection compares dimensions, slopes and far scale separately from camera motion.

## Decode depth against the right projection

CODE.depth[a] The exposed linear depth value is opaque axial distance divided by z_far, with sky represented by one. The service's convenience projection instead describes a 0.1 m to 10 km D3D clip range. The declared game planes differ. A projection-space Z divided by W cannot be substituted directly for this linear fraction.

MATH.example[a,c] With z_far of 1,000 m, a sample of 0.004 means four metres along view Z. On a ray whose X slope is 0.5 and Y slope zero, the view point has X equal to two metres. Its straight-line distance is the square root of 20 metres squared, about 4.47 m. Treating four metres as radial distance would pull the point inward.

LIMIT.layers[a] The sky sentinel and one opaque depth value supply no second intersection behind a silhouette. Transparent effects blended on top need separate evidence for their depth. The optional writable linear_depth_target at world finish is a different interface from reading the shader view and can affect subsequent subscribers' occlusion.

## Validate a reported camera before inferring alignment

CODE.probe[d,e,f] inspectCamera tests basis consistency, projection FOV and five synthetic four-metre rays including horizontal offsets of 32 mm on either side. It checks separate and combined transforms. Survey can call this diagnostic, but the player release excludes the armed survey invocation from world.

CHECK.rays[d,g] Hold the declared basis and FOV fixed, corrupt only the combined transform and compare the separate and combined ray reports. Then supply a self-consistent camera from another tick. Internal consistency can survive the latter change, which is why draw-derived registration needs an independent check.

# SRC-06 | Live MumbleLink and the frame copy answer different questions
> player | MumbleLink Context PID map shard instance avatar uiState | BOOT-05 SRC-02 SRC-07 SRC-08
@a P src/host/Mumble.h 12-31,64-78
@b P src/host/Host.cpp 125-129,334-341,497-506
@c P third_party/good_render/good_render.h 107-120,179-181,193-196
@d P src/GamePhase.h 9-36
@e P tests/MapPause.h 9-36,50-53
@f P src/MumbleUi.h 5-15
@g P tests/WalkAnchor.h 15-25,40-49
@h P tests/HostUnitTests.cpp 143-161,174-188
@i P src/Addon.cpp 2241-2251,2443-2453

## Pick the page by time of use

CODE.mapping[a,b] Startup parses the command line for a separate -mumble or /mumble option, including quoted names. MumbleLink is the default. Name 0 or an empty name suppresses opening. The host can create or open the 5,460-byte mapping and expose it through DL_MUMBLE_LINK. If mapping fails it returns a zero-filled fallback buffer to callers.

LIMIT.live[a,b,d] A non-null data pointer can refer to that blank buffer. Even a mapped page can lack a fresh game write. The host's live flag checks mapping availability. The values and their owning process must be evaluated independently.

CODE.frame[c,g,i] Good Render declares a callback-lifetime copy of the entire record for the frame that supplied camera and map. The live page can already contain a later tick. WalkAvatar reads the copy at world finish. pulse samples the host's live link for phase inference. Equal process IDs alone do not synchronize the two reads.

## Decode only the fields required

CODE.fields[d,e] The tick starts at byte 4. The context starts at 1,108. Within it MapIdentity reads map at 28, shard at 36, instance at 40, UI state at 48, PID at 80 and a mount byte at 84. Its validity test requires a nonzero map and this process's PID. Equality additionally compares shard and instance.

CODE.input[e,f] UI bits 1, 8, 16, 32 and 64 represent map, focus, competitive, text entry and combat in this source. World input is blocked by an open map, missing focus or text entry. The competitive flag alone does not implement that decision. A valid instance can still be ineligible for input.

CODE.avatar[g] WalkAvatar::read copies three floats beginning at byte 8 only with the frame link, camera and no map. It accepts a camera-to-avatar distance up to 42 metres inclusive. This test alone checks neither PID nor tick freshness. Callers that require ownership must use their own guards.

CODE.identity[d] GameLink takes a temporary 512-byte identity substring at offset 592 after a nonzero PID. It extracts an interface scale from uisz digits zero through three using 0.90, 1, 1.11 and 1.22. The returned record excludes the identity text. Preserve this minimization in diagnostic reports.

CHECK.dual[a,c,e,g,h] Use two synthetic buffers for one process. Advance only the live tick and avatar while retaining the earlier callback record. Check that geometry uses the earlier vector. Then change frame PID alone and verify MapIdentity rejects it. The host's disabled-page case should still provide a non-null, non-live data pointer.

# SRC-07 | Presence, phase and arrival use three clocks
> player | gameplay tick stall map phase arrival readiness Mumble | SRC-02 SRC-06 SRC-10 TIME-01
@a P src/host/Mumble.h 32-63
@b P src/GamePhase.h 39-87
@c P src/host/Host.cpp 334-343
@d P src/Addon.cpp 2242-2266
@e P tests/LabControl.h 342-361,377-409,724-778
@f P tests/MapPause.h 73-112
@g P tests/CaptureProjection.h 7-24
@h P tests/HostUnitTests.cpp 150-178
@i P tests/UxTests.cpp 180-215

## IsGameplay on the host

CODE.presence[a,c] Presence reads PID, tick and avatar position. Wrong ownership clears its history. A changed tick establishes a baseline before a later change can set changed. The host publishes gameplay while the last such change is less than 250 ms old. Moving additionally requires a displacement exceeding 0.01 m between sampled ticks and movement age less than 100 ms.

LIMIT.motion[a] Positions read repeatedly under an unchanged tick cannot advance this movement record. A slow series of displacements at or below the threshold may cover distance without raising the flag. A single step can leave the flag true briefly even after stopping.

## Phase on the add-on

CODE.clock[b,d] GamePhase::update gets a fresh live link sample, process ID, seen-world and seen-UI bits and service availability. It advances an internal clock by at most 100 ms per increasing post timestamp. The first owned tick can be stale. Only another changed value establishes entry. For owned input up to 300 internal milliseconds after a change, the map bit selects Map versus World.

CODE.classify[b] Outside that recent-tick branch the accumulated evidence for world or either draw rises by elapsed internal time to 5,000 ms and falls by four times elapsed time on disagreement. Before entry, 1,000 ms of accumulated drawing or 3,000 ms of posts with service absent at evaluation can imply CharacterSelect.

CODE.later[b] After entry, a served world score at least 3,000 ms can imply character selection again. Empty world intervals can imply Loading after 300 ms, or after 1,000 ms from the character-select state. These classifications are estimates. Neither a nameplate nor a cutscene provides a guaranteed semantic label to this classifier.

## Arrival for geometry

CODE.arrival[e,f,g] Pending capture start further requires a fresh complete world, running and source-ready flags, gameplay state and installed draw survey. WorldArrival rejects timestamps at least 150 ms old. A new instance, reversed time or inter-sample gap at least 150 ms resets the interval. Projection comparison checks size, slopes and far scale with relative tolerance 0.00001 for the floating values.

CODE.quiet[f] The normal quiet period is 350 ms. Two lens steps can double it to 700 ms. Elapsed time must meet the supplied delay and either satisfy quiet time or exceed the delay by at least 1,500 ms. The upper escape concerns lens settling while valid samples continue. It cannot rescue a missing frame stream.

CHECK.hitch[a,b,h,i] Compare a four-second gap between posts with four seconds of regularly posted, frozen tick data. The first can drop host gameplay while adding only 100 ms to phase time. The second can progress into Loading. Verify the 249 versus 250 ms host boundary and the repeated-tick control before investigating display recovery.

# SRC-08 | Register the reported camera to the submitted draws
> player | camera registration DrawCamera ticket motion pose conflict | SRC-02 SRC-05 SRC-06 CAP-01 EYE-01
@a P src/Addon.cpp 2425-2449,2458-2486
@b P src/DrawCamera.h 7-35
@c P tests/DrawBatch.h 1032-1039,1069-1074,1147-1165,2654-2674
@d P tests/AnimationFrame.h 767-785
@e P tests/LabControl.h 89-97,781-809
@f P src/PointerDepth.h 50-99
@g P src/HudExtract.cpp 230-259,376-385,442-447
@h P tests/RegistrationTests.cpp 598-629
@i P tests/BridgeTests.cpp 143-168

## Associate evidence with one interval

CODE.ticket[a,b] The callback creates a DrawCamera ticket for a world finish during walking with a camera and no map. Allocation failure yields an empty shared pointer. The same local ticket can reach control observation, Bridge::onWorld and HUD observation. Shared object identity ties them to the interval even when two intervals have the same timestamp or scene number.

CODE.early[a,e] AFTER_OPAQUE can offer early translation when XR is capturing. earlyAvatar requires an established walking view and current pair, no changes or overlay, a matching map identity and mount and no open map. This is a distinct operation from the world-finish ticket. A movement sample alone cannot publish an accepted draw registration.

CODE.worker[c] The batch stores fullView at world finish, passes it into pose work and moves it to the scene worker. For a nonempty primary mesh, cameraFit updates the frame using draws, avatar, mesh, sequence and time. If the fit reports correction, it attempts ticket publication and updates the matched and effects camera metadata. A same-time supplement is updated too.

CODE.pose[d] The animation publisher coheres and can repack the incoming frame before registration. It may publish camera evidence only with a ticket, a non-Early capture, registered frame and no conflict. The correction count selects Corrected versus Aligned. Registration evidence can therefore arrive through more than one path.

## Preserve first publication and bounded reads

CODE.atomic[b] The first publisher to claim the atomic flag writes the camera and stores the result with release ordering. Other publishers return immediately. apply loads the result with acquire ordering and replaces its target only if available. A reader overlapping the first publication can still observe Unavailable. No reader waits inside this method.

CODE.pointer[f] Pointer depth processes newer serials first, rejects samples older than 90 ms and can defer an unresolved ticket while there is ring headroom and age is under 60 ms. It requests a nonblocking map. Once usable it applies accepted evidence or records a fallback if the ticket remained unresolved.

CODE.hud[g] HUD collection handles the staging grid and quads as one record. It resolves that slot's camera before computing world contacts, recording viewKnown. A busy quad decode keeps the record pending. Resolving another ticket later cannot revise that already published layout.

CHECK.conflict[b,h,i] Reproduce the registration fixture's contradictory camera, then a corroborated packet, then a second publication on the same ticket. The disputed view should remain unavailable, the accepted correction should survive the late publication and an unrelated later unresolved pointer read should fall back to its own original camera.

# SRC-09 | From the bare world to the completed interface
> player | HUD UI windows mask alpha panel target compute state | SRC-01 SRC-04 SRC-08 SRC-10 BUS-11
@a P src/Addon.cpp 160-169,2458-2486,2491-2506
@b P third_party/good_render/good_render.h 36-45,107-139
@c P src/HudExtract.cpp 365-408,410-451
@d P src/HudExtract.cpp 451-478,480-510
@e P src/HudExtract.h 90-106
@f P src/ComputeBindings.h 6-49
@g P src/host/Host.cpp 367-386
@h P tests/DrawSurvey.h 542-550,604-627

## Keep the intermediate interface states distinct

CODE.gate[a] The player's wantsHud requires immersive and excludes demo. Without geometry it follows depthLayout.worldLabels. With geometry it requires gameHud or worldLabels and both walking and a current pair. world also requires XR capture before invoking HUD observation. Visible desktop UI does not guarantee these conditions.

CODE.begin[a,c,e] At WORLD_FINISHED, HUD observation closes the preceding interval. With no map, a context, pending bridge world and successful initialization it retains the camera ticket and starts native quad observation. The pending bridge image comes from earlier in the same world callback.

CODE.quads[c,h] Outside guarded self-drawing, the indexed wrapper can present six-index calls to HudQuads and closes a group on other counts. Other draw forms also signal boundaries. At BEFORE_WINDOWS and UI_FINISHED, HUD observation stops native collection before deciding whether there is a usable color target.

CODE.ui[b,c] With valid state, BEFORE_WINDOWS copies the currently bound color before later windows. UI_FINISHED attempts submit using its current RT0 and the scene mask, then finishes. A valid background and UI ending can still exist without a distinct pre-window copy. The host's own ImGui overlay occurs on its separate render path.

## Trace what is allowed to survive

CODE.validity[c,d] submit requires world, final color, source depth, a valid lens, plain resources, accepted color formats and a usable output slot. It discards an optional mask with wrong owner, wrong view family, nonzero first mip, incompatible extent relative to depth or an unknown input format. An absent mask need not prevent the entire submission.

CODE.compute[d,f] The compute pass binds up to eleven source positions and three writable outputs. Inputs can include the world, interface, depth, mask, panels, isolated name images, reconstructed segments, lettering and a recent prior result. ComputeBindings saves the compute program and instances, sampler, inputs, outputs, two constant ranges and predication and restores them after dispatch.

CODE.return[d,e] The producer copies the grid for readback, transfers native quad evidence, increments submitted and sets pending. Post also calls finish to close missing-boundary cases. That method clears current native state, ticket and temporary flags. The latest accepted source can still be returned by current when valid for the requested generation and time.

CHECK.partial[c,d,e,g] Run a synthetic scaled scene with one isolated world label and one late panel. Remove BEFORE_WINDOWS, then remove UI_FINISHED in a separate interval. Inspect panel availability, submit count, pending state and generation of the returned layout. An old panel incorrectly attached to the new world differs from deliberate reuse of a still-current complete layout.

# SRC-10 | PostRender closes a game interval before Present returns
> player | PostRender capture Bridge publish frame timestamps GamePicture | BOOT-04 SRC-02 SRC-07 SRC-09 CAP-01 BUS-01 BUS-11 BUS-12 TIME-01
@a P src/host/Host.cpp 367-387,474-485
@b P src/host/Present.cpp 21-48
@c P src/Addon.cpp 2491-2526,2570-2584
@d P src/Addon.cpp 802-826,1325-1337,1661-1720,1745-1757
@e P src/Addon.cpp 1876-1901,1908-1924
@f P src/GamePicture.h 5-43
@g P tests/DrawSurvey.h 528-541,618-627
@h P src/CardTime.h 366-388,399-410,431-445
@i P src/LiveSwitch.h 18-31,55-57

## Read the end of the interval in execution order

CODE.post[a,b,c] The host calls post after its menu pass but inside beforePresent. If inDraw is set, the add-on returns. Otherwise it finishes panel and HUD work, pulses state and attempts capture. A caught capture exception routes to fail. Later work includes preparation for the next panel, a card report attempt and game picture accounting.

CODE.control[d] capture samples XR status and can update adjacent scene permission before ticking control and selecting geometry. It handles completed-session cleanup before fetching swap buffer zero. Without a pending usable start or an active capture it clears presentation and HUD state, discards pending world data and returns.

CODE.start[d] The selected swap chain is borrowed. The back buffer determines the current device and adapter identity. A changed adapter outside startup triggers failure advice. Starting a session passes the adapter and effective settings, marks cleanup due and returns from this call without ordinary publication.

CODE.route[d,e] For an ongoing session, panel and gameplay state can hide the world. That or a disabled depth request invalidates pending world data. The nativePair flag additionally depends on a visible walking world, immersive non-demo settings, a current pair and projected status. This choice affects which images cross the bridge.

CODE.result[e] The producer calls showMenus and then bridge.publish. It does not branch on that Boolean return here. When the world is visible it can still call afterBridge to service scene collection. A busy screen transfer does not prove that geometry collection stalled.

## Interpret the card interval precisely

CODE.startstamp[c,f,g,i] On P, GamePicture::next ends the preceding timestamp span and arms the next eligible interval subject to the card-time switch. Inside passed, qualifying nonzero draws on the armed producer context call GamePicture::draw. It searches at most 64 such calls for no RT0 with a depth view bound and then requests its start stamp.

LIMIT.bounds[a,b,c,f,g] The code uses depth-only binding as a proxy for the first shadow draw. Its end call follows the add-on's post capture work and precedes original Present. The interval can contain the add-on's own GPU copies and overlay work. It excludes earlier draws and cannot by itself measure vanilla frame time or display delivery.

CHECK.stamps[f,h] Vary the synthetic first qualifying depth-only draw from position 64 to 65. Track start requests, missing samples and resolved timestamps separately. Reject disjoint, invalid-frequency and reversed spans. An unready query or absent stamp must not become a zero-duration game frame.
