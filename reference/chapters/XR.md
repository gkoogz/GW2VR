# XR-01 | Connecting and negotiating the extension set
> player | OpenXR GW2VRCore xrCreateInstance XR_KHR_D3D11_enable extensionNames plain retry | OXR-01 OXR-02 OXR-14 XR-02 XR-09 LIFE-02
@a P CMakeLists.txt 173-190
@b P src/Session.cpp 28-58,1488-1519,1531-1557
@c P src/XrExtensions.h 12-43
@d P src/Session.cpp 563-595,596-610,611-637
@e P src/Addon.cpp 913-923
@f P tests/EyeResolutionTests.cpp 28-43
@g P src/Session.cpp 71-82

## Choose the code path before interpreting a log

CODE.binary[a,b] GW2VRCore links the OpenXR loader. Its renderer sets GW2VR_LAB and GW2VR_FIXED_SHADERS alongside the player, distribution and standalone flags. The Win32 D3D11 translation unit selects the head worker, desktop panes and sheet hand paths. Treating all code under GW2VR_LAB as diagnostic would remove part of this player.

CODE.entry[b] Session.start ignores an already active session. Otherwise it joins a prior thread, invalidates head samples, resets bridge and menus, installs a clamped configuration and shows Connecting to OpenXR. It sets center and active, clears stop and launches run with the game adapter ID. A thread creation exception rolls back active. run asks for HIGHEST priority without checking success.

## From offered names to a live instance

CODE.discover[c,d] extensionNames queries the null layer twice and requires XR_SUCCESS both times. It accepts 1 to 4096 entries initially and a nonzero second count up to capacity. Every name needs a terminator in bounds, at least one byte and no space. Any malformed entry or caught exception discards the list. Sorted space-separated names support exact token matching.

CODE.prefix[d] The instance identifies GW2VR version 1, API 1.0.0. The first request always includes D3D11 support. An offered visibility mask joins this plain prefix. After it come optional Valve frame controller interaction, EXT hand tracking, hand tracking data source only with hand tracking, and Win32 performance counter conversion. Missing enumeration still permits the mandatory request.

CODE.retry[d,g] If extras were appended and creation fails, clear all four extra feature flags and retry the prefix. Only XR_ERROR_EXTENSION_NOT_PRESENT with a two-name prefix triggers the final D3D11-only attempt. A different error after dropping extras reaches the error mapper with visibility still requested. At most three creation calls occur.

CODE.functions[d] Clock conversion and mask query each need their own successful function lookup. Hand binding depends on the retained tracking flag. Controller setup runs even after loss of the optional Valve profile. A successful instance by itself establishes none of these optional services.

## What the extension log can prove

LIMIT.list[b,c,d,e] The status field holds the offered names after initialization. The add-on reports a changed list object in blocks split near 600 characters. Neither a particular retained request count nor a successful function lookup appears in that list. No eye tracking extension is requested here.

CHECK.downgrade[c,d,f] Use the fixture's count shrink from three to two and exact-token negative cases. Then offer every option, fail creation once generically and return extension missing on the next attempt. Expect counts six, two, one and no optional mask or conversion binding. Reverse the errors to verify the second generic failure stops the sequence.

# XR-02 | Which adapter can own the headset session?
> player | D3D11 LUID WrongGpu xrGetSystem xrCreateSession HMD sRGB featureLevel | OXR-03 OXR-04 XR-01 XR-03 LIFE-02 OS-02 OS-04
@a P src/Addon.cpp 1681-1711
@b P src/Bridge.cpp 17-29
@c P src/Session.cpp 631-657
@d P src/Session.cpp 658-689
@e P src/host/SystemD3D.h 7-22
@f P src/Session.cpp 83-83,690-710
@g P tests/BridgeTests.cpp 902-918

## Three identities must line up

CODE.game[a,b] The add-on takes buffer zero from the current swap chain and asks the texture for its owning device. On a changed device it reads the adapter description. Startup passes the LUID to the session thread. A later device change on a different LUID fails with a GPU change warning. A new device on the same adapter passes this particular check.

CODE.system[c] Runtime requests a head-mounted display system and its properties. It enumerates PRIMARY_STEREO into two view records and requires count two. For each eye, the recommendation comes from that view and each maximum is the smaller of the view and system swapchain limits. Invalid recommendation or maximum terminates initialization.

CODE.alpha[c] Environment blend modes are a separate optional check with capacity eight. passthrough records a successful enumeration containing ALPHA_BLEND among the inspected entries. A failed enumeration leaves it false. Nothing in this check acquires a camera image or verifies a visible keyboard.

CODE.match[b,d] The D3D11 requirements function must resolve to a non-null address and return graphics requirements. Compare both LowPart and HighPart of the required adapter LUID against the game. A mismatch throws WrongGpu. A fresh DXGI factory then enumerates adapters until it finds that same identity. Enumeration failure is checked, with no default-adapter escape.

## Construct the private rendering device

CODE.factory[d,e] createSystemDevice caches a D3D11CreateDevice pointer resolved through an absolute system-directory d3d11.dll path. An unavailable entry returns E_NOINTERFACE. Runtime passes the selected adapter, UNKNOWN driver type, BGRA support and the descending feature-level list 11.1, 11.0, 10.1, 10.0. A returned level below the headset minimum rejects the device.

CODE.binding[d,f] Setting GPU thread priority to 5 is conditional on obtaining IDXGIDevice. Only a successful set leads to readback. The blitter initializes on this private device and the session chains its D3D11 graphics binding. The game device supplies the adapter identity, while the private device supplies the binding.

CODE.surfaces[f] Runtime creates identity LOCAL and VIEW spaces and uses two calls to enumerate swapchain formats. Search order favors R8G8B8A8_UNORM_SRGB over B8G8R8A8_UNORM_SRGB even if the runtime lists BGRA first. Neither present yields an explicit 8-bit sRGB surface error after session creation.

