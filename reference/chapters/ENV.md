# ENV-01 | Which GPU is working and why its speed can change
> mixed | adapter LUID clocks MHz watts junction temperature throttle frequency queue priority | ENV-02 ENV-03 ENV-15 OS-02 OS-04 OS-06 OXR-03
@a W xr.d3d
@b W ms.adapter
@c W env.amd
@d W env.nvidia
@e W ms.clock
@f P src/Session.cpp 658-690,1568-1586
@g P src/WorldThread.h 333-352
@h P src/StereoGpuTime.h 121-150,156-180
@i P docs/Release5013.md 13

## Establish the device before reading a graph

SPEC.identity[a,b] A machine can have several graphics devices. The OpenXR D3D11 requirements identify one by Windows locally unique identifier and specify a minimum feature level. The DXGI adapter description supplies an identifier for comparison. A model name cannot distinguish two adapters of the same type.

CODE.gate[f,g] Session initialization rejects an XR requirement different from the game adapter as WrongGpu. It enumerates DXGI adapters to the matching identifier, creates a private device and checks the returned feature level. The separate world device requests 11.1 or 11.0. A laptop test with different adapters can end here before any comparison of speed.

CODE.priority[f,g] The display path requests GPU thread priority five during setup and seven when the separate world route starts. The normal world device requests two. The calls check interface and setter success before querying the applied value. These are scheduling requests. No requested core frequency or board power follows from these numbers.

## Record evidence at the time scale it can resolve

SPEC.sensors[c] AMD describes polling periods from .25 to five seconds in the documented Radeon software. Available metrics include utilization, GPU and memory clock in MHz, total board power in watts, and current and junction temperatures in degrees Celsius. Keep the sensor names. A junction reading and the general GPU reading need separate columns.

SPEC.events[d] On supported NVIDIA devices the management interface distinguishes clock reductions attributed to power scaling and to thermal limits. It also describes idle behavior. A low reading during a quiet menu alone is ambiguous. Unsupported event fields give no evidence either way.

MATH.interval[c] At ninety display intervals per second even .25 second spans 22.5 intervals on average. A single sensor observation cannot locate a twelve millisecond hitch. Compare like segments over many observations and retain individual render intervals for the separate question of missed deadlines.

CODE.timer[e,h] StereoGpuTime divides timestamp difference by the reported counter frequency and multiplies by 1000 for milliseconds. It distinguishes pending queries, a disjoint interval, zero frequency, stale generation and non-increasing ticks. This frequency converts timestamp units. It is unsuitable as a shader clock sensor.

MEASURE.caution[i] In two heavier historical runs reusing a world, lighting medians were 5.49 and 5.33 ms per pair against geometry at 1.34 and 2.68 ms. Work and clock speeds varied and scheduling gaps were included. These are phase observations with uncontrolled conditions.

CHECK.drift[c,d,h,i] Compare early and late matched windows on the identified adapter at fixed actual eye sizes, draw counts and head motion. Record power source, warmup, clocks, temperatures and active limit reasons where available. A slower phase accompanying sustained limiting deserves a matched repeat. Stable phase time with longer submission waits instead calls for examining competing work and scheduling.

# ENV-02 | Why spare graphics memory may still gate scenery
> mixed | VRAM DXGI local budget usage reservation residency eviction texture blocks hysteresis | ENV-01 ENV-03 OS-09 HIST-10 LIT-11 USER-14 BUS-01
@a W ms.gpuinfo
@b W ms.mem
@c W env.local
@d P src/SessionResources.h 13-53
@e P src/SceneryBudget.h 10-41,46-63
@f P src/TransferBudget.h 10-19
@g P src/Addon.cpp 841-857
@h P tests/SharedBlocks.h 572-612
@i P docs/SceneryTiming.md 60-65

## Separate capacity, budget and retained work

SPEC.segment[a,b,c] QueryVideoMemoryInfo reports the calling process on an adapter node and segment group. Local names the fastest memory available to that GPU. Nonlocal may be slower. The operating system provides a target budget and current usage in bytes. The reservation is a hint about minimum working set. Crossing the budget can bring paging and stutter.

CODE.sample[d,g] During capture, the add-on samples when it lacks a prior time or after at least ten seconds. It checks device removal before querying node zero of the local group through IDXGIAdapter3. A missing interface, reported failure or zero budget leaves unavailable values. Individual numbers are shifted right twenty bits before being compared or printed.

MATH.precision[d] With exact usage 6000.9 MiB and budget 9000.1 MiB the integer report shows 6000 against 9000. Its apparent 3000 MiB margin exceeds the actual 2999.2. Separate truncation can also understate a margin. A brief excursion between reads can vanish entirely.

CODE.minimum[d,e,f,g] The relevant margin is the minimum of local budget minus usage, system commit limit minus committed memory, and available physical memory. Missing or inconsistent inputs turn off the extra transfer allowance and yield base scenery supply. The resource line prints commit and local figures but omits the available physical value used by both decisions.

## Predict changes before blaming the driver

MATH.tiers[e,g] From 512 MiB supply, the promotion thresholds are 3072 MiB free for 768 and 3584 for 1024. Once there, staying at those levels requires 2560 and 3072 respectively. At 3000 free a formerly high supply can hold medium, while a former base stays at base. The requested setting can still cap the effective limit below supply.

CODE.transfer[f,g,h] A different decision enlarges the retained block pool from 160 to 288 MiB starting at 5120 MiB free and keeps it down to 4096. The pool reads that decision at begin. Non-field free tiles can remain for twelve serials instead of four. Trimming retained references cannot certify an immediate decline in process residency.

