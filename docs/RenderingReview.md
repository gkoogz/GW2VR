# Rendering review for Material Lab 0.9.48

## Map calibration and camera input · 0.9.48 · 19 December 2026

[Transition tests and camera behavior](MapTravel.md) describes a reproducible input gating fault in competitive worlds and distinguishes it from empty projections on arrival. Calibration now uses the central depth fit without two extra software diagnostic eyes. The final renderer still draws both headset views. Validation uses a software D3D11 adapter and a simulated runtime. The actual Heart of the Mists session used the previous version.

## Earlier delivery of complete scenes · 0.9.47 · 19 December 2026

The [capture timing review](CaptureTiming.md) compares the new producer checks with the previous waiting path in Gendarran Fields. It separates fresh scenes, stereo observations and the overlap of the game camera with the headset view.

## Steering in motion · 0.9.46 · 19 December 2026

The [Gendarran Fields test](StrafeMotion.md) follows the source camera, per-eye scene and character separately. It includes one uninterrupted right hold, two short holds and a strafe without steering. The same comparison covers changes in the game and display frame rates, capture timing and rapid direction reversals.

## Right-drag, alternating strafes and independent head movement · 0.9.45 · 19 December 2026

These are offline comparisons of the previous controller and this one. Both were compiled against the same input replay. The previous input and camera files in 0.9.44 match 0.9.43. The test replaces the OS input boundary and models the game response. It makes no measurement of a real Steam Frame, live PvP, combat abilities, network conditions or GPU frame rate.

The mouse and turned character supply the heading of the desk. The headset supplies the offset from the desk. Admitting a new physical press clears the previous pending turn. The controller keeps a short record of released turn keys to credit a delayed, matching change of character heading. This also prevents the free-look check from mistaking a delayed keyboard turn for headset input that turned the character. A real arrow key has priority.

The camera controller models command delay and smoothing from the movement the game returns. If frame times vary too much for a fixed per-frame response, a longer measurement of accumulated motion estimates gain and lag. Prediction changes the game camera only. It never predicts a character turn or replaces the headset pose. The release build writes one summary per measured hold, without a recording of mouse inputs or world coordinates.

| Offline check | Previous | 0.9.45 |
|---|---:|---:|
| Small corrections that turned in the requested direction | 1,620 / 1,800 | 1,800 / 1,800 |
| Largest measured turn from a 2° or 4° request | 28.8° | 9.6° |
| Character path changed with head movement, steady frame times | 5 / 180 | 0 / 180 |
| Character path changed with head movement, irregular frame times | 104 / 432 | 0 / 432 |
| Irregular runs with a camera interruption after acquisition | 66 / 432 | 0 / 432 |
| Largest desk to character error in irregular runs | 24.0° | <0.01° |
| Scene yaw error, 95th percentile across irregular frames | 28.46° | 14.69° |
| Scene yaw error, 95th percentile at 60 Hz with 40 ms character ticks | 29.82° | 9.82° |
| Scene yaw error, 95th percentile at 30 Hz with 70 ms delay | 67.43° | 30.54° |
| Recorded mouse stroke with simulated head and strafe, 95th percentile | 24.64° | 20.17° |

**Inputs.** The steady trials span game updates at 30, 45, 60, 80 and 120 Hz, an 80 Hz headset, continuous or 40 ms character updates, zero to two extra game frames of key delay, three smoothing strengths and both sustained and repeated grips. Both controllers initiated turns on all 1,170 substantial pans. The 432 irregular trials introduce 12–22 ms updates, 54–64 ms hitches, three camera responses and a release and re-grab. Each trajectory was compared frame by frame with the same mouse and strafe inputs with the head held still. A separate 1.33 s recording contributed 877 relative horizontal counts and coarse clock and scene-age samples. The test divides those counts into individual packets and replays both directions at multiple phases.

**How to interpret the numbers.** Scene yaw error is the absolute angle from the interpolated desk plus head yaw to the orientation of the available scene. The latest scene at or before the simulated capture cutoff is used, so its actual age can exceed the configured delay by a game frame. A controller that leads the head can increase instantaneous camera error even as it reduces displayed scene error. In the 60 Hz continuous-turn example the current camera’s 95th percentile increased from 10.23° to 10.72° while scene error decreased from 18.63° to 6.68°.

**Limits.** The worst single frame in the steady matrix still missed by 47.04°. The worst recorded-stroke frame missed by 42.60°. In the 60 Hz example with 40 ms character ticks the minimum central overlap rose from 77.91% to 99.93%. The same calculation over the full eye at 5 m gave only 31.34% at the fifth percentile. This uses a 15.3 m by 9.2 m seat, a recorded probe lens and the weaker eye. Frustum area cannot demonstrate that GW2 submitted a particular mesh or that the user saw an unbroken scene. Low frame rates, sudden turns, camera collision and missing draws remain concerns.

## Dry land beyond the desktop view · 0.9.44 · 19 December 2026

A horizontal blue strip appeared at the bottom of a simulated eye view. It was already present in the opaque lighting result before the game drew its refractive layer. The ground still had continuous depth. At the middle of the first 1120 × 1000 left eye, rows 829 and 830 correspond to vertical coordinates 0.9991 and 1.0008 in the desktop image. The bank rose from 0.435 to 0.438 m above mean water level across those two rows. The old shader accepted a horizontal surface up to 1.25 m away from sea level when its projected position left the desktop image.

The same pass decision now controls both opaque lighting and the subsequent refractive draw. When the latter supplies the water, the former keeps the material underneath and skips the estimated water colours, including the sky sampling work used only by that estimate. This uses the captured scene inputs and works without a reflection texture. A combined replay can still estimate raised water where the source has a deeper observation. Beyond its lens, the combined fallback now requires a surface within 2.5 cm of mean water level. A dry surface at exactly that height remains ambiguous in the combined fallback.

| Check on the software rasterizer | Previous shader | Current shader |
|---|---:|---:|
| Test material overwritten outside the source lens, eight stereo and height cases | 209,456 of 209,456 | 0 of 209,456 |
| Test material overwritten with 17 captured left-eye poses and matching depth | 3,227,163 of 3,238,377 | 0 of 3,238,377 |

The second test keeps the recorded pose, asymmetric lens, camera, opaque depth and refractive depth. It supplies a red and yellow checker and a blue reference behind it. It counts only projected positions beyond the original view with valid opaque depth unchanged by the refractive pass. This checks which pass can overwrite the material. The compact recording lacks the original material colours. A separate rendered lake test followed a reflected marker through 26 eye views with up to 0.256 pixels of drift. A live headset check is pending.