CHECK.isolate[b,d,f,g] The simulated mismatch fixture flips a low bit and expects an error, clean teardown and WrongGpu. Repeat with only HighPart changed. Then use matching IDs, first with a feature minimum above the returned level, next with only linear formats. Separate failure at device validation from failure after space creation by counting session and space calls.

# XR-03 | Allocating eyes without splitting the pair
> player | prepareProjection EyeLimits Target submitted rejected swapchain resizeFailed RTV | OXR-04 OXR-10 XR-02 XR-07 USER-06 EYE-08
@a P src/Session.cpp 131-177,542-545
@b P src/EyeResolution.h 9-26,30-54
@c P src/Session.cpp 712-746,892-908,1034-1046,1187-1197
@d P src/Session.cpp 1977-1989,2258-2261,2274-2296
@e P src/SessionEnd.h 14-17
@f P tests/FakeXR.cpp 350-352,733-762,777-790
@g P tests/ProjectionTests.cpp 287-334

## What gets allocated

CODE.pools[a,c,d] Runtime has two Target arrays. projected serves live projection and the transition stage. eyes serves quads. The live, staged and ordinary projection entry points all call prepareProjection before locating views. Allocation can therefore succeed before a frame loses tracking. Presence of the resource alone cannot establish that the compositor received it.

CODE.target[a] Each Target owns a swapchain handle and a vector of D3D11 render target views. ensure returns on an identical live extent. Otherwise it clears old views and destroys its old chain, requests color attachment and sampled usage with one face, array slice, mip and sample, counts images, enumerates typed D3D11 records and creates one TEXTURE2D view per image in the selected format.

LIMIT.count[a,f] Image count is runtime data. Target builds its vector from the count and fill calls without an independent nonzero check or a retry on growth. The fixture enumerates two images per chain. A changing image count across calls would exercise behavior outside that fixture.

CODE.dimensions[b,c] Resolve renderScale against each recommended axis with integer truncation after scale quantization. A nonzero custom side instead gives a single constrained square for both eyes. sameSize compares all four dimensions and ignores limited. Matching submitted updates limited and clears rejected. Matching only rejected skips the attempt. Different menu selections can resolve to the same pair.

## Why resize has a temporary peak

CODE.exchange[a,c] When a prior projection pair exists, resize first closes idle quad targets. It builds both replacement targets locally. Only after both succeed does it exchange handles, views and dimensions into projected and set submitted. Destruction of the temporary targets releases the previous pair. acquiredMs and taken belong to the enclosing Target and remain until another take.

INFER.peak[a,c,f] At successful exchange the old and new projection chains may coexist. Estimate the color allocations from actual image counts times width times height times bytes per texel for each chain. A fake chain contains two images. That constant cannot establish a real runtime's image count, alignment overhead or residency.

CODE.failure[c,e] The local catch handles std::runtime_error, which also covers SessionFailure. It rethrows on a removed device. Otherwise a previous projected pair survives and the request is remembered as rejected. With no previous pair it tries 65 percent only when the fallback reduces at least one left-eye dimension. A second failure escapes. A smaller right eye alone cannot qualify.

CHECK.replay[c,d,f,g] The resize fixture starts with 448 by 400 recommended, reaches 439 square and rejects the second 535-square creation. Check for 439 in both eyes across two observations, resizeFailed and exactly two matching creations. From a cold start the same fault should yield 291 by 260. Restart without the fault should reach 535 square. Inspect projected status because a staged submission updates different counters.

# XR-04 | Navigating the runtime event and frame loop
> player | xrPollEvent READY FOCUSED SYNCHRONIZED shouldRender xrWaitFrame xrBeginFrame xrEndFrame | OXR-05 OXR-06 XR-05 XR-10 XR-14 HUD-08
@a P src/Session.h 81-101,108-117
@b P src/Session.cpp 1590-1636,1637-1677
@c P src/Session.cpp 1702-1750,1751-1794
@d P src/Session.cpp 2073-2087,2173-2189,2201-2218
@e P src/Session.cpp 71-82
@f P tests/FakeXR.cpp 598-619,638-657,819-824,872-893
@g P tests/BridgeTests.cpp 913-930

## Three different meanings of running

CODE.public[a,b] Session.active reads active_. Session.running requires active_ and no stop request. Session.capturing requires capture_ and no stop request. The frame loop also has a local running flag that rises only after a successful begin-session call. An active connection can still be waiting for READY. A stop request can close the public capture gate before the loop ends.

CODE.events[b] Each iteration drains xrPollEvent through XR_EVENT_UNAVAILABLE. Instance loss throws Lost. A reference-space change immediately requests recenter and alerts keyboard tracking. A visibility-mask event invalidates the indicated view for this session and primary stereo. State changes for other sessions are ignored.

CODE.visibility[b,c] Only VISIBLE and FOCUSED set presenting. Leaving both invalidates head input. A transition from FOCUSED to VISIBLE outside stopping additionally notifies the desktop hub. The foreground game-window check runs separately after begin-frame. An XR focus transition and a Windows focus transition can therefore generate different responses.

CODE.session[b] READY begins PRIMARY_STEREO, enables capture and reports waiting for a first game frame. Without a running session the loop sleeps 12 ms between polls unless ending. STOPPING disables capture and ends a running session. EXITING marks done. LOSS_PENDING throws Lost. A running session can continue waiting for frames outside the two presenting states.

## A frame can finish empty

CODE.order[b,c,d] Copy settings under lock and prepare, wait for a frame, optionally convert a performance counter sample, then call xrBeginFrame. Worker pair selection follows begin. Initialize an empty two-slot layer list with predictedDisplayTime and OPAQUE. Advance foreground and pane bookkeeping. The render block tests shouldRender and closing. Normal flow reaches xrEndFrame even when the block is skipped.