LIMIT.quality[e,g,i] Geometry admission can also fail on slot or record count. Lighting reuse needs at least medium supply here and has a separate image cost and ceiling. Merely increasing the requested scenery limit cannot recover a missing draw or guarantee that old lighting will qualify.

CHECK.compare[d,e,f,g] Preserve consecutive observations with the previous supply state, physical availability and actual dimensions. Reconstruct transitions in order. If supply never drops but slot refusals grow, investigate retention cardinality. If local usage stays steady while commit headroom contracts, the shared minimum predicts a downgrade even on a large graphics card.

# ENV-03 | CPU scheduling, shader preparation and system RAM
> mixed | CPU core SMT hardware concurrency priority thread memory working set commit pages RAM | ENV-01 ENV-02 ENV-13 NAT-02 OS-03 OS-04 EYE-05
@a W env.cpu
@b W env.thread
@c W env.ram
@d W env.proc
@e W anet.dx
@f P src/ShaderLink.cpp 456-509
@g P src/Session.cpp 1532-1542
@h P src/WorldThread.h 260-273
@i P src/SessionResources.h 13-35,50-54
@j P docs/Quality51.md 127

## Which work can use another core

SPEC.topology[a,b,e] ArenaNet described parallel job threads converting queued renderer data for BGFX. Windows CPU sets can identify logical processors sharing a core and distinguish efficiency classes on heterogeneous systems. A thread's base priority depends on both the thread setting and the process priority class. Logical processor count alone cannot tell how much independent work can proceed at once.

CODE.requests[g,h] The session thread requests THREAD_PRIORITY_HIGHEST and the world thread requests THREAD_PRIORITY_ABOVE_NORMAL. Neither call checks its return in these blocks. An observed long delay between world completion and display handling cannot be assigned a processor, core class or actual priority from those calls alone.

CODE.prepare[f] MaterialLinkCache first rejects unavailable layouts, duplicates and existing keys. A library hit installs the program immediately. Remaining jobs share an atomic work index. The calling thread also compiles, then joins the helper futures before installing successful bytecode. Unexpected exceptions can leave preparation to a later request.

MATH.width[f] For nonempty jobs the preparation width is the smaller of job count and integer hardware concurrency divided by three, clamped to one through four before the smaller choice. Eight reported threads and six jobs allow two compilers. Zero reported threads still allows one. At twelve or more threads no additional helper beyond three is started, and asynchronous launch can fail earlier.

MEASURE.cold[j] A historical isolated comparison across 320 variants measured 11.55 ms for the bank against 6162 ms compiling on demand. The set represented distinct signatures and uses. Those totals describe preparing that set. A given map can touch only a fraction or introduce a new interface outside it.

## Which memory reading describes the symptom

SPEC.pages[c,d] Process private commitment measures the process's private charge and working set measures its current resident set. At system level, committed pages consume a commitment allowance before their first physical access. Available physical pages include standby memory that can be immediately reused. The system commit limit itself can change.

CODE.units[i] SessionResources converts process bytes directly to MiB and multiplies system page counts by the reported page size before conversion. Failed queries leave sentinel values. The printed resident and private numbers are process-wide. They include other components loaded into the game.

CHECK.partition[a,f,i,j] Compare first entrance to a route with a second traversal at equal source size and similar character load. Count new signatures and measure each preparation interval alongside per-thread activity. If preparation disappears but the same delay persists, that miss is insufficient to explain it. Compare physical availability and commitment separately before calling the next delay a memory shortage.

OPEN.attribution[a,b,g,h] A single aggregate CPU percentage can hide one busy thread or a worker blocked on another component. An attribution to a particular hardware class needs per-thread running and waiting intervals, matched work and a time-aligned GPU completion record. The priority requests establish none of those facts.

# ENV-04 | Monitor size, refresh and mixed desktop scaling
> mixed | monitor DPI resolution refresh vsync window client aspect scaling negative origin | ENV-05 ENV-06 ENV-08 ENV-11 OS-10 HUD-06 CTL-10
@a W ms.present
@b W env.dpi
@c P src/ClientAspect.h 8-42
@d P src/AspectWindow.h 77-117,119-146,225-238,296-321
@e P src/host/Host.cpp 348-359
@f P docs/DisplayCompatibility.md 7-10,63-80,82-94
@g P src/Session.cpp 638-656

## Identify the desktop clock and coordinate space

SPEC.sync[a] Present accepts a synchronization interval tied to vertical blanks. Behavior at interval zero depends on the presentation model. If an update spans outputs, synchronization follows the output containing the largest portion of the window client area. A window crossing displays can change that relationship while the headset remains the same.

MATH.period[a,g] At fixed refresh, a single desktop blank period lasts about 16.67 ms at 60 Hz or 6.94 ms at 144 Hz. These are examples of desktop intervals. The XR view configuration supplies separate image dimensions. One desktop presentation gives no count of new views reaching the headset.

SPEC.scale[b] GetDpiForWindow returns 96 for a DPI-unaware window, system DPI for a system-aware one and the current monitor's DPI for a per-monitor-aware one. Record that awareness and the queried value before interpreting a move from 100 to 150 percent scaling. The monitor's physical diagonal alone cannot predict a client rectangle.

CODE.layout[c,d,e] The aspect installer uses the containing or nearest monitor, saves the prior rectangle and style, and takes window DPI with a floor of 96. A requested box below 800 by 600 fails here. The standalone host selects its font using current width, height and window DPI. Font size and game camera coverage have separate inputs.

## A resize completes in stages

MATH.box[c,d] On a 2560 by 1440 monitor the square choice computes height min(2558,1440) and adds two columns, giving 1442 by 1440. Its centered horizontal offset is 559. A monitor with left edge −2560 therefore places the client origin at −2001. Treating that screen coordinate as client space would displace every pointer test.

