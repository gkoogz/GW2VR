
# OXR-01 | Runtime discovery before a headset exists
> base | OpenXR loader ActiveRuntime manifest XR_RUNTIME_JSON Win64 SteamVR Meta bootstrap | OS-01 OXR-02 BOOT-01 XR-01 ENV-06

@a W xr.loader
@b W xr.stage
@c W xr.intro
@d P CMakeLists.txt 8-21,173-188
@e P src/Session.cpp 567-610

## Resolve the chain outside the game

SPEC.loader[a] Distinguish application, loader, optional API layers and runtime. On the normal 64-bit Windows path the OpenXR loader looks for ActiveRuntime below HKEY_LOCAL_MACHINE\SOFTWARE\Khronos\OpenXR\1. Its value refers to a runtime manifest. A permitted process override via XR_RUNTIME_JSON changes where the loader looks. A manifest path alone gives no assurance the library is loadable or will find the intended HMD.

SPEC.instance[a,b,c] Application calls are resolved through the loader and the current runtime stack. An instance owns API state for an application. Successful instance creation is earlier than obtaining a system, negotiating an adapter, creating a session and becoming visible. Keep those observation points distinct when a headset connects to a streaming application yet cannot show the game.

CODE.version[d,e] The build pins OpenXR-SDK release-1.1.65. The player core links the loader. The instance request names GW2VR and sets API version 1.0.0. The build-time header version, requested core version, loader implementation, runtime build, extension revisions and product build are independent numbers.

## Diagnostic path for a headset change

INFER.stale[a,b,e] A user can see a Steam desktop inside a headset while a Windows process resolves another vendor's runtime. Steam transport reachability says little about which runtime answers this new instance. Conversely, a correctly resolved runtime can still fail to enumerate a usable device. Neither symptom by itself implicates scene replay.

CHECK.manifest[a,e] Inspect the target process's bitness, launch environment, manifest choice, accessible runtime and enabled API layers before launch. Record runtime properties where available, then the result of instance creation and the HMD system query. Preserve the actual failing call. Collect machine-specific paths only in local evidence, with stable redacted identifiers in the shared record.

LIMIT.ownership[a,d,e] The existence of a setup check or a linked loader does not transfer control of the global default runtime to this renderer. Changing a system-wide setting changes other applications' conditions and would confound a timing test. Keep any previously selected runtime change tied to the session where it was made.

# OXR-02 | Versions, available extensions and effective features
> base | xrEnumerateInstanceExtensionProperties xrCreateInstance apiVersion capability support optional extension | OXR-01 OXR-03 OXR-12 XR-01

@a W xr.common
@b W xr.stage
@c P src/Session.cpp 567-630
@d P CMakeLists.txt 173-186
@e W xr.time
@f W xr.mask

## Six facts that can differ for a single feature

SPEC.version[a,b] API versions encode major, minor and patch. Enabling an extension is an application choice in the instance contract. A runtime exposing a name does not automatically enable that extension in the current instance. Check whether an extension's commands also depend on a particular system or session.

INFER.chain[b,c] Record, in order, the compiled path, the advertised name, the enabled list on the successful creation attempt, the function address, support for the active system and a valid result on the frame of interest. A missing link puts an upper bound on what the player could have used. A successful optional probe on the first attempt does not survive every retry.

CODE.group[c] D3D11 is the first requested extension. When supported and compiled in, the visibility mask joins a small initial group. Additional requests can include a Valve controller interaction profile, hand tracking, the hand data source extension conditional on hand tracking, and Win32 performance counter conversion.

CODE.retry[c] A failed creation with more than the initial group clears hands, clock, sources and frames and retries the smaller set. A missing extension result with more than the single mandatory request can cause a final attempt with D3D11 alone. Initial enumeration and effective enablement can legitimately diverge.

## Respect conditional compilation

CODE.core[c,d] The renderer function assigns GW2VR_LAB and GW2VR_FIXED_SHADERS to the player core as well. A filename under tests or a LAB guard is insufficient to exclude a facility from the player. Conversely, separate recording defines and simulator entry points need their own build evidence.

LIMIT.resolution[c,e,f] The player resolves optional time and visibility functions through the successful instance. A resolved name does not tell whether a later mesh exists, which clock was used by an individual metric, or whether a rendering optimization was profitable.

CHECK.matrix[a,c] Test no optional names, names that enumerate but fail combined creation, an unavailable optional command, a valid yet empty mask and a second instance with fewer permissions. Record requested and retained options separately. Fail if an old function pointer or per-system capability crosses an instance boundary.