CODE.pause[c,d] A false shouldRender invalidates a live head ticket. After submission, outside closing, the loop reports Headset display paused and clears world, projection, stage, stereo, heading, remembered count and coverage. This path continues without setting capture_ false. A paused display does not imply disconnection.

LIMIT.result[c,e] The shared xr helper promotes XR_SESSION_LOSS_PENDING to a failure even though it is positive. Other positive statuses generally pass this wrapper. There is no branch at begin-frame that treats XR_FRAME_DISCARDED as a request to skip all work. A thrown exception can leave normal end-frame flow before submission.

CHECK.sequence[b,c,d,f,g] In the simulated runtime request hidden, visible and focused display in turn. Record the session-state events, shouldRender, capture flag, layer count and presence of a game sample. Hidden should still balance wait, begin and end with zero layers. Delay the initial publish after READY to separate another source of empty frames from display pause.

# XR-05 | Recenter, locate eyes and publish a head sample
> player | Anchor LOCAL VIEW xrLocateViews xrLocateSpace XrViewState relative sampleHead | OXR-08 OXR-09 CTL-02 XR-06 XR-11 USER-03 EYE-02
@a P src/Session.cpp 83-128
@b P src/Session.cpp 1612-1619,1788-1814
@c P src/Session.cpp 762-779,899-929,1034-1047,1187-1223
@d P src/Session.h 84-91
@e P src/HeadSample.h 44-58,64-92
@f P src/Session.cpp 816-839,842-869,1914-1918,1962-1966
@g P tests/FakeXR.cpp 680-720
@h P src/Settings.cpp 195-201

## An anchor is a point and a yaw

CODE.trigger[b,d] A recenter request sets center_ and invalidates head input immediately. The reference-space-change event follows the same path and resets keyboard tracking without inspecting changeTime. On a renderable frame, exchange center_ to false, drop any head ticket, reset heading and notify the world worker or local material renderer before attempting placement.

CODE.place[a,b] Placement locates VIEW in LOCAL at predictedDisplayTime. A successful call still needs valid orientation and position. Missing either clears anchor validity in the caller, sets center_ again and displays a tracking wait. The placement predicate does not require tracked bits. A call failure handled by xr can terminate the session instead.

MATH.yaw[a] Let q be the returned quaternion with real part w. Anchor yaw ψ is atan2 of 2(wy + xz) and 1 − 2(y² + x²). The original position becomes the origin. A room quad at distance d sits at origin plus (−d sin ψ, height, −d cos ψ) with yaw-only orientation. A tilt at recenter does not tilt this quad.

MATH.scale[a,h] Subtract origin from the eye position to obtain dx, dy, dz. With c = cos ψ and s = sin ψ the relative position is (c dx − s dz, dy, s dx + c dz) divided by worldScale, bounded from 0.5 to 2. Demo then adds 1.8 on Y. Inverse yaw rotates the eye quaternion. Each signed FOV angle becomes its own tangent.

MATH.example[a,h] At ψ = π/2, a displacement of 0.20 m in positive LOCAL X becomes positive relative Z. With worldScale 2 the renderer sees 0.10 units. A vertical displacement stays on Y. A sign reversal confined to horizontal motion therefore points toward the yaw transform or the chosen reference frame.

## The display and input predicates differ

CODE.locate[c,f] Projection requests PRIMARY_STEREO views in LOCAL at the display time. Count must equal two and both orientation and position must be valid. The worker can additionally ask about a future display. Submission takes the original current poses. worldViews can transform them in the room recorded with a previous pair to keep a reused world consistent.

CODE.head[b,c,e,f] A nonzero input ticket additionally needs presenting, a rendering frame, immersive mode and no demo, stop, closing or pending center. sampleHead requires both view tracking flags and a separate successful VIEW location with all four valid and tracked flags. Losing the live pair or finishing without a live projection invalidates input even when a stage draws correctly.

CHECK.split[a,b,c,g] The default fake toggles valid and tracked together. For a discriminating fixture return valid eyes and valid space locations but clear both tracked bits. Require a placed room, continued two-eye drawing given a ready source and an invalid head feed. Next remove only position validity on recenter. Expect another placement attempt on the next renderable frame.

# XR-06 | Building projection layers and retaining each lens
> player | XrCompositionLayerProjection projectionView quad fov lens coverage ALPHA_BLEND | OXR-09 OXR-11 DEP-07 LIFE-08 HUD-14 XR-08
@a P src/Session.cpp 1818-1844,1848-1874,1903-1918
@b P src/View.h 5-20
@c P src/Session.cpp 1921-1966,1967-2015
@d P src/Session.cpp 816-824,1008-1015,1134-1143,1454-1462
@e P src/Session.cpp 239-248,1751-1758,1781-1788
@f P src/Session.cpp 2201-2228,2258-2297
@g P src/Session.cpp 986-993,1346-1358
@h P tests/FakeXR.cpp 715-720,887-922,924-946

## The layer type follows the chosen path

CODE.source[a,b] An eligible source is cameraOnly when geometry is selected, or a complete set of color, world and depth. With a valid anchor live projection needs demo or immersive plus valid lens, positive zFar and an eligible source. Lens.valid tests both tanX and tanY greater than zero. A color-only picture can still feed a room surface.

CODE.stage[a,c] With geometry and a world worker, present attempts live projection. Otherwise the live branch calls renderViews. Travel can demote a successful projection to staged after it has drawn. An entered stage without a pair can also call renderStage when tracking and anchor permit. A projected or staged result produces the same OpenXR layer type.

CODE.layout[c,d,e] The layer uses LOCAL and exactly two projection views in one layer slot. submitEye copies the pose and FOV from each current XrView and uses that eye's swapchain with its whole extent. The zero-initialized subimage retains zero offset and array index. No separate submitted depth layer, HUD layer or camera texture is attached here.