CODE.ack[d] External display and DPI messages can mark the monitor changed. Update defers action while unfocused or minimized. With an applied selection, expected pixels, supplied dimensions and actual client size must agree before the presented flag is set. A changed outer rectangle alone leaves the result unresolved.

MEASURE.scope[f] One 1440p stationary run reported approximate horizontal source coverage of 102 degrees at widescreen, 86 at four to three and 70 near square, with vertical coverage near 70. A live resize initially lost fresh scenes despite matching game dimensions. The regression sequence later recovered in a simulator with tiny fixed eyes. Physical multi-monitor operation is a separate observation.

CHECK.move[a,b,d,f] For a mixed-refresh move, compare actual client origin, back buffer, complete world and depth dimensions, next accepted scene and pointer alignment. A correctly resized interface over stale scenery calls for checking source calibration. A new desktop pacing pattern with unchanged geometry calls for the presenting output and its synchronization interval.

# ENV-05 | Lens geometry, panel pixels and the requested eyes
> mixed | Steam Frame optics IPD FOV panel eye resolution limit density runtime asymmetric | ENV-04 ENV-06 ENV-07 OXR-04 OXR-09 EYE-02 EYE-08 USER-06
@a W valve.product
@b W xr.views
@c P src/Session.cpp 108-127,638-656,712-745,862-873
@d P src/EyeResolution.h 9-12,24-54
@e P src/WorldStereo.h 10-43
@f P docs/Release5014.md 5-16
@g P src/WorldThread.h 808-825,847-857
@h P src/WorldBudget.h 94-123

## Five different causes of a soft or cropped edge

SPEC.optics[a] Valve describes pancake optics, a 2160 by 2160 LCD per eye and a target interpupillary range of 60 to 70 mm for Steam Frame. Those specifications describe one physical device. They do not supply the view rectangles or exact angular bounds delivered to a Windows program.

SPEC.rect[b] An OpenXR view configuration distinguishes a recommended width and height from the maximum supported image rectangle. Each describes the view's use of a swapchain. A stereo application should retain the values per view. Treat an asymmetric recommendation as evidence to investigate before assuming either side can stand in for the other.

CODE.targets[c,d] The player requires two views and intersects their individual maxima with system limits. Scaling works on each recommendation independently. Custom square sizing takes the minimum across both eyes and both axes plus the 8192 cap and request. Allocation failure can preserve a previous pair or allow a smaller initial attempt. Read the submitted dimensions.

MEASURE.example[f] An older physical session reported 3036 square for both world and display per eye at the recommendation across 53 windows. This is an observed recommendation in one session. It cannot define the recommendation on another runtime, or prove that the wearer saw 3036 resolved samples across a lens.

MATH.area[c,d,f,g,h] Applied to that example, 60 percent gives floor(3036 × .60) = 1821 pixels per side before any additional caps. Two eyes total 6632082 pixels versus 18434592 at full size. The world worker may separately choose a smaller internal rectangle subject to its own floor.

## Keep direction, disparity and sampling distinct

CODE.view[c,e] The anchor converts four independent signed field angles with tangent. The positions are transformed into the scaled room. WorldStereo can increase separation around a fixed midpoint for the geometry view while retaining the original half distance for the hand. A software stereo percentage cannot reposition the physical lenses.

INFER.coverage[c,d,g,h] A larger rectangle at fixed tangents packs more samples into the same nominal span. It cannot expose a building absent from capture. A changed runtime field can expose different content at constant resolution. A smaller internal world under an unchanged output can reduce world detail while leaving other layers sharp.

CHECK.edge[c,d,e,g] Compare a center glyph, a thin off-axis branch and a nearby depth edge through each eye. Record runtime rectangles, submitted and actual world sizes, field angles and pose. A common angular cutoff points toward coverage. A world-only resolution change with stable text points toward internal sampling. If submitted imagery stays sharp and only the worn image changes, examine optics and delivery separately.

# ENV-06 | Refresh modes and the time available for a new pair
> mixed | Hz refresh period display pacing shouldRender prediction deadline headset dynamic | ENV-04 ENV-05 ENV-07 OXR-06 OXR-07 EYE-08 TIME-01 USER-11
@a W xr.frame
@b W valve.product
@c P src/Session.cpp 568-608,1717-1738,1783-1796,2073
@d P src/Session.cpp 842-852,864-873,2154-2156,2181-2189
@e P src/Session.cpp 2201-2212,2258-2264
@f P src/WorldThread.h 669-680,808-815
@g P src/WorldBudget.h 94-123,128-151,163-185
@h P src/DynamicLevels.h 26-42,69-75
@i P docs/Release5014.md 5-16

## A refresh setting and a frame prediction answer different questions

SPEC.panel[b] Valve lists a 72 to 144 Hz range for Steam Frame and flags 144 Hz as experimental. This describes a product capability. It cannot tell which mode a session selected, whether the host can sustain that pace or which periods the runtime will predict.

SPEC.predict[a] The runtime supplies a predicted midpoint and a period for application-generated frames. The latter may differ from the hardware refresh cycle. With shouldRender false, a useful response is to skip heavy layer work while completing the frame protocol. A run of such intervals needs separate treatment from a run of visibly repeated content.

CODE.session[c,d] The shown extension list has no refresh-rate control request. Session uses the frame prediction, begins and ends the XR frame and gates rendering on shouldRender and shutdown. The pause branch clears display readiness. With a head worker, the world request gets the predicted period in milliseconds clamped between four and fifty.

CODE.report[e] In the layer-reporting branch, a period strictly between one and one hundred milliseconds enters displayMs as the smaller of that value and the existing positive value. A run alternating 11.11 and 22.22 can therefore leave 11.11 recorded. Keep the individual intervals if the question concerns pacing variation.