Three older takes saved the actual material, reference colour, scene depth and eye depth. Replaying them with both shader versions preserved the depth buffers byte for byte. The grove lighting result was identical. In the bridge and river views, 47,691 and 162,179 pixels changed respectively. Most were underneath the water mesh. The river replay removed a second bridge pattern from the image supplied to refraction. These are left-eye opaque results before GW2 shades the water.

The original 17-pose recording also permits a separate check of the input to the water shader. Among 1,724,221 samples projected onto visible water, 44.92% differed from the source by more than 16 levels in any RGB channel using rotation alone. With measured reflection depth the fraction was 5.76%. Both paths were recorded in the same run before the shoreline change. Occlusion and filtering affect this measurement. It does not measure final water appearance or headset frame rate.

## Map changes and interrupted copies · 0.9.43

A write at offset 0x18 during a vertex copy led to review of capture cancellation. The stream now keeps the destination alive while a D3D copy is in progress. When a world callback requests cancellation during that copy, it retires the unfinished packet at a safe boundary. The two early lighting callbacks still use their borrowed data on the producer thread. The transfer tests request cancellation 16 times from a nested call and 16 times concurrently.

A brief loss of the gameplay signal can leave a complete, valid scene arriving from the same game instance. For up to 180 ms the view stays in stereo only while new, complete world frames continue to arrive. Automatic steering waits for the gameplay signal to return. A map, missing camera or depth, and a different instance take precedence. The offline test covers a short gap, a sustained interruption, rapid zone changes and explicit Live Depth selection.

## Lighting at the edge of the game camera · 0.9.42 · 19 December 2026

The headset can see part of a wall outside the desktop image. The renderer estimates lighting there from visible parts of that surface. Near a corner, as many as three quarters of the sample positions at a coarse scale can fall outside the picture. A row of moving objects could cover every remaining measurement at once, briefly returning the wall to its unlit colour.

At coarse scales those unused positions now take measurements halfway between the original positions inside the image. The shader checks depth against each measured point on the surface and retains the original weight for its place in the filter. Weight falls smoothly to zero at the edge of the filter. This uses the same sample budget. It does not reuse old eye images or copy pixels into an unseen area.

`LitStereoTests.exe --gpu-motion` moves foreground posts across a lit wall at four spacings. The eyes can see past the posts and beyond the game camera. The old filter produced 33,300 errors across 384,800 wall samples and a maximum jump of 80 out of 255 on the software renderer. The new filter produced zero errors on WARP and hardware. A separate gradient test catches a seam caused by using the shifted position for the weight. The maximum adjacent change was one colour level.

The eight-view daylight replay follows static points using the two cameras and matching eye depth. A change here means a difference over 16 levels in a colour channel. The images are recorded roughly 0.8 seconds apart. Animation, real lighting changes and subpixel sampling can contribute. These percentages describe the replay and do not measure headset flicker frequency.

| Matching daylight samples | Prior filter | New filter |
|---|---:|---:|
| Beyond both desktop images, 14,104 | 8.58% | 7.40% |
| Within 15 m, 89,813 | 9.28% | 9.10% |
| Changing visibility category, 53,895 | 14.96% | 14.98% |
| All geometry, 420,480 | 4.64% | 4.61% |

The controlled improvement is strongest where observations run out at the lens edge. Changes across occlusions remain unresolved. In four recorded poses the two filters took similar time in isolated GPU measurements, around 0.9 ms per eye for the lighting and coverage draw. A denser search was rejected because it approached 1.75 ms. These numbers exclude capture, mesh rendering and the headset runtime.

The release suite also exercised map changes, a pause in game presentation, reopening the map during calibration, explicit Live Depth selection and returning to stereo. The simulated runtime submitted 705 frames over 867 game posts in the release run. Physical headset verification across actual maps is still needed.

## Reflections at an angle · 0.9.41 · 19 December 2026

The previous reflection pass placed the centre of each depth sample in 3D, then treated its footprint as a patch parallel to the screen. On a sloping bank, adjacent points can have substantially different distances. A sideways head movement could open cracks between those patches. The search for newly visible background could mistake another part of the same bank for a second object behind it.

For a plane, reciprocal distance along the source camera's forward axis varies linearly in screen coordinates. The new pass estimates that slope where three depth measurements agree. It uses a one-sided estimate at a silhouette and falls back to zero slope across abrupt changes. The same estimate controls projected coverage, the intersection with each eye ray and which taps are allowed into the colour filter. For newly exposed areas, the search can now reach the edge of a tilted object and reject samples that still lie on it. The shader uses the existing depth guide and adds no new scene draws, render targets or CPU transfers.

### Motion checks

Run `LitStereoTests.exe --gpu-slopes` on a D3D11 adapter or `LitStereoTests.exe --slopes` on WARP. The test sweeps two asymmetric eyes through 17 poses for eight planes, varying yaw, pitch, roll and translation. A separate CPU ray-plane calculation predicts coverage and the colour of two repeating ramps. The test excludes a two-texel margin at the boundary so ordinary edge filtering does not count as a crack. In the background test, the foreground plane tilts in both directions. Moving the eyes reveals a second surface of known colour.

| Controlled test | 0.9.40 | 0.9.41 |
|---|---:|---:|
| Missing interior samples out of 1,560,549 | 17,940 | 0 |
| Coloured samples beyond the exterior margin | 40,399 | 0 |
| Interior samples over one colour level from the analytic prediction | 852,256 | 0 |
| Incorrect background samples out of 3,614 newly visible | 429 | 0 |

On the two archived GW2 views described below, the same 24-pose replay compared changes greater than 16 levels in any RGB channel. These inputs predate direct mirror-depth recording. Their guide was reconstructed from the saved geometry information. This comparison measures the reflection input before the water material applies its own distortion.

| Recorded view | Rotation only | 0.9.40 | 0.9.41 |
|---|---:|---:|---:|
| Bridge, change between adjacent poses | 6.82% | 0.33% | 0.31% |
| Wide offset, change between adjacent poses | 8.61% | 0.98% | 0.93% |
| Bridge, difference from the original colour | 16.67% | 0.48% | 0.48% |
| Wide offset, difference from the original colour | 62.04% | 3.74% | 3.83% |

The wide-offset absolute comparison became slightly worse. Some tracked points move behind other objects. A second comparison excluded points with a projected foreground sample more than 2.5% nearer in a three-pixel neighbourhood. Among the remaining 352,873 samples, the wide-offset difference from the original colour fell from 0.73% to 0.68%. This visibility estimate is approximate. The far bank still breaks up where the source image and depth guide disagree or fail to show a hidden surface.