# OXR-03 | System choice, graphics binding and adapter identity
> base | xrGetSystem HMD XrSystemId LUID D3D11 minimum feature system graphics requirements mismatch | OS-02 OXR-01 OXR-04 XR-02

@a W xr.system
@b W xr.d3d
@c W ms.adapter
@d P src/Session.cpp 631-641,658-695

## Several identities, one compatible path

SPEC.system[a] A form factor selects a system known to the runtime. A system ID groups related capabilities, potentially from multiple physical components. It is meaningful within the API instance that supplied it. Do not equate this ID with a manufacturer's model string, serial number, GPU index or Windows display number.

SPEC.graphic[b] The D3D11 binding requires a requirements query for the relevant instance and system before session creation. The result describes the required adapter by LUID and a minimum feature level. The application supplies a suitable graphics device to the session. Permission to create a D3D11 device on Windows is a weaker condition.

CODE.order[d] GW2VR requests the head-mounted form factor, obtains system properties, configures optional input, checks the primary views, resolves xrGetD3D11GraphicsRequirementsKHR and issues the query. It rejects a different game adapter with WrongGpu before proceeding to its rendering device. A headset brand cannot predict this branch.

## Failure isolation on mixed graphics systems

INFER.mixed[b,c,d] A notebook may have integrated display hardware and a discrete rendering adapter. A desktop may have multiple discrete GPUs. A monitor connector, an adapter enumeration ordinal and the engine's active device can describe different things. Compare actual adapter identity on the D3D device and graphics requirements in the same boot.

LIMIT.shared[b,d] Even matching identities do not establish that the runtime accepts a given sample count, format, view configuration or maximum size. They also do not imply that two contexts share storage automatically. An explicit transfer mechanism still needs to meet its own creation and synchronization constraints.

CHECK.failure[a,b,d] Reproduce with a synthetic system missing the form factor, an absent function pointer, rejected graphics requirements, mismatched identities, insufficient device feature level and failed session construction. Expect distinct first failures. Do not reduce an adapter mismatch to a generic headset connection problem.

OPEN.routes[b,d] A cross-adapter path would require an independently validated transport, synchronization and color contract for every exchanged resource. It would also have to meet display latency targets on both adapters. This reference records the current rejection and provides no evidence of such a path working.

# OXR-04 | Primary stereo versus the physical displays
> base | PRIMARY_STEREO display resolution recommendation maximum asymmetric eyes pixels imageRect sample count | NAT-08 OXR-03 OXR-05 XR-03 ENV-05

@a W xr.views
@b W xr.system
@c P src/Session.cpp 638-657,702-709
@d P src/EyeResolution.h 6-55

## The view index is significant

SPEC.pair[a] In primary stereo the projection layer has two defined views. Index zero represents the left eye and one the right. A runtime can support additional configurations. Two projection views do not establish the number of panels, the arrangement of transmitted images, their physical subpixels or an application's ability to render a separate high-detail inset.

SPEC.size[a,b] Read recommended image rectangle width and height, per-view maxima, sample counts and system swapchain limits. A recommendation concerns a view's image rectangle in a swapchain. That dimension may account for optical or runtime considerations. It is not a direct readout of native physical panel dimensions.

CODE.bounds[c,d] This player expects exactly two primary stereo views. It intersects each reported maximum with the system's maximum on each axis. It rejects zero dimensions. In percentage mode dimensions derive independently from the recommendations and are limited again in the add-on. Manual entry uses the common square that fits both eyes.

## Make scale claims falsifiable

MATH.area[d] For equal square recommendations of 3,036 per eye and a 60% scale, integer truncation yields 1,821 pixels per side. Two full rectangles cover 6,632,082 pixel locations versus 18,434,592 at 100% before masking or internal scaling. Compare using the exact product for the recorded dimensions. A linear factor of 0.60 has nominal area factor 0.36.

MATH.asym[d] For an illustrative 2,000 × 2,200 left view and a 2,100 × 2,240 right view, a scale of 0.80 before clamps yields 1,600 × 1,760 and 1,680 × 1,792. A common manual 1,600 square instead discards part of both recommendations. Comparing only the first eye's width hides this distinction.

LIMIT.throughput[a,c,d] Eye image area predicts demand for some full-surface operations. It does not determine submitted geometry count, front-end shader cost, desktop resolution, decoded stream size or display cadence. The runtime image extent can stay fixed while an internal world target changes.