## Work an example for both render paths

MATH.budget[d,f,g,h] Suppose Medium effective share is .62 and ninety predictions per second give 11.11 ms each. With eligible samples and no earlier faster observation, direct adaptation gets roughly 6.89 ms. The separate worker passes min(22,1.5 × 11.11) to the controller for about 10.33 ms. Neither figure is an enforced completion deadline.

CODE.history[d,f,g] The controller retains the smaller accepted period in its current configuration. It also checks size revision and timing validity. A changed refresh mode during an active run can therefore have a different effect from starting at the slower mode. Sample acceptance and period history should accompany the effective world size.

MEASURE.distinct[i] One historical 266.12-second session averaged 24.80 stereo pair intervals per second, 16.75 observed character changes and 8.03 full scenes per second. These are separate update streams. None is a panel counter.

CHECK.step[a,d,e,g] For a comparison across modes report hardware setting, predicted period distribution, submitted layers, distinct pair and scene identities, source age and actual world sizes. At a lower application cadence with the same panel setting, check the runtime prediction before attributing the change to GPU overload. Exclude paused frames from visible repeat rates and count them separately.

# ENV-07 | From the submitted pair to a streamed headset
> mixed | Steam Frame streaming network 6GHz Wireless Adapter Multi-Link encode decode bitrate jitter Wi-Fi | ENV-05 ENV-06 ENV-10 OXR-11 OXR-14 EYE-11 LAB-01
@a W valve.guide
@b W env.wireless
@c W env.stream
@d W valve.product
@e W xr.frame
@f P src/Session.cpp 568-596,1952-1965,2073-2078,2086-2112
@g P docs/SceneryTiming.md 69-80
@h P docs/RenderingReview.md 156-169

## Where the player measurements end

CODE.submit[f] A projected stereo layer carries two views into xrEndFrame. The later CPU timestamp supplies submission duration and, for a displayed threaded world, an age measured from the pair's capture time. Neither value includes a headset acknowledgement in this calculation. A regular sequence of calls can coexist with irregular delivered images.

SPEC.link[a,b] Valve describes a dedicated 6 GHz adapter path and use of a local network alongside it. For VR streaming from a host PC, Multi-Link can balance traffic over more than one connection. The guide recommends visibility between headset and adapter and wired host networking where possible. Pairing alone cannot identify which connection carried an interval.

SPEC.codec[c] Valve's general Remote Play guidance distinguishes host encoding from client decoding and describes a performance overlay for inspecting active codecs on its documented clients. That is a useful division of responsibilities. It does not establish a particular codec, hotkey, diagnostics interface or fallback for a given VR session.

LIMIT.gaze[d,f] The headset description includes inward cameras for eye tracking and foveated streaming. The player extension request here contains no eye-gaze interaction extension. A change in streamed detail near fixation cannot be used to infer reduced work in the application's lighting pass.

## Test delivery separately from drawing

MATH.payload[b,e,f] For illustration, two 2160-square four-byte buffers at ninety pairs per second contain 3359232000 bytes per second before coding. At a hypothetical constant 100 megabits per second, the mean coded allowance across both eyes would be about 139 kilobytes per interval, prior to overhead. These are different representations. Neither number estimates the observed radio throughput.

INFER.delay[b,c,e] Encode, queue, transmission, decode and final presentation can all affect visible timing. Throughput and latency have separate tests. A queue can maintain the required average rate while delivering older frames. A short burst can exceed one period despite an acceptable long-run mean. Summing unrelated percentile timings across unsynchronized clocks cannot reconstruct one frame's travel.

LIMIT.rig[g,h] A simulator accepting about ninety pairs per second included repeated pictures. The recorded river comparison ended even earlier, before final water shading. Neither check contains this wireless path. An optically visible streak during a lean can originate before encoding or after submission.

CHECK.locate[b,c,e,f] Compare the same motion segment at the last authorized pre-submit observation, runtime and headset where observations exist. Preserve actual adapter status, host link, active stream settings and decode or loss counters if exposed. A blemish already present in one eye upstream belongs there first. If submission stays regular and only delivered timing degrades, pursue transport evidence before changing scene capture.

OPEN.boundary[a,b,c] A local stream, a wired display and another vendor's wireless runtime need separate evidence. Without per-stage observations the furthest supported conclusion may be a difference downstream of submission. Leave the particular network hop or codec unresolved.

# ENV-08 | Desktop sampling changes the input to each eye
> mixed | GW2 graphics options Render Sampling native subsample supersample depth grid calibration mouse | NAT-08 ENV-04 ENV-05 ENV-13 EYE-03 LIT-04 DEP-04 CTL-10
@a W gw.options
@b W anet.camera
@c P tests/DrawBatch.h 2620-2652
@d P src/Bridge.cpp 336-367
@e P src/PointerDepth.h 116-124,137-163,206-240
@f P src/PointerPatch.h 9-25,62-75
@g P docs/DisplayCompatibility.md 10-26,28-52
@h P tests/CameraAimTests.cpp 445-466

## Separate angular reach from sample density

SPEC.settings[a,b] The GW2 options reference describes rendering below, at or above native resolution. ArenaNet separately describes a field of view slider that changes how much of the world is visible. Record both settings, the client aspect and actual source dimensions. Adjusting sampling at constant framing changes the available measurements along a direction.

CODE.source[c] At the after-opaque observation, DrawBatch needs camera, linear depth, context and an eligible world. The depth texture must have one sample, array element and mip, each axis at most 4096, and R32 float or typeless storage. Exceeding a bound returns before building this calibration. A valid desktop color picture alone cannot rescue that observation.