An isolated GPU timer at 1320 × 1362 per eye measured 0.191 ms per stereo pair for projection, versus 0.166 ms in the previous measurement. The timer excludes the depth geometry pass, game and headset transport. Headset performance and the appearance of moving waves still need an in-game check.

## Returning to Geometry · 0.9.40 · 19 December 2026

Good Render stops sending world callbacks while the full map covers GW2. A zone change can also invalidate the camera, linear depth, client identity or Nexus gameplay signal in different orders. Previously a new map or instance ended capture and the display treated any absent native pair as permission to reproject depth.

The selected mode, the availability of a scene suitable for capture and the actual submitted image are now separate. A Geometry session can have a valid world ready for capture while still showing a stationary colour-only OpenXR quad. This keeps the importer running as GW2 streams the scene. The first native pair replaces the quad directly. If Present stalls on a loading image, only an already displayed flat image in the current generation can survive the usual one-second expiry. Live Depth and the explicit Screen control keep their own display paths.

During a map pause camera steering and world picking are suspended. Capture disarms the next draw interval. A sealed batch can drain but its sequence cannot be shown or carried into the resumed view. A partial refresh can be retried on a complete interval. A new client, map, shard or instance cannot reuse the previous scene. After both workers release it, calibration starts again on the same game device. The game process must own the new MumbleLink identity. The VR session and game shader registry stay open.

Initial capture and new calibrations need 350 ms of consistent callbacks. A moment from a different instance or a gap of 150 ms restarts the interval. A temporary snapshot can contain valid triangles without enough independent draws for a second frame. Walking capture checks for a reusable calibration before publishing. If scenery is still streaming in, it spaces out new attempts up to 2.8 seconds. GPU or device errors still follow the separate failure handling. Selecting Live Depth or stopping VR cancels the pending return.

### Verification

Run `ctest -C Release -R WorldTransitions --output-on-failure` from a Windows build with tests enabled. The fixture submits textured panels on a hardware D3D11 device, then runs capture, calibration, shared resource import and stereo rendering on the normal worker threads. A simulated runtime checks the submitted OpenXR layers and samples the GPU images. GW2, Nexus events, the panels and headset poses are synthetic. A live game and headset check is still needed.

Scenarios include a 1.15 second interruption of Present, delayed scenery, reopening the map during calibration, normal map animation, the MumbleLink map flag alone, absent depth or camera, a lost gameplay heartbeat, missing callbacks, a zero map ID, a foreign process, rapid zone and instance changes and explicit cancellation. The test verifies that the map is a single stable screen, the old scene is retired, and actual stereo images and steering readiness return. Mouse and keyboard input are outside this fixture.

## Geometry in motion · 0.9.39 · 19 December 2026

This build changes three parts of the renderer. The world stays in Geometry's stereo pipeline when water is drawn, the transparent pass can start in sparse views, and the sky no longer needs to borrow the outline of a nearby tree. Use **Geometry → Solid surfaces** with **Soften view edges** enabled. No camera or graphics setting change is required.

### Water

Turning your head rotates the view and moves the eye relative to GW2's camera. The latter can be many metres in Fixed distance. Sampling the reflection by direction alone treats a nearby wall and an infinitely distant cloud alike.

For supported planar water the renderer now reflects the current opaque geometry across the sea plane on the headset GPU. It clips submerged geometry and excludes retained objects and transparent surfaces. It keeps coverage tests such as leaf cutouts. A depth pass runs once per capture and can run without a transparent layer. Each eye reprojects the reflected points for its own pose and lens. It checks depth around the selected sample, including at silhouettes, before supplying GW2's water shader with the new reflection, eye background and soft depth. Sky stays directional. A narrow gap can use the depths on both sides only when the colours and distances agree. None of the measured depth returns to the CPU in the headset build.

This assumes horizontal water at world height zero, with the game camera more than 15 cm above it. Four archived views gave the closest terrain edge alignment at this height among nine candidate heights. Elevated pools, underwater views and other kinds of mirror remain unverified. The angular path remains available when a guide cannot be built. A single image cannot supply exact colour behind an occluder. Large view offsets can still show breakup around thin trees and the far shore.

#### Motion evidence

The following tests use the hardware D3D11 path. The same synthetic checks also passed on WARP.

| Controlled scene | Result |
|---|---|
| Two markers at 6 m and 18 m, 76 observations | Mean position error fell from 7.236 px to 0.016 px. Worst error fell from 23.412 px to 0.052 px. |
| Turning, leaning and rolling with two asymmetric eyes | 193,059 interior samples across 34 eye views. No holes or copies beyond the edge tolerance. |
| Bank behind a moving foreground object | All 1,807 newly visible samples recovered the expected uniform colour. |
| Patterned wall with missing depth and a real open window | All 13,311 wall samples matched within tolerance. The window remained open. |
| Flat synthetic lake with a reflected marker, separate colour, depth and reflection inputs, no transparent pass | One measured depth pass across 26 eye views. The largest position error after drawing the water mesh was 0.256 px. |

#### Recorded river

The motion replay uses two archived game frames at the river by the bridge in Gendarran Fields. Each followed 24 poses combining translation, yaw, pitch and roll. The maximum additional motion was 4 m sideways, 0.85 m vertically and 1.2 m along the view axis. The off-centre view already started about 14.5 m sideways from the source. The old recordings contain the reflected image after the old angular conversion. The test inverts that conversion and estimates missing reflected depth by projecting the visible reference geometry. This proxy cannot recover hidden faces. The live renderer measures depth by replaying the actual submitted meshes.

We followed the same estimated virtual points through every pose, including the last step back to the first. Their starting rays had to fall within a part of the image whose colour and depth changed during the refractive pass and whose height was within 10 cm of the sea plane. A large change means any colour channel changed by more than 16 levels out of 255. These are measurements of the input to the water shader before wave distortion and surface shading. They do not measure gameplay frame rate or final Quest image quality.

| Matched samples | Rotation only | Depth corrected |
|---|---:|---:|
| Bridge, 350,544 adjacent-pose comparisons | 6.82% | 0.33% |
| Wide offset, 422,544 adjacent-pose comparisons | 8.61% | 0.98% |
| Bridge, same samples compared with the source colour | 16.67% | 0.48% |
| Wide offset, same samples compared with the source colour | 62.04% | 3.74% |

At 1320 × 1362 per eye, nine groups of 20 stereo pairs gave median GPU times of 0.059 ms for the angular projection and 0.166 ms for the guided projection. Processing an existing depth buffer took 0.040 ms per scene. These isolated timers exclude the added mesh pass, game work and headset transport. The time to replay the meshes depends on how much scenery GW2 submits.

### Wings, glass and clouds