CHECK.identity[a,c,d] Log ordered recommendations, resolved dimensions, actual allocated dimensions, rendered world dimensions and submitted subrects together. Include both axes of both eyes. Record which measurements came from a simulator. A request for 100% is not a receipt for a particular number of bytes.

# OXR-05 | Session visibility, XR focus and operating-system focus
> base | session READY SYNCHRONIZED VISIBLE FOCUSED STOPPING events xrPollEvent xrBeginSession | OXR-03 OXR-06 XR-04 CTL-01

@a W xr.session
@b P src/Session.cpp 1608-1658,1783-1797
@c P src/Session.cpp 41-53,1756-1773
@d W xr.frame

## Keep three gates separate

SPEC.states[a] A newly created session begins idle. Runtime state-change events coordinate readiness, start, synchronization, visibility, input focus and termination. Begin when ready for the selected configuration. Reaching synchronization can precede any user-visible image. Visibility permits presentation. XR input focus can arrive later and can be lost while the session stays visible.

SPEC.render[a,d] Whether the runtime currently asks for a picture arrives with the frame state. A running session can have intervals in which submitting no layers is appropriate. Displaying a dashboard or changing focus can change eligible work without constituting removal of the D3D device.

CODE.events[b] Session drains available events, ignores state transitions for a different session, begins primary stereo at READY, and marks capture active. It treats VISIBLE and FOCUSED as presenting and invalidates the head sample outside these states. STOPPING drops capture, ends a running session and takes the exit path. Loss pending and instance loss have distinct failure messages.

## A camera can fail while stereo still works

CODE.controls[b,c] The implementation separates visible pose-driven behavior from XR action focus. The pane path also reacts to a transition out of XR focus. A display ticket is invalidated for additional reasons including closing, stopping, pending center, a demo, a nonimmersive mode or a frame with no requested render. A game-window input requirement is an additional independent condition.

INFER.failure[a,b] A single Boolean called focused cannot decide all of these questions. Requiring FOCUSED to update a visible camera can freeze culling on a runtime that withholds controller focus. Allowing every visible application to send physical controls can instead affect a different foreground program.

CHECK.matrix[a,b,c,d] Hold the world and tracking sample constant and change one state at a time. Cover visible yet unfocused, focused with unrelated foreground, presentable with shouldRender false, dashboard loss, stop and restart. Verify submissions, head ticket validity, actual game camera response and client input ownership separately. A correct frame count can coexist with a failed camera.

# OXR-06 | The frame loop is a pacing contract
> base | xrWaitFrame xrBeginFrame xrEndFrame shouldRender predictedDisplayTime predictedDisplayPeriod pacing | OXR-05 OXR-07 OXR-10 XR-04 TIME-01

@a W xr.frame
@b W xr.session
@c P src/Session.cpp 1717-1746,1783-1795,2048-2074,2181-2197
@d W xr.common

## What each call contributes

SPEC.wait[a,b] xrWaitFrame paces the application. It yields a prediction for display, an expected period and whether to do the rendering work. The expected time corresponds to the middle of an intended display interval. The runtime can adapt its predictions and throttle based on earlier performance. Wait time therefore combines scheduling and workload effects.

SPEC.order[a] The application begins a waited frame, performs the frame's work and ends with a description of layers to submit. The API defines ordering for pipelined calls, including the relationship between a previous begin and the next wait. A local worker preparing a future world is a separate operation. It does not own a second independent frame loop for that session.

CODE.client[c] GW2VR waits on the session, can sample the predicted time against a converted clock, records a wait duration, begins the frame, then takes a current world pair when the worker path is active. It passes the prediction as the requested display time. There is provision for bounded import work between rendering and the end call.

## Absence of a new image

SPEC.skip[a] If shouldRender is false, the API guidance is to avoid expensive graphics work for that frame while continuing synchronization as appropriate for a running session, including ending without layers. Do not count every successful end as new visible content.

MATH.deadline[a,d] A nominal 90 Hz period is 11.111 repeating ms. A 45 Hz application period is 22.222 repeating ms. The reported interval can differ from the physical refresh cycle. Treat predictedDisplayPeriod × 10⁻⁶ as milliseconds. Do not divide a new-scene count by a hardware marketing frequency to estimate deadline misses.