MATH.limit[c,g] Starting at native 3840 by 2160, a hypothetical uniformly scaled width above 4096 fails this gate. The horizontal factor limit before rounding is about 1.067. Do not infer a particular game's supersampling factor from this calculation. Measure the depth texture itself. Eye output limits are independent.

CODE.pick[d,e,f] Pointer depth starts from client pixel centers expressed as normalized coordinates. The bridge maps onto the actual depth dimensions and selects a tile up to 128 square. The patch reader uses integer coordinates in its own rectangle and a row stride in floats. An out-of-patch sample gets a negative result while far depth can produce zero.

MATH.edge[d,e,f] At client column 100 of 2560, the center fraction is 100.5 divided by 2560. The source column is 100 at native width and 70 at width 1792. Columns 101 and 102 both map to 71 at that smaller width, so neighboring client pixels can share a depth sample. A one-pixel branch can lose its distinct hit.

## Measure the actual return from a cheaper source

MEASURE.trial[g] Six runs in a private instance at fixed 1821-square simulated eyes compared 2560 by 1440 against 1792 by 1008. The smaller source used 49 percent of the pixels. New pairs rose from 49.93 to 52.08 per second and distinct scenes from 47.93 to 51.39. The tested stationary character turned through a repeatable viewing sequence.

LIMIT.overlap[g] Submission to observed completion fell from 11.43 to 9.58 ms but the following wait grew from 2.17 to 3.35. Those intervals include observation and competing work. The smaller source does not scale the full pair cost proportionally or establish equal image quality.

CHECK.target[c,e,g,h] At matched framing compare an isolated floor target and one touching a thin foreground edge. Check HUD contact, chosen source texel, returned depth and actual game target. A missed edge with stable interior hits warrants a sampling investigation. Missing calibration at larger dimensions is a separate failure.

# ENV-09 | The image stays visible while the mouse stops steering
> mixed | Alt+Tab foreground focus XR raw mouse absolute relative hidden cursor input desktop | ENV-04 ENV-10 OXR-05 CTL-01 CTL-03 HUD-08 HUD-11
@a W io.act
@b W io.focus
@c W io.rawmouse
@d W xr.session
@e P src/Session.cpp 1626-1637,1758-1779,1788-1796
@f P src/FocusNotice.cpp 9-23
@g P src/FocusWatch.h 9-48
@h P tests/LabHeadInput.h 458-517
@i P src/DragAxis.h 22-43,2642-2678,2702-2727,2780-2789

## Name the focus that changed

SPEC.windows[a,b] Windows reports the foreground window separately from keyboard focus. The former can briefly be null during activation changes. GetFocus looks at the calling thread's input queue. A null result there cannot establish that another thread has no focused control. Preserve which window or process each observation concerns.

SPEC.session[d] A visible XR session can continue submitting pictures beneath system UI while ineligible for focused action input. FOCUSED means the session is eligible for XR input. Neither state identifies the keyboard recipient on the Windows desktop. An unchanged headset image is weak evidence about who owns a right drag.

CODE.gates[e,f,g] The player treats VISIBLE and FOCUSED as presenting. The separate foreground observer compares process identity, checks minimization and can locate the game under the pointer. FocusWatch reports loss promptly for an identified foreign foreground window. If no foreground exists it waits until the gap exceeds 1000 ms. An unknown game window resets the watcher.

CODE.steer[h] The steering path checks its own focus state, menu capture, blocked world, sample availability and input conditions. A pause can disengage the active path or stop split steering. A mouse-free pause sets the earliest retry eighty milliseconds later. The display watcher's grace interval cannot be used as permission to inject movement.

## Device packets carry their own coordinate convention

SPEC.device[c] RAWMOUSE distinguishes relative motion from absolute coordinates. Absolute motion can span a virtual desktop when that flag is set. Two devices can move a cursor to the same visible place yet supply different data. Comparing only final cursor position loses the distinction needed to reproduce a steering fault.

CODE.relative[i] The horizontal drag helper requires a valid foreground mouse record, focus, hidden cursor and an active button. It checks which buttons remain after the packet. Absolute motion, no vertical change or the final button release bypasses the edit. A qualifying record changes only lLastY in this helper.

CODE.owner[i] The larger handler distinguishes tagged head packets from physical input. An active panel may place an absolute device from current cursor position or move by relative deltas. An owned steering grip consumes button transitions and can zero relative movement. The visible result depends on which path owned the packet before the horizontal filter.

CHECK.switch[e,g,h,i] Compare a real foreign foreground window with a short interval where the foreground is absent. Then compare panel open, panel closed and an XR-visible unfocused interval with the same game foreground. Log button transitions, relative versus absolute flags and pause reason without retaining typed text. A lost drag while head tracking continues should first be localized to the owning input path.

# ENV-10 | Tracking can be valid after active observation stops
> mixed | room tracking reference space IMU controller cameras yaw recenter XR_VIEW_STATE_POSITION_TRACKED_BIT | ENV-06 ENV-09 OXR-08 CTL-02 EYE-02 EYE-11 HIST-06
@a W valve.guide
@b W xr.spaces
@c W xr.frame
@d P src/Session.cpp 91-100,762-778,900-929
@e P src/Session.cpp 1607-1615,1788-1811,1962-1966,2201-2209
@f P src/HeadSample.h 30-54,64-99,100-120
@g P tests/HeadSampleTests.cpp 26-55

## Ask which pose the complaint is about

SPEC.hardware[a] The Steam Frame guide describes cameras and sensors on the headset and controllers combined with inertial motion data. It flags interference and obstructed sensors among tracking checks. Keep controller visibility, head tracking and the tracking environment separate. A missing hand alone cannot establish loss of binocular head pose.