In the original headset recording, two upward looks had 29 and 17 input meshes. The old single-threaded capture required at least 32 staged solid draws. Its before and after images were identical and no separate transparent surfaces were submitted. The finished glow could be treated as sky. The capture now checks the actual colour and depth targets, viewport, blend state and depth test after witnessing opaque geometry. This avoids a dependency on the number of nearby objects.

A subsequent headset test of that capture change alone submitted 18 and 14 surfaces at camera pitches near +46° and +55°. The large glow was absent in both eye recordings. The locations differed between tests. The sky reconstruction and water changes in the final build were tested offline.

The sky now uses angular averages of measured sky colour and coverage in linear light. Unobserved directions contribute no black pixels. Recent observations hidden behind moving objects gradually lose influence inside the current view. Clouds beyond the game lens retain their world directions. Clear openings can use the original resolution of the sky. The estimates never feed back into history.

For a matched comparison, both releases replayed the same later headset frames on the same GPU and with the same captured timestamps. Only the old test harness was adjusted for the adapter, timestamps and retained sequence. Both eyes were included. A sharp change means a range over 12 levels in a 3 × 3 neighbourhood of a clear eye ray above the horizon.

| Test area in two upward views | 0.9.38 | 0.9.39 |
|---|---:|---:|
| At desktop foreground outlines in the open sky | 31,681 | 6 |
| Near the edge of the desktop image in the open sky | 3,509 | 0 |

Sharp changes can include natural cloud detail. These counts locate possible seams. They are not a count of missing objects. In a separate eight-view daylight replay, 0.50% of 530,994 matching sky directions changed by more than 16 levels in both versions. For 420,480 matching geometry samples the rate was 4.64% in both versions. General daylight flicker remains.

### Verification

All 61 release tests passed, including hardware stereo motion, material capture, both immediate and deferred effect capture, controls and DLL reload. Run `LitStereoTests.exe --gpu-motion` for the synthetic motion checks and `LitStereoTests.exe --gpu-benchmark` for the isolated timings. The optional development recorder saves a raw reflection and a depth guide for future motion replays. From a copy of such a capture, run `LitStereoTests.exe --gpu-mirror-arc test 12` with the desired pose number and a fresh output name. The headset DLL does not record images.

## Pitch and steering loss on 19 December

In the 0.9.35 fixed-distance session the steering protection stopped at 08:06:04. GW2 still reported a pitch near −6.3° for the next several drags. By 08:07:14 the near and distant view overlap estimates had fallen to 0.08 and 0.06. Steering remained off. At 08:13:25 the estimates were 0.02 and 0.00 even though both eyes were rendered. These are sampled geometric estimates, not pixel counts.

At 08:14:00 a separate read of GW2’s MumbleLink camera reported +33.29° pitch. During subsequent live testing it reached about +72°, passed through −71.64° and returned to +72°. The earlier single-button drag recorder did not cover the largest change. Inspection showed the filter and recorder both excluded simultaneous left and right. The log cannot reconstruct the exact button state at the original fault. A late angle of +1.22° with steering still off confirms that levelling the desktop alone does not restore tracking.

Version 0.9.38 keeps the pitch filter on during physical button overlaps and preserves horizontal, wheel and button data. An actual left press during reserved right free look gives both presses to GW2 in order once the add-on has released its own orbit. Headset motion uses a separate input path. Shift alone does not authorize a new click. The recorder now covers the overlap and labels Shift. A stopped guard can also rearm following measured independent movement under a genuine physical left drag or an explicit recenter.

Offline checks cover both release orders, 384 cursor moves and 384 raw moves across the three button combinations with and without Shift. With the three observed pitch inputs and a simulated headset looking 6° down, settled pitch was within 0.2° of the target without a character turn. This is a simulated recovery from the measured angles. A live run is needed to verify the result in the headset.

## Right-click transition on 19 December

In the earlier 0.9.34 headset session none of 68 logged moving right turns sent headset commands. The 0.9.35 headset test recorded both kinds of motion in one hold. For example, a 115.4° look coincided with a 115.3° camera excursion relative to the desk, with 2.1° average and 12.9° peak source error. The player also steered with the mouse. The old right-turn log sampled the desk after applying that movement and could incorrectly report zero. The split measurements used the updated heading.

Other holds still yielded the camera or took too long to acquire it. In 0.9.37 the input path keeps free look through the interval between a physical right press and its queued message, including late cursor restoration and wheel input. A new hold starts with a fresh retry interval. The **Free look during right hold** measurement separates stretches without steering from mouse turns. It reports changes in heading, distance along the two axes of the starting character facing and source camera error. It cannot establish that every surface is visible in the headset.

At 08:06:04 in 0.9.35 a 6.3° camera turn and 13.7° character turn triggered the stop that lasted for the session. The totals do not establish whether these turns shared a cause. Overlapping short samples now compare the two. Slower linked rotation is monitored while the angles stay close. A suspect event still stops movement immediately. For a mismatched reading or an orbit that has already moved independently, a 200 ms pause precedes one fresh capture with the usual focus, tracking and world checks. Another warning before 15° of observed free look stops steering. Recovery sends no trial character movement. Offline tests cover both outcomes and delayed unrelated motion in both directions.

## Independent strafing on 19 December

The earlier build suspended automatic camera steering on every button hold. During a split right hold the game receives the same free-look camera channel as for ordinary head tracking. Physical mouse X alone can request an arrow-key turn. Headset pose is absent from the character controller. The desk rotates with observed character yaw during those turns. Native key turning limits the angular speed. The earlier right-drag path remains available for other bindings.

The offline hold test runs three 28.8 m simulated strafes with moving camera feedback, repeated ±95° shoulder checks, deliberate horizontal steering, a map interruption and tracking interruptions without releasing the button. The largest instantaneous simulated source error across the three straight runs was 7.1°. The input queue test exercises 4,096 pairs of physical and headset movements as well as quick taps, direction reversals and loss of focus. Neither test measures how much scenery GW2 submits during a rapid head turn.

## Earlier headset build 0.9.34 on 19 December

**Geometry pointer.** The small dark-gold wedge is a solid with bevels and angular cuts. Its body rocks about a stationary tip. The tip uses the measured depth along the game’s pick ray. In-game mouse coordinates compensate for head movement, with less correction at the boundary so you can still reach the edges. A glow at contact fades in 1.5 seconds. The monitor’s Windows cursor can diverge from the game’s compensated position.

In live GW2 at First Haven with simulated head motion, ordinary mouse clicks selected a Lionguard and Clerk Ulva, confirmed by the target portrait and green ring. An Exact camera recording placed the 14 visible tip samples within 0.59 pixels of the projected reference. This measures drawing precision. GW2 still determines whether a click selects an object. Some rapid clicks during camera movement missed or picked the previous hover. The release gives the game up to 62 ms after camera release to establish hover for a stationary left tap. Movement ends that wait. The last timing change passed simulated input tests and still needs a live headset check.