LIMIT.age[a,c] A short xrEndFrame CPU interval can coexist with a deep queue. A fast xrWaitFrame return may mean the client arrived late, or that the runtime is pacing differently. Neither proves a displayed image was fresh.

CHECK.timeline[a,c] Record wait entry, wait exit, returned prediction, begin, selected world identity, per-eye waits, final GPU submission, end entry and result, with zero-layer frames retained. Test intervals where the layer changes but the world identity stays equal, and where a source arrived but was superseded. Report the cadence of ends with content, the cadence of distinct worlds selected and runtime-confirmed visibility as separate results.

# OXR-07 | XrTime, Win32 counters and incompatible clocks
> base | XrTime XrDuration QPC monotonic epoch nanoseconds conversion deadline timestamp | OS-06 OXR-06 OXR-08 XR-04 TIME-01

@a W xr.common
@b W xr.time
@c W ms.counter
@d P src/Session.cpp 584-618,1716-1727,2086-2095
@e W xr.frame

## Use the clock that defined the deadline

SPEC.epoch[a] XrTime is a signed 64-bit count in nanoseconds relative to a runtime-defined epoch. Its numerical unit need not equal the granularity of the clock. XrDuration is a duration. A time and a duration can have identical machine representation while answering different questions.

SPEC.convert[b,c] The Win32 performance-counter conversion extension exposes conversions between a performance-counter timestamp and the runtime clock. A count from QueryPerformanceCounter is in counter units. Frequency is needed for a counter difference expressed in seconds. Frequency by itself cannot reveal where the runtime chose time zero.

CODE.sample[d] The implementation asks for clock conversion when offered. The reduced retry can disable it. If the resolved conversion exists and both the counter read and conversion succeed, the display ledger receives a predicted time, the converted point and a period. The code separately records CPU wait duration. A simple scaled prediction is still a point in the runtime clock.

## Worked alignment

MATH.lead[a,b,e] With predicted display at 57,000,500,000 ns and a same-domain sample at 56,993,000,000 ns, remaining predicted lead is +7.5 ms. A later sample at 57,001,500,000 gives −1.0 ms. Preserve the sign. The latter shows passage of the intended midpoint at the sample, without proving what the compositor eventually displayed.

INFER.uncertainty[b,c,d] A sample taken after the runtime wait captures the application at that sample. Scheduling can intervene before the first draw. For a calibration pair bracket the conversion and query with counter reads and retain the width of that bracket. Long brackets undermine claims about submillisecond savings.

LIMIT.cross[a,c] Do not subtract GetTickCount64, UTC log stamps, raw GPU ticks or a Python timer directly from predictedDisplayTime. An unknown offset invalidates absolute alignment. Comparable elapsed intervals can still be useful after independent scale and disjoint checks.

CHECK.reconnect[a,b,d] Exercise extension unavailable, name advertised but command unusable, repeated conversion failures, runtime restart and a missed display. Require an explicit missing value when clocks cannot be joined. Reset any learned offset across a session or runtime change until independently verified.

# OXR-08 | Space, origin, units and the difference between valid and tracked
> base | LOCAL VIEW XrSpace xrLocateSpace yaw recenter location flags canted head axes | NAT-06 OXR-05 OXR-09 XR-05 CTL-01

@a W xr.spaces
@b W xr.common
@c P src/Session.cpp 89-106,696-701,762-781,1608-1616
@d P src/Session.cpp 902-928,1040-1050,1189-1201
@e W xr.frame

## Describe the transform completely

SPEC.space[a,b] Standard XR coordinates are right-handed with metric translations. In VIEW, positive X points right, positive Y up and negative Z forward. VIEW follows the viewer. LOCAL defines a gravity-aligned origin, which can be affected by runtime recentering. Neither defines Tyria's origin or a user's preferred boom length.

CODE.anchor[c] The player creates LOCAL and VIEW spaces. Anchor::place asks where VIEW is in LOCAL at the supplied time, requires both orientation and position validity, stores the position and extracts a yaw from the quaternion. Its simple forward displacement uses negative sine on X and negative cosine on Z with height applied on Y.

MATH.origin[c] For a valid anchor at the local origin and a distance of 2 m, yaw zero yields (0, height, −2). A positive π/2 yaw yields (−2, height, 0), up to rounding. This is a sign check for this formula only. Screen coordinates, game camera bearings and desktop mouse deltas need their own conversions.

## Valid pose versus fresh control data