SPEC.flags[b,c] An OpenXR runtime can supply meaningful inferred or last-known positions after active observation is lost. Validity allows use of that component. Tracked describes active tracking. The view flags describe the returned set of views. A separate space location has its own flags. Do not read a missing component to measure how far tracking drifted.

CODE.image[d] Anchor placement asks for valid orientation and position. The threaded eye path needs exactly two views with both validity bits. Missing validity returns LostTracking. A current live pair is another condition. A failed pair test interrupts the HUD, clears the pointer rig and invalidates the head sample even if the runtime provided valid views.

CODE.control[d] Steering publication is stricter. sampleHead needs both tracked view bits and a successful location of VIEW in LOCAL at the requested time with valid and tracked orientation and position. A failed check invalidates the feed. A visible scene with temporarily inactive steering is therefore consistent with a change in tracking confidence.

## Do not bridge a reference-frame change with velocity

CODE.reset[e] A pending reference space change requests recentering and informs the keyboard system. The rendering path invalidates the sample ticket and resets heading and world or material state. It attempts a new anchor at predicted display time. Failed placement clears validity and queues another attempt. A stale game frame and tracking loss have separate waiting conditions.

CODE.rate[f] A usable normalized turn can still have no rate estimate. Consecutive predictions must differ by three through 45 ms, publish stamps by less than sixty milliseconds and both pitches must have magnitude below 1.35 radians. Angular limits also apply. Old tickets cannot republish after invalidation.

CHECK.wrap[f,g] The fixture advances yaw by .03 radians and pitch by −.01 per ten milliseconds across the yaw wrap. It expects rates near three and minus one radians per second, then deliberately invalidates. The first restored sample, a repeated prediction and an implausibly fast change must each lack a rate.

OPEN.environment[a,b,d,e] A physical loss report needs a time-aligned distinction among pose flags, anchor change, missing pair and game camera registration. Compare a stationary head with controller-only loss and a normal head turn under stable tracking. If all tracking flags remain good and the jump follows a new game camera, investigate registration before attributing it to the room.

# ENV-11 | Color can change at the desktop, pane or headset
> mixed | HDR advanced color white level gamma sRGB linear tone mapping clipping BGRA RGBA | ENV-04 ENV-05 IO-21 OS-12 HUD-09 EYE-09 FX-02 CASE-15
@a W env.hdr
@b W io.capguide
@c W ms.srgb
@d P src/Bridge.cpp 70-83,156-183,336-339
@e P src/Session.cpp 703-709,1985-1995
@f P src/panes/WindowCapture.cpp 30-82,428-470,638-642,688-706
@g P src/panes/WindowCapture.cpp 808-812
@h P docs/DisplayCompatibility.md 7-10

## Ask which surface looks wrong

SPEC.white[a] Windows Advanced Color documentation uses 80 nits as nominal SDR reference white. When Windows composes separate SDR and HDR surfaces it can adjust white level. An application mixing both into one surface has its own adjustment responsibility. A value of one in a linear intermediate does not establish the measured brightness on the monitor.

SPEC.capture[b] Windows capture guidance warns of clipping when HDR content is carried through a standard eight-bit path. It describes preserving a four-channel half-float representation through capture and potentially tone mapping for SDR. The desktop HDR setting alone cannot identify the format supplied at every game or window boundary.

CODE.game[d] The bridge recognizes eight-bit RGBA and BGRA typeless, normalized and sRGB variants and selects the ordinary normalized family member. A simple texture has one array element, one mip and one sample. Unsupported world color returns before copying. An unsupported game back buffer at the publishing check raises an error asking for an eight-bit SDR window.

CODE.output[e] The session enumerates headset formats and looks first for RGBA then BGRA eight-bit sRGB. Absence of both raises an error. The older quad drawing branch also marks outputSrgb true. Enabling desktop HDR cannot make this lookup select a wide-range swapchain.

## Isolate conversion, clipping and filtering

SPEC.view[c] Reading via an sRGB shader resource view decodes RGB for linear computation. Writing floating RGB through an sRGB render target encodes it. Label captured numbers by the view used to obtain them. Comparing encoded bytes to linear floats scaled by 255 can manufacture a large apparent error at middle gray.

CODE.pane[f,g] Desktop capture requests a two-buffer BGRA8 normalized pool. A reduced picture can pass through an sRGB scratch texture with generated mip levels. Window icons take a different route. Their CPU path removes encoded premultiplication for nonzero alpha, decodes, weights by alpha and constructs smaller levels from linear averages.

MATH.gray[f,g] Two black and two white opaque samples in an icon level average to about .5 in linear light, which the coding table maps to about 188 of 255. Averaging the four encoded bytes would produce about 128. Neither result describes highlight recovery above the captured range.

CHECK.locate[a,b,d,e,f,h] Use known neutral ramps and saturated red and blue patches in a controlled source. Compare the game attachment, transferred world, separate desktop pane and submitted eye with formats recorded. A red-blue exchange suggests channel handling. Flattened bright steps beginning in a pane warrant checking capture precision. The documented 4K game check used an eight-bit source and leaves HDR swapchains unverified.

# ENV-12 | Windows builds, runtime libraries and optional capture
> mixed | Windows 10 11 x64 build support ordinal DXGI D3D11 exports runtime GraphicsCapture | ENV-04 ENV-11 ENV-14 ENV-15 IO-01 IO-03 IO-20 BOOT-01 PKG-01
@a W io.export
@b W io.runtime
@c W io.caphwnd
@d W io.capsupport
@e P src/host/Proxy.cpp 75-84,123-145,336-345
@f P src/panes/WindowCapture.cpp 651-672,688-706,775-796
@g P docs/DisplayCompatibility.md 1-3,63-74,96-113,121-126
@h P docs/Install.md 8-10