CODE.alpha[c,e] Each frame starts OPAQUE with openings zero. openDesk requires keyboard enabled, blend support, successful drawer initialization and a wanted or shown opening. Exactly two successful draws set source-alpha composition and ALPHA_BLEND on the projection submission. A single successful eye leaves the opaque mode.

CODE.quads[c] The alternate branch requires no projection or stage, no selected geometry, valid tracking and anchor, and color. It fits the source uniformly to system width and height limits without upscaling. Two eye-specific quads require nonimmersive stereo, positive strength and far plane, and capacity for two layers. Otherwise one quad targets both eyes.

## Three quantities that can all be called FOV

MATH.units[b,d,f] Status horizontalFov and verticalFov use 114.59156 times atan of the corresponding game tangent, approximately twice the half-angle in degrees. headsetFov records the four signed XR angles per projected eye in radians. The horizontal eye span is right minus left. Substituting the game's symmetric horizontal angle for both eye records would discard any asymmetric frusta.

CODE.coverage[f,g] coverage accumulates half of each eye's rotationCoverage using the game lens or seated aperture, with a constant one per demo eye before weighting. lensCoverage separately averages two cover values in projected status. Projection and stage have separate pair and pixel counters. A two-quad frame can set stereo while leaving both pair counters unchanged.

CHECK.compare[c,d,f,h] Use unequal left and right FOVs and change only one eye's right edge. The fake compares both submitted views to those located at predicted time and requires distinct chains. Check projection versus stage counters independently. For two quads check complementary eye visibility, then force a one-layer limit and require BOTH.

# XR-07 | Acquiring and releasing a headset image
> player | Target xrAcquireSwapchainImage xrWaitSwapchainImage XR_TIMEOUT_EXPIRED drawLate LateImage | OXR-10 XR-03 XR-14 TIME-01 OS-05
@a P src/Session.cpp 131-153,180-222
@b P src/Session.cpp 986-1015,1098-1119,1165-1176,1315-1325
@c P src/Session.cpp 1338-1345,1372-1405,1454-1469,2101-2109
@d P src/LateImage.h 32-45,64-104,108-142,148-183
@e P src/Addon.cpp 828-837,1703-1709
@f P tests/LabEyes.h 1481-1489,1522-1533,2037-2051
@g P tests/FakeXR.cpp 574-578,765-774,792-817
@h P tests/LabTests.cpp 1063-1099
@i P src/LiveSwitch.h 6-11,18-37

## Normal order and timeout behavior

CODE.acquire[a,b] Target.draw takes a view, calls the renderer and releases the image. take records a start timestamp before acquire, obtains a runtime index, then waits with a timeout of 500,000,000 ns. Only after a successful wait path does it store elapsed milliseconds and index and return the bounds-checked view. The index need not alternate between frames.

CODE.timeout[a,g] XR_TIMEOUT_EXPIRED explicitly throws a restart error before release. Other checked failures also escape. No finally block releases an image if drawing throws. Target destruction clears views and closes the chain. The fake has a special imageRefused allowance for destruction in acquired state and session cleanup. That accommodation cannot establish behavior of a particular real runtime.

CODE.metric[a,c] work.acquire sums the two Target.acquiredMs fields when locateAt falls between begin and rendered. Each field includes acquisition and wait. Exchange and close do not reset it. A sum assembled from these fields alone cannot prove two successful waits during an interval that skipped drawing.

## Distinguish an available experiment from shipping order

CODE.default[b,c,d,e,i] Late-image and alternating switches start false. The player excludes the order-trial activation branch and clears trial state before startup. Normal worker presentation and stage use Target.draw. The selectable order in renderViews applies to inspected geometry on the local renderer. A forced single-order request there also excludes active adaptive resolution.

CODE.deferred[a,c,f] drawLate supplies a representative view and a callable that takes the real image at most once. When drawing directly to the display, the material renderer takes it early. When resolving an intermediate world, it can detach render targets, flush, acquire and then resolve. The outer function forces one take even if the callback never asks, then releases.

CODE.handover[c,d,f] A flush before acquisition can submit work already recorded on the private context. It gives no elapsed GPU completion time. In this route the headset-image timing mark comes after handOver returns. A measured pause can include driver and image wait time before any resolve into that target.

CODE.account[a,c,d,e] New-order pair accounting requires two increments of lateTakes. Merely selecting drawLate is insufficient. The histogram uses the left index and counts up to six slots. Any exception crossing drawLate sets the static failed flag and rethrows. Starting another session resets trial state alone. The method clearing failed is test-only.

CHECK.refusal[a,d,g,h] In the handoff fixture compare drawn eyes across orders, then repeat a single index under a 14 ms display period. Refuse the third subsequent wait. Expect error, no release of that refused image and a new session using usual order. A successful rerun alone would miss accidental late-order reentry, so inspect the order flag too.

# XR-08 | Converting visibility geometry into safe draw bands
> player | XrVisibility LensBands LensReport visible outline hidden mask LevelRim lensCoverage | OXR-12 XR-06 USER-07 EYE-08 ENV-05
@a P src/XrVisibility.h 10-28,32-74,78-118
@b P src/LensBands.h 13-70,77-136,139-175
@c P src/Session.cpp 295-301,621-629,1616-1620,2281-2287
@d P src/Session.cpp 1098-1119,1165-1174,1362-1375
@e P src/DynamicLevels.h 137-172
@f P tests/LitStereo.h 6370-6388
@g P src/WorldThread.h 847-857
@h P tests/EyeResolutionTests.cpp 44-61,92-126,161-193,204-236
@i P src/LiveSwitch.h 18-31
@j P tests/LabEyes.h 1486-1490

## Cache geometry per eye and project it per FOV