SPEC.flags[a,e] Position and orientation have separate validity and tracking status. Runtime inference can preserve a valid pose after direct tracking is lost. Recovered estimates may change abruptly. A correct matrix with stale tracking can still be unsuitable as an input-control signal.

CODE.head[c,d] The display's optional head sample requires both tracked bits for the views and both valid and tracked components for a separate head-space location at the eye time. Failure invalidates the sample without unconditionally aborting an otherwise drawable pair. The ordinary view paths check for two valid views. Averaging eye quaternions could silently change a canted-view headset's forward direction.

OPEN.change[a,c] The runtime can announce a reference change with an effective time. The inspected event path requests recenter and informs the keyboard subsystem on receipt. Does a future effective change yield one stale anchor or a second jump? Record event receipt, changeTime, locate time and new space relationship before attributing a discontinuity to world culling.

CHECK.edges[a,c,d] Vary orientation tracking, position tracking and validity independently while holding the world packet fixed. Repeat after recenter and on a canted setup. Verify display policy and control eligibility separately. Preserve which space and instant each observer used.

# OXR-09 | Project a ray through an asymmetric eye
> base | XrFovf xrLocateViews tan projection signed FOV offcenter IPD yaw focal gaze | OXR-04 OXR-08 OXR-11 XR-05 EYE-01

@a W xr.core
@b W xr.frame
@c P src/Session.cpp 107-128,900-931,1040-1051
@d W xr.views

## Use the orientation and the sides of this view

SPEC.angles[a,b] Locate views for the configuration, space and predicted time. A view supplies a pose and signed angular extents in radians. Conventionally right and up are positive. View bounds generally need not be equal and opposite. The specification also defines flipped bounds. A derivation for ordinary ordered angles needs a separate check for those cases.

CODE.relative[c] Anchor::relative removes the recentered yaw from orientation and translation. It leaves residual head pitch and roll, normalizes position by worldScale with a separate demo offset, and takes the tangent of each returned FOV side. Each eye gets its own transform. The renderer does not derive the headset FOV from the desktop aspect.

MATH.map[a,c] Let l, r, d, u be tangents of the four angles. For a forward ray (x, y, z) in the eye frame with z < 0 use s = x/(−z), t = y/(−z). Normalized coordinates for a top-left image are U = (s−l)/(r−l), V = (u−t)/(u−d). Apply the actual image rectangle including its origin. Reject degenerate denominators.

MATH.reverse[a,c] A pixel center (i+0.5, j+0.5) in a zero-offset W × H rectangle gives U and V by division. An unnormalized ray is (l+U(r−l), u−V(u−d), −1). Rotate by the individual view orientation and start from its position. Normalization changes ray length convention. A linear depth along negative Z is not a radial range.

## Error with a symmetric shortcut

MATH.example[a] With l=−1.2 and r=0.8, straight ahead in that eye is U=0.6. A forced U=0.5 introduces an error of 200 pixels in a 2,000-pixel-wide viewport. Such an error can be horizontal without appearing identically in the other eye. These are illustrative tangents.

CHECK.reference[a,b,c,d] For every view round-trip the center, four near corners, one point in front at known distance, and a shared world anchor. Include canted eyes, offset image rectangles and a change in projection with unchanged image size. Verify center directions separately from binocular convergence.

LIMIT.parallax[b,c] A source texture sampled in desktop coordinates cannot gain missing eye visibility from this math. Once both rays are correct a cross-eye error can still come from missing objects, wrong reference depth, animation age or a screen-space mask.

# OXR-10 | Acquire, wait, draw, release and destroy
> base | XrSwapchain acquire wait release timeout XR_TIMEOUT_EXPIRED destroy ownership | OS-05 OS-12 OXR-06 XR-03

@a W xr.frame
@b W xr.d3d
@c P src/Session.cpp 148-213
@d P src/Session.cpp 712-746

## Ownership protocol of one runtime image

SPEC.images[a,b] A runtime swapchain exposes images to an application through the graphics binding. Treat those images as belonging to the swapchain. The application builds compatible render views, uses them only under the ownership rules and relinquishes the relevant image for composition. The desktop swap effect does not define this lifecycle.

SPEC.wait[a] Acquiring gives an index. Wait for the oldest acquired image that has not successfully completed the wait before writing it. After a successful wait, release that image before waiting for another acquired image on the chain. The wait can last longer than its nominal timeout under contention.

SPEC.timeout[a] XR_TIMEOUT_EXPIRED is a nonnegative status that can satisfy a generic success predicate. It does not hand the image to the writer. Another wait would refer to the same pending image. Do not advance the state machine from a generic success check alone.