## A platform name leaves several questions unanswered

REPORT.target[g,h] The installation notes target x64 Guild Wars 2 on Windows 10 or 11 with a PC headset runtime. The compatibility report separates live game checks, hidden windows with real graphics buffers, portable tests and static export analysis. Keep operating system build, player revision and runtime version with every compatibility finding.

SPEC.lookup[a,b] GetProcAddress can identify an export by name or ordinal. Treat the library version as part of that lookup. For binaries built with the supported compatible Microsoft toolsets the installed Redistributable still needs to be at least as recent as the newest participating build tools. A Windows build number alone cannot establish this dependency.

MEASURE.ordinal[g] In the report's DXGI images ordinal 18 meant DXGIGetDebugInterface1 on builds 19045 and 22000 but DXGIDisableVBlankVirtualization on 22621, 26100 and 28000. A separate Windows 10 lookup test matched 353 of 353 numbers using those export tables. It did not execute those Windows 11 libraries.

CODE.mapping[e] The proxy reads the installed system module for its active role. byNumber bounds the index, checks the export table, finds the ordinal's name and requires a known name for that role before resolving its own entry. A missing match can reach the E_NOTIMPL stub. The resolution cache also restores the caller's prior last-error value.

## A window feature can fail after the game starts

SPEC.optional[c,d] Microsoft's window capture interop documents a Windows 10 version 1903 minimum for CreateForWindow. GraphicsCaptureSession exposes a separate device support query. A supported operating system family is only the start of the test for capturing a particular window.

CODE.probe[f] The pane worker resolves system entry points and obtains capture factories before asking IsSupported and wrapping the DXGI device. It records a failing step and result. A specific window must still produce a capture item, frame pool and session. Optional requests regarding cursor and border are made only on available interfaces.

MEASURE.coverage[g] The report checked 596 of 596 non-runtime imports directly for three builds and 593 of 596 on 22000 and 22621. The remaining three were installer version queries. The portable kit separately passed 21 checks in one Windows 10 environment with a multilingual path. Static resolution and a portable fixture have different coverage.

OPEN.repeat[g,h] The report leaves Windows 11 game startup with SteamVR open. A meaningful extension follows the same loader through character select, loading, world map, focus transfer and return, recording optional pane behavior separately. A successful DLL lookup cannot clear an untested session transition.

# ENV-13 | What a crowded map or a new skill changes
> mixed | WvW character model quality limit Effect LOD crowded combat instance culling streaming | ENV-03 ENV-08 CASE-01 CASE-06 CASE-18 HIST-12 HIST-16 HUD-04
@a W env.wvw
@b W gw.options
@c P docs/Visibility.md 3-21,25-38
@d P docs/Animation.md 76-86,88-92
@e P tests/LabControl.h 586-611
@f P src/SceneryCadence.h 12-24,39-75,85-105
@g P docs/SceneryTiming.md 67-80

## Establish whether the client supplied a model

SPEC.reporting[a] ArenaNet's historical World vs. World description distinguished a server limit on reporting characters from graphics culling. It described representation by detailed model, lower-resolution fallback or nameplate alone. This is evidence for the distinction between network presence and rendering. It cannot specify a current server threshold or predict the implementation on another map.

SPEC.options[b] The GW2 options reference distinguishes the number of rendered character models from the number allowed high quality. Effect LOD separately limits particle detail. A name visible over an empty space, a generic body and a reduced skill trail require three different source checks. Record those settings alongside location, population and combat state.

MEASURE.selection[c] In an older plaza study the rear gate and road were absent from four forward intervals and present in two side or opposite observations. The families had the same pattern before and after staging. This localized a loss before replay for those observed calls. A different detail level or repacking can change a mesh signature even when the object stays.

LIMIT.actor[d] Repeated presentations can share a pose. The newest grouped timestamp can also change because a different nearby character qualifies. The historical actor report measured submitted pieces, and its continuity mechanism could supply missing pose rows for a retained draw. A label or a rising update counter cannot prove visibility of the intended body.

## The workload can change the scheduling path

CODE.combat[e] Reduced scenery cadence needs a ready source, a visible result, at least eight captures, usable animation, available head sample, game input and no combat indication among other gates. A pending shadow refresh disqualifies readiness. Movement and pending effect frames can mark the observation busy. The same user setting can consequently schedule different work across encounters.

CODE.turn[f] In this path instability clears the settled interval. Current head and world observations must each be at most 75 ms old with speed below .24 radians per second. A qualifying quiet period defaults to 500 ms, with at most six posts before the deferral test refuses. An event change can interrupt the late decision too.

MEASURE.context[g] In a stationary Arborstone simulator trial the two combined settings yielded 36 and 54 distinct poses per second when still. During wide turns the corresponding rates were 33.6 and 33.9. This comparison changed both timing and lighting. It gives no isolated estimate for one switch in crowded combat.

CHECK.match[b,c,d,e,g] Match population, draw volume, scene ages, pose coverage and source settings before comparing maps. For a missing skill, establish a desktop event within a known game interval, then identify which scene or intermediate sample contained it. For a missing character, require the model at source before examining pose retention and eye occlusion.

# ENV-14 | When another loader, overlay or capture tool is present
> mixed | Nexus ReShade ArcDPS proxy dxgi d3d11 loader hook overlay input capture coexistence | ENV-09 ENV-12 IO-01 IO-15 IO-20 BOOT-01 PKG-01
@a W io.rawregister
@b W io.export
@c P docs/Install.md 24-41,52-55,68-71
@d P src/host/Proxy.cpp 38-63,87-113,326-345,370-384
@e P src/host/Host.cpp 166-185,190-221
@f P src/host/Hooks.cpp 64-104
@g P src/host/SystemD3D.h 7-21
@h P src/panes/SystemCapture.h 13-46
@i P tests/CaptureBesideLoaderTests.cpp 14-32