CODE.fetch[a,c,i] After successful extension lookup the display thread binds a query function. Each eye fetches on first use. It tries visible triangles, then with lens-forms enabled tries an outline and hidden triangles if earlier reads left no points. A nonempty mesh that fails later projection does not restart negotiation. Rebinding clears both eyes. A matching change event clears just the specified eye.

CODE.limits[a] Each form uses a count query then a fill requiring identical counts. The fetch ceiling is 8192 vertices and 49152 triangle indices or 16383 loop indices. An unindexed line loop uses vertex order. At least three loop points are needed. Consecutive pairs become degenerate triangles, including the closing edge, so the common projector can collect boundary spans.

MATH.rows[a,b] Changed FOV bytes trigger reprojection of cached geometry. Normalize X by subtracting the left tangent and dividing by the tangent width. Normalize Y downward from the upper tangent. Reject invalid indices, unordered or nonfinite spans and coordinates at least four units from normalized center on either axis. Use 64 horizontal rows with a 0.025 guard in normalized coordinates.

CODE.hidden[b] Hidden projection accepts at most 512 triangles even though fetch can accept more. For each band it samples nine horizontal lines including the guarded endpoints. Sorted hidden intervals connected to each outer edge within 0.0001 reduce the available span. An isolated hidden island in the middle does not carve an interior hole.

CODE.reject[a,b] Accept the measured mean row width only from 0.50 inclusive to 0.98 exclusive. Each row wholly inside the middle vertical 0.35 through 0.65 must also cover 0.28 through 0.72 horizontally. Rejection retains the measured fraction for diagnostics. Full and Unusable can both return no active bands.

## Which renderer actually uses the mask?

CODE.draw[c,d,e,f,j] The local geometry path can intersect these spans with the selected dynamic rim or pack them. LitStereo returns full coverage on missing shader, device, active area or GPU buffer. Its immutable constants are recreated on changed rows. A mask reported Used describes successful projection of runtime geometry. The separate coverage result includes the renderer's decision.

LIMIT.worker[c,d,g] The wider world worker explicitly supplies null coverage to each world eye. Runtime.cover starts at one per eye and the local inspecting branch assigns it. A worker submission with full reported coverage can coexist with valid extension negotiation. A retained lens report cannot alone establish trimming of this particular pair.

CHECK.cache[a,b,h] Use the octagonal mesh with a corrupt final right-eye index. Change only left FOV and require a shifted band without a new query. Invalidate left and fail the fill. The previous crop must disappear. Recover with another invalidation. Compare four groups of 128 versus 129 hidden triangles to expose the separate projection ceiling.

# XR-09 | Optional grip actions, palm sources and fingertip time
> player | Grips HandTips xrSyncActions xrLocateHandJointsEXT XR_VALVE_frame_controller_interaction KeyboardSearch | OXR-13 OXR-07 XR-01 HUD-14 HUD-15 USER-10
@a P src/Session.cpp 583-604,631-648,1671-1677,1807-1814
@b P src/KeyboardSearch.h 11-39,41-67
@c P src/KeyboardSearch.h 69-106
@d P src/KeyboardSearch.h 111-135,136-168,169-188
@e P src/KeyboardSearch.h 193-209,217-245,248-276,278-298
@f P tests/KeyFinderTests.cpp 53-101,122-138,171-175

## The controller request is lazy

CODE.start[a,d,e] Runtime binds the controller helper at initialization, with a flag recording whether the Valve Frame option survived instance creation. It delays action setup until a requested placement tries to read grips. KeyboardSearch steps with a valid anchor. Disabling the wanted predicate stops the placement search and consumes the request value, so the same value cannot start a fresh request on reenable.

CODE.profiles[d] Grips.make resolves eight functions, creates action set desk and one pose-input action controller with left and right hand subaction paths. Suggested bindings target each input/grip/pose. It tries KHR simple, Valve Index and Oculus Touch plus Valve Frame when enabled. One successful suggestion suffices to attempt attachment. Two identity-offset action spaces must then succeed.

CODE.retry[d,e] A failed make leaves tried set and ready false until close resets them. A later sync failure on a ready helper instead fails that read. Sync must return exactly XR_SUCCESS. Both grip spaces must locate in the supplied room at display time with POSITION_TRACKED. No orientation or button state enters this measurement.

## Two independent tracker pairs

CODE.bind[a,b,e] Each HandTips object queries chained hand system properties and resolves creation, destruction and joint-location functions. The converter is optional. The typing pair defaults to unobstructed data. The held pair requests controller data. When selection is supported each create asks for one source and the default joint set.

CODE.fallback[b,c,e] A rejected unobstructed creation can retry with the source selector removed. The explicit controller request has no equivalent retry. A failed creation marks that HandTips object failed and closes any partial pair. If grips fail, held palms can substitute when both hands are active with valid palm positions. Validity here is a different predicate from grip tracking.

CODE.press[b,c,e] The typing sampler prefers a successful positive conversion of the press counter. Each hand contributes up to five position-valid tips from active joint data. XR_ERROR_TIME_INVALID skips that hand. Other non-success marks the reader failed. If zero tips arrive at a distinct press time the code attempts display time. Even one tip at press time suppresses this fallback.

## Diagnose a missing sample

CODE.report[a,e] The report copies asking, pair seen, landed count and placement independently from the typing state. Found takes precedence over NoHands. When listening without a fit, failed readiness or at least three consecutive tipless eligible samples gives NoHands. The session copies this report before the current frame's step.

CHECK.routes[b,c,d,e,f] A synthetic fitter test supplies points directly and cannot establish runtime hand availability. Stub one successful profile with rejected sync, then provide active palms. Verify the placement path keeps sampling. Separately reject one press-time hand with TIME_INVALID while returning one opposite tip. Count location calls to distinguish partial evidence from a full display-time retry.