CODE.take[c] Target::ensure creates a sampled color attachment, one face, layer, mip and sample. It enumerates D3D11 images and makes a render-target view for each. Target::take acquires, requests a 500,000,000 ns wait and explicitly throws on timeout. The intended outcome of that failure is session teardown, without drawing or calling release on the unavailable image.

## A resize is another ownership boundary

CODE.replace[d] The player creates both new projection targets before exchanging them with the old pair. A rejected request is remembered. If no previous pair exists and the device remains valid, a smaller 65% request can be tried subject to the dimension check. Repeated rejected requests are treated differently from a new request.

LIMIT.completion[a,c] Release and frame submission refer to composition eligibility. They do not count a new world or certify scan-out. Destruction has separate requirements concerning outstanding graphics commands. Inspect graphics completion and reference lifetime when a transition occurs under load.

CHECK.cancellation[a,c,d] Inject failure separately on first and second eye creation, enumeration, view creation, acquire, timeout, ordinary wait failure and release. Count images obtained, images writable, views retained, release attempts and destroyed handles per chain. Require no partial replacement and no write after handoff. Verify any previously displayed projection remains usable only while its resources and session survive.

# OXR-11 | Layers, app compositing and the last visible picture
> base | XrCompositionLayerProjection XrCompositionLayerQuad environment blend alpha visibility reprojection | OXR-06 OXR-09 OXR-10 XR-06 DEP-01

@a W xr.frame
@b W xr.views
@c P src/Session.cpp 1783-1794,1946-1967,1972-2015,2073-2076
@d P src/Session.cpp 642-648
@e W ms.srgb

## What a layer tells the runtime

SPEC.layer[a,b] A projection layer provides the views belonging to the active configuration. Each view describes an image region and its pose and FOV. A quad instead describes a surface at a pose with dimensions and eye visibility. Composition order matters. Later layers may cover earlier layers despite their geometric distances. Distinguish this painter order from depth testing inside a rendered view.

CODE.path[c] The projected or staged branch gives the runtime one projection layer containing two views in LOCAL. The alternate quad branch has its own conditions, including eligibility for two eye-specific quads. It can reuse previously released color until a redraw condition changes. A two-view projection therefore does not imply two OpenXR layers.

CODE.opening[c,d] The baseline end information selects an opaque environment. The runtime's enumerated blend modes determine availability of environment alpha blending. The projection path selects source-alpha composition and the alpha-blend environment when both eyes report the opening. A sky mask, HUD coverage, virtual pane opacity and an opening onto the real room are distinct alpha contracts.

## Do not count the wrong endpoint

INFER.reuse[a,c] A change in a layer pose or in the compositor's handling of the image can move a surface while its source pixels remain identical. At another boundary a new eye composition can reuse a finished world pair. A counter of image releases can therefore disagree in either direction with a user's observation of smooth motion.

LIMIT.proof[a,c,e] Rendering a shader correctly into an eye view settles an application-stage question. The runtime can still composite other layers or system overlays, handle color or transform the image for the device. Without an independent post-composition measurement neither a clean texture nor a desktop mirror settles what the user saw.

CHECK.split[a,b,c] When a player reports a sudden flat interval, record layer count and type, stereo view count, world sequence, source image identity, per-eye region, blend mode, session visibility and transition reason. Compare a deliberately flat stage drawn inside a projection with a fallback quad and with an external dashboard. All can look flat while requiring mutually exclusive remedies.

# OXR-12 | Lens masks, field coverage and the wrong kind of culling
> base | XR_KHR_visibility_mask lens bands visible mesh hidden mesh outline LensBands coverage occlusion | NAT-07 OXR-04 OXR-09 XR-06

@a W xr.mask
@b P src/XrVisibility.h 32-73,78-117
@c P src/Session.cpp 296-300,619-629,1615-1621
@d P CMakeLists.txt 173-186

## What the runtime can tell an application

SPEC.optics[a] The visibility extension describes potentially visible or hidden areas of an individual view and a boundary loop form. A change event identifies a session, configuration and view. This information concerns visibility through the viewing system. It says nothing about which trees, materials or NPCs the game should submit.

CODE.lookup[b,c,d] With the extension and command available, the player can fetch a mask for a stereo view. A first query obtains counts. It rejects empty required inputs and oversized counts, allocates storage and verifies that the repeated call supplies the expected counts. The implementation allows a point-order outline without explicit indices.