## Files on disk and active components can differ

REPORT.layout[c] The installer instructions distinguish a free DXGI loader name, an occupied one with D3D11 available and both names occupied. The last case requires consent for a renamed predecessor. An older GW2VR loaded from Nexus has a separate duplicate prevention path. A directory listing describes possible participants. It does not show who received a particular presentation.

CODE.forward[b,d] The proxy infers its role from its own stem and looks for the corresponding _gw2vr_next.dll. It avoids selecting itself or another module exposing its host ABI marker. Named forwarding through target can consult that module when outside a nested call. Missing matching exports fall back to the system path. The generic resolver has its own system and ordinal logic.

CODE.other[e] The host checks known older copies for an instance guard. Detection can block loading and set a notice. Its otherLoader probe separately examines up to 1024 modules for relevant names outside the system prefix and treats an enumeration failure conservatively. A successful scan is neither a census of overlays nor a compatibility guarantee.

CODE.changed[f] The hook manager distinguishes a target covered by someone else from one whose own redirect can be disabled. If a previously observed function was changed while GW2VR was absent, a detected jump can lead to a warning and an unsupported result. A menu can therefore coexist with failure of a particular callback path.

## Some collisions happen after startup

SPEC.raw[a] Only one recipient window per raw input device class can be registered in a process. A later registration can displace an earlier one. A successful graphics chain leaves that input issue unresolved. Compare the active registration and actual packet delivery before blaming mouse sensitivity.

CODE.capture[g,h] Private graphics creation resolves D3D11CreateDevice through the system module. For desktop capture a separate helper attempts to bind the system graphics capture library under an activation context naming the system D3D11 dependency. Several setup failures can return a null handle. The private rendering device and optional capture library exercise different loader behavior.

CODE.fixture[i] The capture coexistence fixture loads a stand-in D3D11 library, obtains the system library and tries capture activation. Its control expects a missing-procedure result. The alternate case binds system capture first and requires success. This isolates one dependency collision without identifying any real third-party product as responsible.

CHECK.isolate[c,d,e,f,i] Preserve existing files and loader ownership. In authorized comparisons distinguish loaded paths, host start, individual callback availability, pane startup and input delivery. A failure appearing only when a pane opens merits the activation check. A failure after a second component unloads merits the callback lifecycle check. Avoid assigning a product-wide incompatibility from one path.

# ENV-15 | A portability test that separates capability from speed
> mixed | portability hardware class WARP Intel NVIDIA AMD integrated discrete laptop driver feature level | ENV-01 ENV-02 ENV-05 ENV-07 ENV-12 ENV-13 OS-02 OXR-03 LAB-01
@a W env.levels
@b W env.warp
@c W xr.d3d
@d P src/Session.cpp 638-657,658-682,703-709,1575-1587
@e P tests/GpuStreams.h 139-151,159-181
@f P tests/NativeStereo.h 1468-1487
@g P src/ShadowDepth.cpp 9-15,192-208
@h P docs/Release5013.md 91-104
@i P docs/Engineering.md 38-42
@j P docs/DisplayCompatibility.md 63-74,121-126

## State the population a claim covers

SPEC.class[a,b,c] Direct3D feature levels describe sets of functionality. Their ordering cannot rank the frame rate of two devices. WARP provides software rasterization. It can establish useful correctness controls independently of the runtime's specific graphics adapter and minimum feature level for an actual headset session.

CODE.session[d] Before comparing performance require the correct adapter, two valid stereo recommendations, compatible device creation and an accepted sRGB swapchain format. Starting the optional separate world route adds a level 11.0 minimum and head-view initialization. Its exception handler can disable that route while leaving a session alive. Record the effective path.

CODE.transport[e,f] The stream publisher checks tiled resources tier one or above. Starting also depends on an immediate context, eligible capacity, outstanding tickets and successful shared resource construction. Native stereo checks the newer device interface and constant buffer offsetting separately. A functioning D3D11 game does not certify either optimization.

CODE.light[g] ShadowDepth checks R32 float texture, sampling, comparison sampling, loads and typed unordered access support at feature level 11.0 or above. Creating the combined sun shadow output checks typed unordered access for R16 normalized separately. Failure can return no output. Compare lighting participation when a faster device shows a darker scene.

MEASURE.example[h] In a reflection study the Radeon matched 42 color and depth comparisons. Sixteen occluded checks reported no mirror compute invocations. Software matched 24 comparisons while still reporting compute work on hidden cases. Even on the Radeon the small visible quad cost .025 ms more at the median. Pixel agreement and saved execution are different claims.

## Design a transfer test with a stopping condition

PROPOSE.matrix[a,c,d,e,g,j] Start with separate rows for a known discrete adapter, a second vendor, shared-memory graphics and a hybrid laptop. Record operating system and driver, CPU topology, runtime and binding, display route, memory margins and active feature gates. Keep unsupported combinations as such. A mismatched adapter ends the session test before timing.

CHECK.stages[h,i,j] First run equivalent synthetic scenes through software and the device's own ordinary path, then compare each optimization on that device. Retain failures and skips separately. Inspect depth winners, eye agreement and optional fallback. A color match with higher cost is a performance result. A gain accompanied by lost coverage needs investigation before a speed claim.

CHECK.field[d,h,j] At matched source and actual eye dimensions separate standing, turning, crowd and transition windows. Report fresh pairs, source age and long holds with the active path. Repeat with the target physical headset and transport. A row lacking that final observation supports host-side results only. Stop extending the claim at the first unobserved boundary.