# XR-10 | Where game imports fit between OpenXR calls
> player | DisplayWait ImportWindow batchMutex queuedBatch acceptsEarlyPacket launch held xrWaitFrame | OXR-06 OXR-07 XR-04 XR-11 TIME-01 BUS-08
@a P tests/DisplayWait.h 11-70
@b P src/Session.cpp 1531-1543,1706-1729,2048-2073,2173-2181
@c P tests/LabEyes.h 877-885,921-926,935-948
@d P src/ImportWindow.h 26-48,57-102,103-128,141-151
@e P src/Session.cpp 2025-2047,2088-2112
@f P tests/PacingTests.cpp 426-446,450-478,480-493
@g P src/Session.cpp 1165-1176,1903-1915

## One pending wait, at most one opportunistic callback

CODE.eligibility[b,c,g] allowImport tests immersive, non-demo, geometry selected, presenting, no close, stop or center and local materialEyes readiness. That object needs a current live sequence, show, continuous, remembered turns and avatar following. It excludes pending work, prior import, panorama, live front, menu, discard or failure. It checks consumption, displayed sequence when applicable and the map boundary. Worker presence alone supplies none of those local prerequisites.

CODE.helper[a,b] DisplayWait starts a helper on the first accepted opportunity. Thread creation failure permanently falls back to a synchronous wait for this helper object. Once started it handles later waits even when imports are disallowed. The session thread publishes one session handle under batchMutex. The helper unlocks around xrWaitFrame, then stores result and state, clears the handle and wakes waiters.

CODE.race[a,b,c] If queuedBatch appears before the wait completes and import was allowed, the caller unlocks for one callback. It rechecks eligibility, tries afterProjection, relocks and waits only for completion. If the handle has already cleared there is no callback. Begin-frame follows the wait result. A queue notification cannot supply a frame timestamp.

## A second opportunity before submission

CODE.admit[b,d,e] ImportWindow.open receives a nonzero generation only for projected geometry. It rejects invalid time or display periods outside 4 through 250 ms. A changed generation, reverse time or gap above 500 ms resets history. Period tracks the minimum qualifying value up to 22.3 ms, initially falling back to 1000/60 ms when needed.

CODE.budget[d] Three accepted positive uploads are needed. A positive nonfinite or over-half-period sample clears the estimate and starts a 1200 ms cooldown. Otherwise new uploads get weight 0.28 after initialization. Cost must fit 33 percent of period and together with nonnegative CPU time fit 72 percent. Admission also needs three blocked counts or twelve steady pairs with sufficient remaining time.

CODE.deadline[b,d] A bounded hold needs eight return intervals and mean absolute deviation at most 6 ms over up to sixteen. Use the shortest interval minus estimated upload and 5 ms margin, capped at 20 ms from now. At most 1 ms remaining skips the wait. When the queue is empty a notification, stop or timeout ends the condition wait.

CODE.charge[b,c,d,e] held measures the pre-submit wait. launch measures an import reporting success. submit starts after those accounted intervals. After end-frame another eligibility check can attempt import. The material object guards against a second import until prepare resets its flag. The window's useless flag survives history reset and prevents timed holds.

CHECK.packet[d,f] In the bounded-wait model warm up on 30 ms returns with a 12.5 ms display period. An arrival 8 ms before the expected return should fit. An arrival just 1 ms before it should miss this opportunity. Verify end-call time as well as whether the packet moved.

# XR-11 | Requesting a future world and returning its images
> player | WorldLead WorldInbox PairExchange HeadView DisplayRetirement visit serial lease | XR-05 XR-12 CTL-14 LIFE-06 BUS-09 BUS-10 TIME-01 EYE-11
@a P src/Session.cpp 828-873,881-888,914-928,2090-2099
@b P src/WorldPace.h 189-214
@c P src/WorldInbox.h 15-72
@d P src/WorldThread.h 96-133,410-414,441-471,646-668
@e P src/PairExchange.h 18-87,120-150,152-177
@f P src/HeadView.h 14-27,55-68,107-125,139-160
@g P src/DisplayRetirement.h 9-65
@h P src/HeadView.h 219-238,274-280
@i P src/Session.cpp 1014-1020,1060-1071,1142-1148,1728-1746
@j P tests/HeadPaceTests.cpp 46-86,87-109
@k P tests/PacingTests.cpp 21-42
@l P src/WorldThread.h 576-601,622-632
@m P src/Session.cpp 1678-1683,1903-1918,2073-2087

## Prediction and command delivery

MATH.lead[a,b] Let T be predicted period clamped to 4 through 50 ms for the request. Initial lead is positive worker latency or 2T, plus half the larger of worker interval and T. Clamp into T through min(70 ms, 6T). With T = 10 ms and no samples this gives 25 ms. A latency of 800 ms saturates at 60 ms.

CODE.observe[a,b] Current unheld pairs contribute display prediction minus original request time, both on the XR display clock. Ignore duplicate display times, nonpositive requests, display predictions at or before their request and delays over eight periods. A clock reversal, gap above eight periods or period change over five percent clears the estimate on observation. Clamp each accepted delay to the lead bounds and apply 0.08 of the error limited to ±1.5 periods after initialization.

CODE.future[a] ask locates another stereo view at predicted time plus lead converted to nanoseconds. Count two, success and both validity flags select it. Otherwise use the current poses and store zero lead. Optics still come from the current FOVs. The request includes settings, frame metadata, transform, output dimensions, limits and format.

CODE.mailbox[c,d] Three slots separate writing, pending and reading. A later post can replace an unread request. Recenter and missing-projection commands travel separately. Each missing notification increments the serial. take returns the current serial and consumes the flags once, retaining the latest request when no replacement arrived. Two posts do not imply two world draws.

## Two different completions protect the same world