**Controls and Live Depth.** Physical drags take priority over automatic camera movement. Recovery uses recent headset velocity and retries after missed camera input. The input tests exercise both buttons, Shift, handoffs, walking and loss of focus. The desktop test cannot reproduce a sustained physical right drag with a headset. Live Depth places the stereo screen and HUD at a fixed position in the room. Face the keyboard and press **Ctrl+Alt+C** to recenter. The simulator checked five changes of yaw, pitch and position. Geometry HUD design remains deferred.

**Flicker.** The lighting pass checks the depth of the surrounding surface and averages the projected pixel footprint. A thin foreground object is less likely to assign its light to the surface behind it. In a synthetic test with 330 samples, maximum brightness error dropped from 84 to 0 on a 0–255 scale. The following results compare identical eight-frame recordings in the 0.9.33 and 0.9.34 offline renderers. The metric counts pixels changing by more than 16 levels in a subset with stable depth and stable source colour behind foreground geometry. It excludes animated surfaces and does not measure the whole image.

| Scene | Eligible pixels | Unstable in 0.9.33 | Unstable in 0.9.34 |
|---|---:|---:|---:|
| Pines | 24,664 | 1,207 (4.89%) | 644 (2.61%) |
| First Haven | 27,996 | 400 (1.43%) | 197 (0.70%) |

**Performance.** During paced simulated turns at First Haven at 1352 × 1362 per eye, development builds presented about 90 stereo pairs/s from about 24–25 fresh scenes/s. The headset can turn between captures, but moving objects and newly visible scenery still depend on GW2. Rapid turns can expose missing geometry. Flicker and differences in reflections, glass, particles and selection outlines remain possible. The last lighting change was verified offline. These measurements do not establish the physical Quest frame rate.

## Earlier build 0.9.33 on 19 December

The desktop and OpenXR have separate clocks. The headset now reads the latest mouse pixel independently of the mesh queue. It uses the depth texture’s own dimensions, pose and lens for the first solid hit. The raised ridge shifts slightly between eyes. The tip stays on the projected ray. In a seven-degree turn at the river in Gendarran Fields, all 15 on-screen samples placed a bright tip on the nearest pixel (maximum 0.61 px to the center). One sample was outside the tested eye. This checks projection only. Visible pixels and selectable volumes can differ.

Exact GW2 position uses recent positions and headings at the same time between captures. A teleport or tracking gap breaks interpolation. The source texture always keeps its own camera. Live Depth uses an aperture fitted to both eyes in head space. Across eight simulated views including a 178° turn, the registered HUD moved zero pixels between eyes while a foreground surface showed 15–16 px of horizontal separation.

The headset transport now issues a zero-travel mouse event. Only the tracked GW2 window can consume the pending camera delta during a confirmed camera hold. Motion towards a target and physical buttons release that hold. A brief guard prevents a stale cursor restoration during the handoff. A separate synthetic input test covers held left and right turns, Shift and event ordering. The desktop test confirmed individual button coordinates. It could not reproduce a sustained relative right drag.

Supported refractive surfaces capture the game reflection attachment. Per-eye background and soft depth come from the rendered eye before the transparent pass. The shader receives the eye dimensions at verified reciprocal viewport operands. In 0.9.33 the reflected image was a reprojected desktop view, so missing reflected objects cannot be recovered from the same image. The original reflection shader replaced a purple fallback on the tested river at night. Daylight, other maps and graphics presets remain independent checks.