CODE.limits[b] Above 8,192 vertices or above 16,383 outline indices or 49,152 other indices the result is classified as too large. The outline conversion uses degenerate edge triangles to construct spans. The implementation checks the visible form first. Availability of additional forms depends on the effective switch.

CODE.refresh[b,c] A matching runtime change invalidates the affected cached eye. A change in FOV reprojects bands from stored geometry. A changed form switch triggers a new lookup. A null result is a legitimate outcome. The session can also apply a separate quality policy to a per-eye region. Keep these two decisions in different fields.

## Establish actual benefit before narrowing the work

MATH.upper[b] If a full-screen operation spends 3.0 ms entirely in work proportional to covered area and 12% of its pixels can be skipped, a linear model predicts at most 0.36 ms saved before mask overhead. This is a bound in that model. It is not a measured benefit for another pass or GPU.

LIMIT.culling[a,b] A mask can skip work that cannot reach an eye through the optics. It cannot expand the desktop camera cone or recover missing material input. A very small bound in the GPU cost model can close a performance question without arguing that the mask has zero value.

CHECK.edge[a,b,c] Supply visible mesh, hidden mesh only, outline only, empty mesh, changed FOV, changed view index, malformed indices and a nearly full cover. Use moving thin high-contrast targets close to the optical rim. Check both eyes for gaps and report pixels actually saved in each expensive pass.

# OXR-13 | Hand joints, controller poses and keyboard placement
> base | XR_EXT_hand_tracking hand data source desk pose XR_VALVE_frame_controller_interaction action set | OXR-02 OXR-05 OXR-08 XR-01

@a W xr.actions
@b W xr.hands
@c W xr.handsrc
@d W valve.input
@e P src/KeyboardSearch.h 28-55,62-90,136-162
@f P src/Session.cpp 584-610,631-637

## Two different descriptions of a hand

SPEC.actions[a,d] An action represents application intent. Bindings suggest how physical controls should supply it. Profiles, remapping, focus and an active action source all affect availability. A grip pose can refer to a tracked controller resting on a table. It gives no independent observation of where the user's fingers are.

SPEC.joints[b,c] The hand tracking extension describes joint locations. The data source extension distinguishes sources for the joint data. A joint inferred from controls and a camera-observed hand have different evidential value for locating a physical keyboard. Honor the returned state instead of naming a source based on the controller brand.

CODE.joint[e,f] The application separately checks the system's hand capability and resolves create, destroy and locate functions. It can request a specific source when supported. Instance fallback can remove both feature requests. A time conversion can be used when available. Keep the time used for a placement sample distinct from the time used to project it at the next display.

## What the alternate controller path means

CODE.action[e,f] The controller route uses a desk action set, a pose input for left and right subactions and suggested grip bindings for several profiles. A Frame profile is conditional. It needs at least one accepted binding suggestion and a successfully attached action set. Suggestion success alone gives no evidence of a currently active pose.

INFER.scope[a,b,d,e] Sensing a keyboard location, selecting a region for alpha, the runtime actually showing passthrough and moving a physical keyboard image are four separate capabilities. A pose supplied by an input extension never promises the last capability. Keep that distinction in player-facing instructions.

CHECK.cases[e,f] Cover controllers present but resting away from the desk, valid hands without a data source extension, one absent hand, permission loss, session visibility without focus, recenter during calibration and hand data reappearing after a controller-only interval. Preserve whether a location came from a real joint, a controller, a saved pose or a manual fallback.

# OXR-14 | Gaze input, foveated rendering and transport
> base | Steam Frame XR_EXT_eye_gaze_interaction foveation tracker variable rate shading stream consent | OXR-02 OXR-08 OXR-12 ENV-07 XR-01

@a W valve.input
@b W valve.custom
@c W valve.product
@d W xr.gaze
@e P src/Session.cpp 567-610,762-779
@f W xr.actions

## A prior question with three different answers

SPEC.vendor[a,b,c] Valve documents the standard eye-gaze interaction path and discusses foveated rendering extensions in its Steam Frame developer material. The hardware description also mentions eye tracking for the stream. These establish vendor capabilities and development routes. They do not establish a specific Windows application instance's extension list, graphics-binding compatibility or granted access.

SPEC.gaze[d,f] The gaze extension uses a system support property and a pose exposed through the action system, with optional sample time information. Runtime access and tracking state matter. The specification discusses privacy and permission. Require explicit user agreement for use. A technical reference does not need anyone's eye traces.