CODE.publish[d,e,l] The world path times two different intervals. Latency starts before drawing. The completion deadline starts after ending and flushing the GPU event. A first build lasting several seconds can enter latency without consuming the 2000 ms submission timeout. A single reflush at 100 ms keeps the same deadline. BUS-09 traces the three-slot publication sequence.

CODE.select[a,e,f,i,m] Selection occurs after begin-frame and before the current cycle asks for another world. A ready replacement changes the slot used by both eyes. freshPair tests the returned slot against the prior slot and whether a previous shown slot was displaced. The display can reuse the same pair across advancing predictions.

CODE.live[a,i] A live projection requires matching visit, an unheld pair newer than parkedAt, pair and worker serials at least liveSince, a live worker state and a worker status timestamp less than 1000 ms old. Failure clears turn, HUD, pointer rig and head feed. A staged hold uses a separate test with current visit, canHold and room below one.

CODE.return[e,f,g,h,i,m] Live and staged drawing both mark sampled world images before the display flush. mark consumes drawn_ once. BUS-10 follows the eight outstanding display events and missing-proof recovery. A replacement can leave a slot resting even after xrEndFrame. The display timeout starts with the first observed pending result and trips at 2000 ms.

CHECK.ninth[g,j,k] Mark one slot nine times, replace it, mark the next and replace again. Prove eight events. Neither resting slot should yet return. Prove the catch-up event and require both releases. Separately submit duplicate prediction timestamps to verify the lead estimate accepts at most one observation per display time.

# XR-12 | When a worker retires and the session stays alive
> player | headThread HeadPace rendererChanged headFailed retirement fallback world query | XR-11 XR-13 XR-14 USER-13 LIFE-10 TIME-01 OS-11
@a P src/Session.cpp 1558-1588,1677-1700,1733-1746,2116-2152
@b P src/HeadView.h 71-125,139-160,219-238
@c P src/WorldThread.h 116-125,172-181,262-274,333-353
@d P src/HeadPace.h 6-41,42-81
@e P src/Session.h 91-95,113-116
@f P src/Addon.cpp 1326-1337
@g P tests/LabControl.h 342-371
@h P tests/HeadThreadScene.inl 163-187,493-530
@i P src/Session.cpp 883-888,988-1015,1759-1767,2191-2199

## Three levels of failure

CODE.start[a,b,c] headThread is checked at startup. The display device must support feature level 11.0 and initialize the warp and completion queries. WorldThread captures its adapter and launches a separate worker. The display requests GPU priority 7. The world creates another BGRA-capable device with levels 11.1 or 11.0 and requests GPU priority 2. Neither request proves actual priority.

CODE.local[a,b,c] A startup exception caught in the head initialization block retires resources and records the failure reason without ending OpenXR. During use a failed image open or completion query can fail the worker. The first reason wins under lock. Stopping the inbox lets the worker unwind, close its exchange and set ended. The session stops selecting pairs from an already failed worker.

CODE.black[b,i] A failed warp draw first retries with the drawn position substituted into the target eye. A second failure clears that target to opaque black. Later foreground work can still draw and submit the eye. This path alone neither stops the worker nor establishes that the game capture is black.

## A healthy device can also trigger fallback

CODE.judge[a,d,i] Only projected geometry with a worker pair calls HeadPace.shown. The benefit test resets its counts under foreign load. The session excludes recent foreground loss through 500 ms and busy desktop panes from this judgment. Over at least 10 seconds of eligible time, fewer than 20 fresh pairs pass automatically. Otherwise shown frames must reach 1.2 times fresh pairs or the worker receives a failure.

CODE.pressure[d,h] The separate two-second pressure window still counts under foreign load. A prediction gap above 1.5 periods adds an integer miss estimate capped at 20. A missed share above three percent raises ease to at most two. Below half a percent calm windows can lower it. A relapse during probation doubles the calm requirement up to five.

## Returning capture to the local renderer

CODE.signal[a,b,e] On observing ended the session saves the reason, clears the pair, destroys the worker, retires views, resets head reporting, requests priority 5 and clears shown. Unless discard is active it sets rendererChanged_. The atomic take method clears this notification. A startup failure before a working renderer does not use that same ended-worker branch.

CODE.restart[e,f,g] The add-on forwards the notification into labControl.tick. A renderer change clears pacing. When capture remains open and free of a material failure with captures, a request or parked state, it calls leaveWorld to restart on the main renderer. That renderer needs a new private scene.

CHECK.inject[a,b,h] The head fixture injects a world failure after shared views exist and separately a failed headset completion query. Require no open views, one change notification, a nonempty reason, active session and direct projection after rebuilding. A stage alone is insufficient. Also simulate fresh pairs every display for ten seconds with judgment enabled and disabled to isolate the benefit test.

# XR-13 | Reading session counters without mixing time origins
> player | Status head ageMs sceneAge presented projectionPairs displayMs cardLedger gpuParts | OXR-07 TIME-01 XR-04 XR-11 USER-11 ENV-06
@a P src/Session.h 20-79
@b P src/Session.cpp 1499-1507,1520-1529,1671-1676,1720-1729
@c P src/Session.cpp 2088-2112,2119-2152,2181-2199
@d P src/Session.cpp 2201-2228,2230-2256,2258-2298
@e P src/WorldThread.h 782-803,822-825
@f P src/CardTime.h 111-117,190-200,202-222
@g P src/Addon.cpp 924-955,957-974,2368-2377
@h P tests/FakeXR.cpp 407-417,535-545
@i P tests/LabTests.cpp 1102-1116

## A snapshot is coherent in memory but spans several updates

CODE.snapshot[a,b,c,d] Session.status copies state under lock. The producer writes keys before frame wait, head and pane reports in another locked block and nonempty submission fields later. Start clears state. The pause branch clears selected flags and continues before refreshing head and pane fields. A single poll can therefore combine new keyboard evidence with prior image evidence.