The 2048² two-channel lighting texture previously went through system memory. It now crosses devices as keyed, bit-preserving strips when the hardware supports the required [Direct3D format conversions](https://learn.microsoft.com/en-us/windows/win32/direct3d10/d3d10-graphics-programming-guide-resources-block-compression#format-conversion-using-direct3d-101). The intermediate block layout is never sampled as a compressed texture. The ordinary CPU fallback remains available. A separate release worker disposes of one retired scene at a time.

A 21-second simulated turn in the live game used 1120 × 1000 pixels per eye and a paced 90 Hz runtime. The table compares matched trials immediately before and after the GPU lighting transfer. Rates and latencies include the work of the simulator. They do not establish physical headset performance.

| Mode | New scenes/s before → after | Median scene age | P95 scene age | Stereo pairs/s after |
|---|---:|---:|---:|---:|
| Exact | 20.7 → 27.0 | 78 → 62 ms | 109 → 93 ms | 90.0 |
| Fixed | 20.5 → 27.3 | 78 → 62 ms | 109 → 93 ms | 89.9 |

For the Fixed ordinary scan, 95% of samples had less than 3.2° horizontal error against the latest source. The scene being displayed lagged by up to 41.2° on a rapid flick. Fixed can expose missing scenery during these movements. Animated surfaces and lighting still change on small turns. The stationary burst alone cannot establish freedom from flicker.

All 60 test executables passed. Geometry HUD design remains deferred.

## Camera, cursor and surface ownership in 0.9.32

The recorder keeps the game’s camera for the captured world. Fixed distance and Steady zoom use a separate desk-relative position. Exact GW2 position uses the captured position before adding headset motion and eye separation. On a long zoom the original camera swings a large distance when tracking turns it. Matching the origin reduces parallax errors but cannot provide an independent reflection for each lens or recover a missing draw.

The pointer samples the newest live depth at the normalized client pixel, transforms that point from its own camera into the replay camera and then projects it through each eye. The marker is drawn after grading. The actual depth texture supplies its grid dimensions. Sky uses direction alone. The renderer drops pointer samples older than 150 ms. Independent capture timing, invisible interaction volumes, transparency and HUD interception can still create disagreement. No scene readback is needed to draw the pointer.

To begin a head-driven drag the input path checks for a small region where the pre-HUD and final images match. A bounded scale change between these targets now triggers a bilinear comparison at the same normalized coordinates. If all the sites differ, steering still waits. This avoids starting a drag over a window. Nonlinear scaling, letterboxing and unrelated overlays can prevent a match.

The new surface checks use the following evidence.

* GW2 can put a river bed in opaque depth while replay submits the higher water mesh. A narrow tolerance around mean sea level missed raised waves and exposed a raw input texture. A horizontal receiver with a deeper observation now uses the scene reflection. Magnification fades cannot expose a raw input underneath a confirmed reflection. Outside the desktop lens a nearby measurement can provide approximate colour. If the desktop misses the entire surface, the last estimate at the mean waterline uses reflected sky and a view-angle weight. Dry flat features near water and unobserved water can still be wrong.
* The selection outline can brighten all three colour channels on a dark surface. At narrow concavities or isolated depth changes, neighbouring contour fragments can support the highlighted foreground even when a background sample would land back on the line. The code tests the residual after estimating the scene grade. Thin lines, weak highlights and overlapping targets can still defeat inference.
* A minified surface now integrates eight taps across the projected pixel footprint. Samples at different depths and known effect pixels are excluded. This reduces aliasing without accumulating old colour across frames. It cannot eliminate changes already present in the source, missing submissions, cadence changes or discontinuities at the edge of the game view.

Use the LitStereo tests to check camera latency, depth size, sky, asymmetric lenses, water crests, silhouettes and high-frequency movement. The offline resplit option also records a new clean surface and effect depth under the chosen tag, which lets a regression test check where the contour went.

## What Geometry can reproduce

GW2 produces one desktop view. Geometry captures the submitted mesh inputs and builds a view for each eye on a second Direct3D device. Some shading still comes from the desktop view. When a wall hides part of a street from the desktop camera, the headset can have a mesh for that part of the street without a current measurement of the light on it.

The highest risk is transferring a correct colour to the wrong place. An object can appear in the sky, or its outline can move across a surface as the observer turns. The review followed the data from the first blended draw through the final eye image.

For a repeatable draw report, run `python tools/MeasureRender.py DIRECTORY --require-turn --csv counts.csv` on a simulator recording. Choose a new output filename. The tool checks late submissions separately for each eye. Where both source images and depth are available, it also counts changed solid pixels that kept the most common sky colour. Inspect the corresponding images before interpreting this signal. A solid object can legitimately share a colour with the sky. The sampled `boundaries.tsv` file records provisional backgrounds discarded after renewed depth writes. A run without sampled restarts produces no such file.

## Changes in graphics quality

The device can create hundreds of vertex shaders and input layouts during a single change of settings, even if the number of draws per frame stays similar. A recorder that has filled its registry will lose later draws before the calibration step can see them. The layout registry now accepts up to 8,192 entries with 8 MiB for descriptor metadata and names. Each vertex program registry accepts up to 8,192 entries with 24 MiB of bytecode. These bounds exclude driver allocations. The per-frame copy limits are independent. Retaining the original device objects prevents a reused address from identifying a different shader.

With automatic learning enabled, three distinct scene captures with at least 48 unfamiliar draws and roughly a quarter of the eligible draws unfamiliar trigger one depth fit. Existing projection fits remain fixed. Four healthy captures rearm this path. Small changes still use the incremental probes. A persistent unsupported pass can remain missing, and the larger fit can stall a scene update.

### Comparing presets with the simulator

The developer-only eye recorder requires a one-use `audit/run.once` file in its build directory with a decimal UTC Unix timestamp in seconds. The request must be 0–180 seconds old. The recorder claims it before registering callbacks and leaves a receipt. A missing, invalid, future or already claimed request leaves the recorder inactive. No recorder is included with the headset binaries.

For a series, prepare the next numbered directory in `audit/series` in order starting at `01`, with a preset description in `ready`. Allow about 1 GB per take. The recorder skips directories containing `started`, writes `complete` after the last eye and ends the session. One request authorizes a single take. A missing take ends the session. The recorder limits itself to 30 Hz, samples checksums periodically and requests shutdown at 105 seconds even if the game stops supplying world callbacks. The headset build uses OpenXR timing independently. Archive the session TSV files and the series before starting another comparison.

The optional `shoreline` file in a take directory selects a 17-pose loop with 28 cm of lateral movement in each direction. It records both final eyes. The left eye retains depth before and after refraction and the intermediate lighting image. Poses 0, 4 and 12 also retain the original material and reference inputs for `LitStereoTests.exe --recheck bank 0 4 12`. Run this in a copy of a completed recording. The reference capture requires separated lighting and the second depth capture requires a refractive draw.

For a compact recording with saved depth before and after refraction, `LitStereoTests.exe --bank-depth 0 1 2` reads those three poses from the current directory. It writes only text results and uses the software rasterizer.

Run `python tools/MeasureSeries.py audit/series results.csv` with a new CSV name. It checks both eye images at 12 poses and compares neutral geometry with game depth at eight. Missing geometry counts as a miss. Confirm the actual camera span and exclude turns interrupted by the UI. Read native readiness together with the number of eligible draws lost during capture. None of these measurements verifies lighting, stereoscopic comfort or headset frame rate.

## Transparent surfaces

The previous compositor tried to assign a distance using nearby opaque edges, the character's location and plausible offsets. This fails on wide glass roofs and can put an emitter on the ground. Those placement rules have been removed from the single-threaded scene separation path.

1. **Identify the pass.** Keep the colour immediately before blended scene draws and at the end of the surface pass. Record the supported depth-tested, blended, indexed triangle lists on that target. Preserve the original winding, vertex layout, constants and instance data. The first blend is provisional. In the plaza, one early blend preceded over 500 depth-writing draws. Subtracting from that incomplete background produced sky-coloured silhouettes. When the same target resumes a run of 32 qualifying depth writes, the recorder retires the earlier surface list, depth contributions and mutable texture lookup together. It captures a fresh background at the next blend. The early colour remains part of the desktop background. Earlier transfers still count toward the frame budget. This uses the same threshold as initial scene detection and can miss shorter opaque runs.
2. **Separate shader capabilities.** A vertex program that uses a loop can depend on a value in its original constant buffer. It may run as captured. Calibration changes constants and therefore excludes these programs. A program requiring an unavailable resource or a generated ID is ineligible. The decision uses the input contract and draw state. Map coordinates, material names, shader hashes and object identities play no part.
3. **Recover positions.** The private XR device draws the original vertex programs into a depth buffer. A majority of calibrated opaque parts must agree on the projection used to convert raw depth to metres. Reject positions behind opaque geometry. A colour difference alone cannot locate a transparent surface.
4. **Choose a rendering path per draw.** A second majority vote must establish the original field of view and world scale. The private renderer verifies the program link, samplers, constant buffers, textures, raster state and blend mode. It transforms supported triangles before clipping in each eye. This matters for a roof whose middle crosses the top of the desktop view. The triangles can still cover the headset above that line. The renderer cannot draw an object that GW2 never submitted or that failed capture.
5. **Assign source coverage once.** Render the depth of accepted draws, save it and continue the same depth test with unresolved draws. When the two depth values agree, the nearest surface already has a native shader. Keep the background for it. For a nearer unresolved surface, estimate the minimum opacity consistent with the measured change in linear light and project the result to both eyes. A match against the opaque receiver keeps its measured colour. This fallback needs desktop pixels and can still end at the desktop edge.
6. **Resolve the eye inputs.** After opaque recovery, freeze the encoded background separately for each eye. GW2 uses slot 14 for this image during refraction. A different pass uses the same slot for lighting. In the tested pass, slot 12 contains axial distance divided by the far distance. Rebuild this in a compute shader from the eye’s recovered reverse depth. The replacement requires a matching viewport, texture type and sample instruction, pixel position XY and both reciprocal desktop dimensions in the first PS constant. Change only that pair in a private copy. Unsupported conventions stay on the fallback.
7. **Blend into the correct eye.** Replay eligible draws in submission order with the original pixel programs, using their own reflection cube faces and mip levels. A constant [depth bias](https://learn.microsoft.com/en-us/windows/win32/direct3d11/d3d10-graphics-programming-guide-output-merger-stage-depth-bias) is converted to reversed depth. The D32 approximation assumes a maximum scene depth in [0.5, 1). Sloped or clamped bias and stencil-dependent draws keep source coverage. The material path does not retain transparent draws in the rolling geometry history.

### Final colour and outlines in 0.9.31

The old display pass measured a per-pixel change between the colour after transparency and the finished pre-HUD colour. Even a uniform grade depends on the input colour. This put a copy of bright effects into the change image. Applying it at opaque depth made the copy slide over the floor or rotate with distant sky while the original emitter moved at its own depth.

One GPU workgroup samples a 128 × 64 grid per captured scene. On rays unchanged by transparency it fits a shared correction to encoded RGB using a constant, the three centred channels and their squares. The regularized fit returns identity for too few samples or insufficient variation. The maximum row sum of the correction's derivative is bounded by 0.6. This allows a short fixed-point inverse starting at the observed scene colour. The inverse keeps local detail on opaque surfaces and clear sky rays, within the limits of rounding, clipping and the iteration count.

When native glass or a particle is in front, keep the pre-blend background. When an unresolved layer has its own measured depth, include the remaining display change in that layer. The previous distance margin remains useful for distinguishing unresolved layers from decals. For native draws, the renderer compares forward clip depths with a two-step D32 tolerance below 1.0. This keeps nearly coplanar glass out of the opaque image and rejects hidden panes. A sky sample with a blend always keeps its pre-blend background.

After native transparency, the display shader reads the composited eye through the existing private colour scratch and applies only the shared correction. Seven RGBA32F texels (112 bytes of payload) replace a full-resolution RGBA8 image. This adds one local GPU copy per eye. The normal headset build does no readback for this work. A shared function cannot reproduce spatially varying Bloom at every transparent layer. Missing depth, unrecognized vertex programs, a missing colour pair and overlapping translucent draws can still produce omissions or misplaced colour. The model does not recover the game's original shader graph.

Selection Outline changes the inside of a selected mesh and draws a narrow coloured line outside it, over pixels with background depth. The compositor looks for that paired change at a depth discontinuity. It estimates the local colour change on the background from a ring of samples at matching depth. This lets the renderer measure the ambient change even when the opposite sample hits another piece of the outline. It assigns the remaining colour to the adjacent highlighted surface using the existing occlusion-tested effect pass. A gap between two such surfaces can also support a contour. The classifier uses no fixed target colour or mesh IDs. An inaccessible selection mask, a weak highlight, overlapping effects or a different ordering of the passes can leave gaps or a misplaced edge. The ground ring is a separate draw.

Where the desktop did not see a receiver, the neutral lighting pass also measures local contrast from the same samples used for exposure. A regularized fit reduces contrast only where the source has demonstrably less variation than the corresponding material, with support from nearby geometry on the receiving plane. Broad extrapolation and undersampled surfaces retain the original detail model. A second half-float tile target stores this fit at one texel per 8 × 8 eye pixels. The fit cannot determine exact lighting behind a moving actor.

### Limits and cost

The transparent pass reuses one frozen copy of each repeated shader-only BC1–BC5 texture view. Repeated draws may have different geometry and different constants. If GW2 explicitly updates that same texture in the middle of the pass, the first observation wins until the next capture. New captures always observe DEFAULT resources afresh. Render targets and writable views are excluded. Compressed GPU tiles count toward the scene limit and their own fixed page limits. The 16 MiB allowance for staging smaller transparent textures covers transfers to the CPU.

The private device reproduces the RGB factors of ordinary additive blend equations, including screen and multiplication. It requires all three colour channels, a read-only depth test and inputs that can be derived from shader output and destination RGB. Destination alpha, dual-source blending, alpha-to-coverage and separate blend constants are unsupported. Depth and output alpha remain under the control of the eye renderer.

The source mask uses triangle depth. It cannot see a pixel shader discarding a texel, distinguish several coincident surfaces, or separate all the light from overlapping native and fallback effects. A glow can disappear or an effect can be counted twice. The background is frozen once per eye, so stacked refraction is approximate. The original game’s sort order, some view-dependent shader constants and the reflection environment still come from the capture. Water, non-indexed particles and unrelated rendering passes require their own validation.

The colour copy uses a compatible UNORM texture and a [GPU subresource copy](https://learn.microsoft.com/en-us/windows/desktop/api/d3d11/nf-d3d11-id3d11devicecontext-copysubresourceregion). Each full-sized auxiliary texture costs four bytes per pixel and is reused across eyes. A shader-only RG32F atlas can use up to 32 MiB of staging once per capture inside the 160 MiB total texture budget. This is a real CPU transfer cost. The game and XR devices share neither constant buffers nor staging maps.

## Lighting when an eye sees behind an object

Both eyes use a neutral material render from the original game camera. A new source packet gets one measurement shared across poses. A change of projection, depth, size, generation or source invalidates it. After checking depth, the measurement averages bounded log ratios of linear RGB values in small regions of the source image. The bounds limit the influence of very dark or bright texels.

An intermediate version sampled a second grid attached to each eye. As the eye rotated, different parts of the underlying surface contributed to a grid cell. This was measurable even though both eyes shared the first measurement. The final shader projects the individual receiver position and tangent plane into the source field. This removes a full-screen pass and a temporary texture. A hidden pixel can now do a wider search, so the GPU workload depends on how much of the frame is hidden.

At a grazing angle, one desktop texel can cover several eye pixels in one direction. Changing abruptly from filtered desktop colour to sharp eye detail wherever a character blocks the game camera creates a second, stretched outline. The compositor now estimates the local projection on the receiving plane from the eye depth slopes. The smaller singular value of its two-dimensional derivative measures how well the source resolves that surface in the least resolved direction. Where a source texel spans two or more eye pixels, the compositor uses the eye material with measured illumination. It retains direct game colour at one or more source texels per eye pixel in both directions. The transition is continuous.

Both sides of a foreground silhouette use the same measurement grid. The interpolator first looks for nearby points on the receiving plane, then expands to coarser grids where support is weak. The same footprint test applies to historical colour when a moving object exposes an area seen in a prior frame. Each historical tap must match the old depth. Observations expire after 750 ms and are invalidated by a new session, large displacement or incompatible source. Without support, a visible point keeps its desktop colour and a hidden point keeps its eye material. Estimates never feed the next measurement. Very fine shadow detail can soften at oblique angles.

The plane estimate can still cross a material boundary or a real shadow. A moving object can occupy a position that was recently occupied by something else. Source textures, fog and other view-dependent effects can change as GW2 rotates. The neutral render costs one more geometry submission per new scene in Solid surfaces. It requires extra GPU memory and has a per-eye fallback if unavailable.

## Resource and recovery checks

The lighting grid can cover valid eye geometry past the desktop lens. The shader increases the area sampled along the lens edge as the projected point moves out of range. It allows a limited change in slope to accommodate curved receivers. Without a compatible measured surface, it retains the eye material. This can miss a real light change outside the desktop view.

The main and transparent passes use separate per-capture tables for compressed, shader-only material views. A request for a sharper primary mip has its own key. Each table releases its keys before the next capture. This assumes that a compressed, shader-only view keeps the same contents within one pass. Mutable render targets are excluded. The scene keeps the 160 MiB limit and the 2,048 staged-image limit.

The registry budgets 24 MiB of pixel program code with a separate limit of 8,192 retained references. The private renderer reuses a compiled geometry shader only after matching the ordered reflected output fields, including slot, mask, type and semantic. The original vertex program, layout and material remain specific to the draw. The compiled link cache is private to a renderer and limited to 256 successful signatures.

Run `python tools/MeasureRender.py DIRECTORY --require-turn --require-effects` for the live stationary sweep. The command checks submitted eye pairs and rejects a sequence restart or poses without effect inputs and late submissions. These counters distinguish missing materials, incompatible states and preparation failures. A submitted draw can still fail to produce the correct pixels. The audit records pipeline stage durations on sampled or slow packets in `latency.tsv`. Its distribution overrepresents slow packets.

- Private replay reuses the depth target and packs vertex, index and constant data per batch. The original per-draw constant path remains available on devices without ranged constant buffers. The recorder and both replay paths share a 1,024 draw limit for surfaces. This accommodates bursts of small draws while keeping the existing one million expanded indices and 48 MiB input budgets under the combined staging limit. A busy scene can exceed these limits.
- A completed pair makes optional passes eligible after startup. Brief display pauses keep that evidence until retirement. An interrupted capture or empty-frame retry preserves the selected effect policy. A new session resets the completion report.
- A complete calibration packet may finish during a lost gameplay signal. A fresh callback in the same map instance and restored gameplay are required to resume. Input still requires active gameplay and focus. A pending GPU event can use the warmup deadline once per capture. A hard failure still ends or retries the session.

## Repeatable checks

The simulator writes a draw ledger when it saves a pair. In `draws.tsv`, pose and capture ID identify the exact packet displayed. The next six fields describe primary candidates, unknown shaders, resolved inputs, calibrated parts, combined prepared draws and preparation failures. The next four split resolved transparent draws into unsupported state, unavailable material, failed native preparation and native-ready. The final two report actual late submissions including earlier overlays, and availability of effect inputs. Use the native-ready column when comparing with resolved surfaces. `coverage.tsv` reports the earlier stages. The tool checks the pose IDs, capture IDs and counts. `budget.tsv` and `replay.tsv` sample every eighteenth packet independently.

These counters describe calls intercepted in the selected passes. The same material can appear many times. A single call might draw a whole roof or only a spark. Equal counts cannot prove matching pixels or recover geometry culled before submission. The regular headset build omits the simulator files and readback diagnostics.

Run MaterialTests, DrawBatchTests, LabTests and LitStereoTests, then the full CTest suite. The rendering tests cover original vertex programs with loops, independent glass and sky depth, a visible shadow, stereo views of an occluded wall under head rotation, invalidation and translated previous observations.

With a simulator capture directory, run `python tools/MeasureRender.py DIRECTORY`. For an isolated comparison, use both builds of `LitStereoTests --recheck TAG POSE` in that directory with distinct tags and the same capture files. Then add `--compare OLD NEW` to the Python command. The script checks paired sequence numbers, counts blended draws by stage and measures depth agreement. It also measures colour differences along source occlusion edges over the whole eye. Those edges can include real lighting changes. Smaller differences alone do not establish higher fidelity. Single-frame rechecks exclude the benefit and risks of prior observations.

For captures with `native.tsv`, the script counts changes of at least seven levels in any 8-bit channel between the pre-replay image and the composed image before display grading. Older captures without this intermediate image use the final image. For the outside count, both the eye origin and outgoing ray must lie above the desktop top plane throughout the ray. This checks coverage across the boundary. The count includes all late draws and cannot identify a material or certify the colour.

For new recordings, run `python tools/MeasureDisplay.py DIRECTORY --strict --csv report.csv`. It checks source texels changed by more than ten channel levels in the blended pass. It counts those still differing from the incident background by more than five levels on sky rays and on measured foreground surfaces accepted for native rendering. The two populations can overlap. A second check reconstructs each saved final pixel from its own composed eye and the seven coefficients. The tolerance is one channel level. This tests the last pass in isolation. It cannot detect a wrong projection that already exists in the composed image. Detailed colour and coverage planes are recorded only at the diagnostic poses. The right intermediate eye is recorded at poses 8, 10 and 12.

In a copy of a recording, use `LitStereoTests --resplit TAG 01 08 12` to run the separation and lighting code with the recorded coverage and native depth planes. It omits the subsequent native glass draw. Earlier recordings lack these planes and can only exercise the colour-only path.

For two poses with the same source camera, add `--temporal FROM TO`. The comparison uses the native eye depths, the depth after foreground recovery, both source depth images, the asymmetric lenses and the raw materials. It rejects foreground replacements, different receiver depths and unstable raw material. Both versions must have the same foreground recovery algorithm. Run the new version second so it supplies the recovered depth file. Lighting, actors and other effects may still change across captures.

Use `--require-turn` for the full scripted revolution. It checks for a commanded 360° sweep and rejects a missing or incomplete game-camera turn with more than 10° final error. This coarse check only covers total angle. Also inspect the trajectory, alignment during the turn and visible surroundings.

For a release decision, also check both eyes during actual movement, changing weather, multiple transparent surfaces, water, dense crowds and map changes. Review motion on the headset. An alternating left/right pair demonstrates stereo disparity and cannot establish temporal stability.