CODE.current[e] The examined player builds its instance request from D3D11 and specific optional visibility, clock, hand and controller extensions. This request contains no eye-gaze extension. The sampled head location is obtained from VIEW in LOCAL. Head direction and individual gaze are distinct quantities.

## Trace the actual cost owner

INFER.transport[a,b,c,e] A transport can spend more bits near a fixation after a full eye image has already been shaded. That can improve delivered detail or network efficiency while leaving the game's submission, geometry replay and per-pixel light work intact. Conversely, an application that shades a subset differently may affect image quality before the encoder receives it.

LIMIT.gain[b,d,e] Permission to get a ray would still leave the costs of predicting fixation at display time, fallbacks when tracking drops, handling two asymmetric views and proving that the costly shaders actually execute less often. An API that is documented on one stack or binding can be absent on another. No production performance gain is established here.

CHECK.prior[a,b,d,e] Close the general availability question at the documentation boundary. Reopen only for a named runtime, system and application path. Measure the active extension set, opt-in state, success flags and aggregate validity without retaining biometrics. Establish the proportion of GPU time addressable by spatial shading. If that proportion cannot account for the target, stop before implementing a gaze experiment.

# OXR-15 | Aim poses, game focus and first contact after reconnect
> mixed | OpenXR Steam Frame Oculus Touch trigger keyboard actions controller profile aim select | OXR-13 OXR-05 IO-14 CTL-23 USER-18 ENV-10
@a W xr.actions
@b W valve.frame
@c G31 src/ControllerActions.h 38-63,65-128,129-159,161-193
@d G31 src/Session.cpp 628-660,1624-1636,1892-1918,2169-2182
@e G31 src/TrackedHands.h 16-58
@f G31 src/KeyboardSearch.h 134-165
@g G31 tests/ControllerTests.cpp 12-123
@h E PAD30
@i E PAD31
@j G31 src/VrMenu.cpp 746-769

## Different inputs on the same device

SPEC.attachment[a] OpenXR applications declare actions and attach the session's sets together. Attachment is a once-per-session operation. Focus determines whether the runtime can report active input. XR_SESSION_NOT_FOCUSED is a qualified result that requires inactive input. Check for XR_SUCCESS before using a synchronized action sample.

SPEC.frame[b] Valve documents an optional interaction profile for Steam Frame controllers and a path that presents these controllers through Oculus Touch emulation. Device marketing names cannot tell a consumer which interaction profile the runtime accepted. A suggested binding still needs active input on the intended hand.

CODE.discovery[c,d,f] Discover the Frame controller extension before requesting it. Prepare a single desk action set for keyboard calibration and targeting. Both hands are subaction paths. The pose for keyboard placement is grip. A separate aim pose controls the pointer and a Boolean select action supplies the button. Never infer aim from a wrist or grip.

CODE.profile[c] Suggest simple controller select, Index and Vive trigger click, Touch and Microsoft motion trigger value, plus the optional Valve Frame trigger value. On profile rejection remove the trigger suggestion before dropping the aim suggestion. A useful aim with an inactive trigger still permits pointing. Grip fallback preserves two-controller keyboard positioning.

## Runtime acceptance is only the start

CODE.order[c,d,e] The G31 candidate prepares these bindings before session begin when its pointers are enabled. Pose sampling waits for focus and skips keyboard placement. The first sync result for a display time is reused by subsequent reads at that same time. Both tracked and valid position and orientation bits are required for an active aim.

CODE.safety[c,e,j] Drop a nonfinite origin or nonunit quaternion and gate clicks on active select. Preserve independent availability on either side. A missed submission cancels the pending selection. The Mouse tab gives active-hand feedback and an aim-only warning. A lack of active action state does not identify a specific broken binding.

RECORD.binding[h] In the observed G30 launch SteamVR loaded a Frame binding with grip, aim and select for both hands. This establishes a runtime path through the first stage of controller support. The observation contains neither controller tracking samples nor a user's verdict on trigger placement.

CHECK.reconnect[g,i] Reproduce first with an inactive hand, an unsupported profile, a runtime rejecting triggers and a focus change between two samples. Hand tracking must fail closed without removing the mouse. For live acceptance use an idle mouse, a deliberate aim, a primary click and a keyboard placement request. Do not transfer a trigger depressed before reconnection into a fresh click.