CODE.count[d,g] presented increases once inside the successful nonempty status branch. Each live projection adds one projectionPairs and both subimage areas to projectionPixels. Stage updates its own counts. scenes advances once per changed nonzero shown ID during projected geometry. Reading two IDs six apart can still mean a single increment. Quads can advance presented while all three of these other counts remain fixed.

CODE.retained[c,d] The current output width uses the first target of the selected route. submitted, worldSize, headsetFov, resizeFailed and lens results update only inside the projected branch. A pause, tracking wait or intervening stage can leave prior values intact. Read the route flags and counter changes before treating those fields as current measurements.

## Capture time, world start and requested display time

MATH.ages[c,d,e] WorldThread sets pair.captured during preparation to CameraTrack time minus lab age. pair.started is the worker draw input timestamp. At display, sceneAge derives from submission minus captured, clamped into 0 through one billion ms and truncated. The head report averages submission minus started. Subtracting these two ages as a latency measurement would also mix aggregation windows.

CODE.window[c,d] For displayed worker geometry the head report accumulates every shown frame and each fresh pair. After at least 2000 ms it publishes rates, age, GPU cost, size, missed and ease, then increments serial. An intervening ineligible frame resets the window and both rates. displayMs independently retains the smallest predicted period strictly between 1 and 100 ms.

CODE.components[c,d] With a world worker, local positive GPU samples smooth into warpMs. A worker sample replaces work.gpu. On a report, worker query counts and parts replace local parts except for desktop Windows timing. Its run count is scaled by the ratio of worker to local pairs when a local denominator exists.

## Optional clock evidence

CODE.lead[b,f,g] After wait, successful QPC conversion can feed the ledger. It requires positive timestamps in increasing order, lead below 2000 ms and positive period below 200 ms. At most 2048 leads enter the sorted median and fifth and ninety-fifth percentile calculation. The player clears this ledger on the reporting path where the alternate build emits detailed diagnostics.

CHECK.clocks[b,f,h,i] Compare fake conversion seven periods before prediction against failure, zero, five milliseconds after prediction, missing function and absent extension. The fixture expects only the first to report valid leads and all six to sustain frame production. Even a valid lead measures prediction distance at sampling, without a photon or scanout timestamp.

# XR-14 | Stop, teardown and the next permitted start
> player | requestStop xrRequestExitSession STOPPING xrEndSession join SessionEnd unload | OXR-05 OXR-06 XR-01 XR-04 XR-07 LIFE-02 BOOT-09
@a P src/Addon.cpp 602-613,1661-1680,2231-2246,2782-2824
@b P src/Session.h 81-90,108-117
@c P src/Session.cpp 71-82,546-562,1488-1512,1531-1542
@d P src/Session.cpp 1606-1615,1647-1670,1788-1795,2299-2316
@e P tests/DisplayWait.h 21-47,48-70
@f P src/WorldThread.h 116-125,172-181,262-274
@g P src/AutoStart.h 31-50
@h P tests/FakeXR.cpp 451-456,574-578,607-619
@i P tests/BridgeTests.cpp 913-920,928-939
@j P tests/HeadThreadScene.inl 532-551

## A stop request changes input before teardown

CODE.request[a,b] stopVr cancels a pending start and pending geometry start, records whether XR is active, requests stop when needed and notifies automatic startup. Session.requestStop sets the atomic flag and invalidates head input. Public running and capturing immediately test false with that flag. active can remain true. A separate add-on failure also requests stop and raises a visible warning.

CODE.exit[d] At a loop boundary a stop before begin-session can break immediately. With a running session the first stop enters closing, stops the pane room, calls xrRequestExitSession and sets a deadline 1500 ms after the call returns. Closing suppresses new rendering. STOPPING clears capture and calls xrEndSession if running. EXITING alone marks done.

LIMIT.deadline[b,c,d,e,f] The deadline is checked between iterations. It cannot preempt a blocked API call, event drain, world-thread join or final resource destruction. Expiry breaks the loop without synthesizing STOPPING. The helper destructor signals shutdown and joins but a thread inside xrWaitFrame must still return. The 1500 ms constant gives no upper bound on unloading the module.

## Who releases which resources?

CODE.order[c,e,f] DisplayWait is constructed after Runtime and destroyed before it during scope exit. Runtime stops panes, invalidates head input, destroys the world worker, clears and flushes the display context, closes quad then projection chains, closes keyboard resources and destroys VIEW, LOCAL, session and instance in order. Destruction calls here do not pass through the checked xr wrapper.

CODE.status[c,d,g] A normal loop exit uses Stopped when stop_ is set and Closed otherwise. SessionFailure preserves its category. Checked runtime unavailability maps to NoRuntime, unavailable form factor to NoHeadset and session or instance loss to Lost. Other exceptions reach Failed. Automatic startup gives NoHeadset and Lost retry paths. Closed and Stopped lead to Held.

CODE.next[a,b,c,d] At the end the session clears capture and foreground state, resets shared load indicators and finally clears active_. On a later cleanup post the add-on joins, resets the bridge, reports graphics failure and releases its game device. A subsequent start joins again if necessary and resets state, menus, bridge and center request.

CODE.unload[a] Full unload drops the pane input thread, requests stop, detaches host callbacks, pointer and axes, stops window handling, removes hotkeys, watch and GUI callbacks and closes the game subscription. It requests stop again, joins, retires capture and replay resources, attempts any pending save and deletes the add-on.

CHECK.repeat[c,d,h,i,j] Repeat the simulated session twice through mono, stereo, resize and stop. Require inactive, clean handle counts and Stopped. Then stop with a delayed world draw and during startup. A fixture that immediately queues STOPPING cannot verify the deadline path. Test delayed events separately and distinguish time inside an outstanding wait from time spent rechecking the deadline.
