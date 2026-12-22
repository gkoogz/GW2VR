# GW2VR 0.9.49.36 · Experimental rendering review

Press **Ctrl+Alt+V** after entering a map. **Depth Mode** keeps a screen at your desk. Under **True VR Mode camera**, select **Fixed Mode** to look around from behind your character or **Orbit mode** to move with GW2’s camera. Only True VR Mode uses these choices. Earlier notes call these renderers Live Depth and Geometry.

## Foreground targeting in 0.9.49.36

When someone crosses in front of a wall, the game camera and VR seat can see them at different screen positions. Both the character and the wall can line up with the same ray from the headset. The cursor now checks the nearest surface first, looks for agreement among adjacent depth samples and limits how far the two eyes converge in one update. A sustained depth change can move the point toward the new surface. The filter leaves horizontal and vertical mouse motion alone.

The game reads a rectangle of depth samples along the direction where the camera offset can move the pick. The rectangle has a limit of 512 × 512 texels. When several reads finish together, the game copies the newest usable one first. The stereo renderer still uses its separate 128 × 128 tile for confirmation. Only the back edge of the wedge changes metal when depth is uncertain.

### Replay results

We ran both versions through the same three recorded game scenes with simulated mouse and headset movement. The independent check scans the complete current depth image for the nearest supported surface along the pointing ray. The cursor itself uses only the smaller region available at the recorded readback time. A texel here is one sample of the recorded depth image. These distances measure targeting error against that image. GW2 decides which object actually receives a click.

| Measure | 0.9.49.35 | 0.9.49.36 |
| --- | ---: | ---: |
| Foreground error over 15 texels out of 166,074 supported samples | 10,115 | 7,175 |
| Foreground error over 100 texels | 693 | 494 |
| Error over 15 texels within 20 m out of 61,642 samples | 1,326 | 1,162 |
| Modeled convergence changes over 0.1° at 64 mm eye separation | 216 | 0 |
| Immediate reversals over 0.1° in both directions | 22 | 0 |
| Visible tip direction changes over 5° out of 224,175 steps | 92 | 92 |
| Game hover movement over 0.1 in normalized image coordinates | 87 | 129 |

The error count above 15 texels fell 29%. Large changes in the game's hover coordinate became more frequent. The same visible direction can require a different game pixel as the surface changes. None of the simulated tip steps exceeded 8°. In each of four press and return conditions, all 6,048 matched returns agreed with uninterrupted pointing to within 0.001°. Each condition excluded 216 stale or inactive samples.

To reproduce the comparison, run `ReplayPress --sweep` on the same depth series for each controller. Use the 0.9.49.36 measurement code for both builds and the previous version's original fixed crop for the baseline. The separate `CameraAim` test moves a foreground object at 10 m across a wall at 20 m from both sides in Fixed Mode and Orbit mode. It also checks a one-frame flash. The hidden-window mouse test passed 120 consecutive runs. Physical Steam Frame selection and comfort still need a playtest.

## Cursor motion in 0.9.49.35

**Why the wedge could move.** The game image and the two eyes can describe different moments. A pointer placed from the earlier camera can be particularly far off when the player is walking or orbiting. A newer press could also wait behind an older image transfer. There was a separate problem at large head angles, where correcting each ray independently could reverse the order of two mouse positions.

**How the position reaches the eyes.** The add-on projects the mouse from the same seat, orbit and physical lean used to render the pair. The game’s hover handler uses the latest published pose between frames. New hand positions and presses can pass a pending image transfer within the same world, tracking epoch, camera mode and client size. A drag or tracking reset invalidates the old contact. The pointing area turns as a unit at large head angles. Button coordinates, steering and Depth Mode keep their existing controls.

**Recorded motion.** The following comparison uses the same 0.9.49.35 mapping on both sides. The earlier column uses a pose from the past based on the recorded age of the source frame. The paired column uses the pose for the current stereo pair. We held 15 simulated mouse positions at five assumed ranges from 2 m to infinity. Each comparison measures the change in tip direction relative to the desk between consecutive valid pairs. The replay also checks that the hover handler and the eyes agree on the requested game pixel at a common pose.

| Recorded paths | Comparisons | Earlier steps over 5° | Paired steps over 5° | Earlier peak | Paired peak |
| --- | ---: | ---: | ---: | ---: | ---: |
| Four walks in Fixed Mode | 281,775 | 1,697 | 0 | 22.09° | 3.91° |
| Two Orbit mode paths | 141,075 | 12,420 | 0 | 42.41° | 3.95° |
| All 153 paths, including the six above | 8,900,625 | 39,283 | 115 | 42.41° | 6.86° |

Most of the other recordings are stationary. The input comes from local game captures with simulated head motion. These counts include intentional corrections at the limits of the headset view. The test skips startup, long gaps, stale poses and discontinuous turns. It cannot estimate the probability of missing a click on a real headset.

The 115 remaining large steps came from seven pairs of consecutive poses across five recordings. The simulated headset turned 5.29° to 7.02° between poses. Each tip moved less than the headset. None used the center mouse column. This check identifies when the motion occurred. It cannot establish how comfortable those edge corrections feel.

**Limits.** When the two cameras see different objects, GW2 still owns selection. If a point lies outside the game’s field, the nearest reachable pick can hit the edge. A small step toward that limit can yield very little motion. The test of the intended rays checks horizontal and vertical order across full turns. It does not prove that every ray reaches a distinct object. A 128 × 128 depth tile allows the later pose to look up the correct texel. In the 2560 × 1440 replay 76,504 paired samples left that tile, including 24,765 in Orbit mode. The wedge uses silver for an unconfirmed surface instead of borrowing the previous pixel’s depth.

**Button and depth tests.** In the separate three-scene depth sweep described below, 92 of 224,175 steps exceeded 5° and none exceeded 8°. There were 2,744 surface differences above 5°, essentially unchanged from 2,743 in 0.9.49.34. All four press conditions stayed below 0.001° difference for 6,048 matched returns each. A transfer test held a GPU image in the queue while the hand crossed the window and pressed. It checked that the fresh press reached the renderer and the next drag cleared the pick.

The `MouseHandoff` test passed 120 consecutive runs using a hidden window and simulated input. Each run checked 24 ways a button press can arrive, with zero displaced tips, stale hovers or unexpected buttons. `CameraAim` checked 2,293,632 horizontal and vertical steps at three head pitches in both camera modes. The intended rays kept their order. `PointerStereoHardware` compared the wedge in both eyes with a full depth image and an off-center tile. A physical Steam Frame playtest of this version is still outstanding.

To repeat the motion comparison, build `ReplayPress`. Give it individual series folders containing `pairs.tsv` and `frusta.tsv`. An `orbit.tsv` in a folder identifies an Orbit recording. The test has no game or desktop input.

```powershell
.\ReplayPress.exe --motion $fixedSeries $orbitSeries
```

## Pointing in 0.9.49.34

The previous controller could assign different directions to the same mouse position. Which surface it had acquired first mattered. In a frozen scene, moving the mouse to the center from 49 starting locations produced a horizontal spread of about 34°. A press can also reach the game after the hand has moved and before the next rendered frame.

**What changed.** The actual seat, desk heading, mouse position and shared field of the two eyes determine the ray. A depth patch can change its range. The game thread receives the whole projection, so it can evaluate a new position between frames. Only the hover coordinate changes. The physical buttons keep their original locations. The click anchor still yields to a deliberate drag. Orbit uses the position of the rendered orbit, including its ground stop.

The edge glow follows the physical limits of the mouse in the client, even when the corresponding pick lands in the middle of the game image. The two eyes project the same contact and boundary. Both the software renderer and Radeon test passed with an off-center pick and a foreground obstruction.

**What the replay measures.** Three local Fixed Mode recordings supplied game cameras, poses from a simulated headset, per-eye fields of view, depth planes and readback timing. The test moves 49 simulated pointers in each of three ways, stationary, small circles and broad sweeps. The first 31 samples warm up each track. Comparisons use successive valid samples with a measured depth plane. A further 441 samples lacked the current depth plane. The old and new paths each produced 224,175 comparisons.

| Measurement | 0.9.49.33 | 0.9.49.34 |
| --- | ---: | ---: |
| Changes in tip direction over 5° | 832 | 119 |
| Changes over 8° | 119 | 0 |
| Largest change | 22.20° | 7.81° |
| Tips beyond the shared field | 1,306 | 0 |
| Surface direction more than 1° from tip | 70,736 | 20,507 |
| Surface direction more than 5° from tip | 27,826 | 2,743 |

The step measure includes deliberate mouse motion and the correction near the edge during a head turn. Surface error compares the visible tip direction with the direction to the sampled surface at the hover pixel. A different object can cover that pixel. The test cannot identify which object GW2 would select. The recordings have no physical headset or controller feedback.

**Press and return.** A separate replay checks 6,048 matched returns per condition after one to eight hidden frames. It compares a returning tip with the uninterrupted pointer on the same path. Another 216 lacked a recent pose. With one in three depth updates missing during the hold, the previous peak difference was 5.95°. With the new controller all four conditions stayed below 0.001°, including holds without depth. The window test also covers a full-width move and button press without a render tick in between.

**Timing.** While the mouse is active, the add-on requests a small depth copy after the world pass. If the copy is still pending at presentation, it can supply the next frame. A hand move beyond the copied rectangle can require a replacement. No GPU wait or flush was added. The two-device test exercises both schedules. Assuming the depth is ready every frame reduces the count over 5° to 1,365 in the sweep. The table uses recorded timing. The actual availability during gameplay still needs a headset run.

**Repeat the comparison.** Build the optional `ReplayPress` target and open PowerShell in its output directory. Set `$recording` to a Fixed Mode frame audit directory with one series. You can pass more directories after it. The commands run locally without input or game launches. The last command models an ideal readback schedule.

```powershell
.\ReplayPress.exe --reference --sweep $recording
.\ReplayPress.exe --sweep $recording
.\ReplayPress.exe --sweep --early $recording
```

**During a headset session.** The Nexus log reports how often early depth was ready. The pointer report compares consecutive stereo pairs across a left press. It separates physical movement over three client pixels from a stationary press and records the largest angular step for the latter. Only adjacent samples within 100 ms, from the same world, tracking epoch and client dimensions, count. Missing eyes and gaps stay unmeasured. The playable DLL records aggregate counts and the peak angle without writing mouse positions or images.

## Press timing in 0.9.49.33

The window hook now remembers the last free mouse position it actually forwarded. That includes a raw move during a slow frame. Previously a new correction that matched the old one could be skipped even though the game had received a different position in between. In the regression test, the wedge indicated client pixel 960 on a 1280-pixel window while the last hover remained at 640.

The same handler chooses between immediately sending a changed hover and waiting for a free camera frame. The previous paths could both skip a click when the last frame was 78 ms old. The mapping was valid for 90 ms, but waiting was allowed only for a frame at most 62 ms old. The time limits are unchanged. Only ordinary taps can wait. A modified click or double-click gets its corrected hover immediately and keeps its original button, coordinates and modifier keys.

The offline window test covers three timing cases, two press types and four modifier combinations. These deliberately force the old and new locations apart, so the counts below are not gameplay failure rates.

| Failures out of 24 | Previous | This build |
| --- | ---: | ---: |
| Stale hover | 22 | 0 |
| Wedge followed a stale system position while pressed | 21 | 0 |
| Unexpected button sequence | 0 | 0 |

The mouse suite also passed 120 consecutive runs with simulated input. It exercises the window hook in an inactive test window, including free look, right hold, overlapping buttons, an interrupted tap and loss of focus. Testing this change with a physical headset remains outstanding.

**Head turns during a hold.** In one recorded turn the camera rotated 36° while the pointer was hidden. Comparing only the endpoints made a smooth rotation look like a camera cut. The renderer now follows the intervening poses and the depth under the last free mouse position. It keeps the wedge hidden and does not renew the game’s input mapping. This uses the existing nonblocking depth queue for at most half a second after the last visible pick. A long hold, a cut or a teleport still invalidates the contact.

The hardware bridge test fed alternating near and far surfaces through the D3D11 queue in Fixed and Orbit modes. The returning contact matched an uninterrupted pointer on both turn directions. A separate test covered 162 turns of 36° to 68° and five cases requiring a reset.

**Replay.** Three local recordings supplied camera poses, source depth, per-eye fields of view and readback timing. The replay moves an imaginary mouse around the centre and edges, simulates repeated holds of one to eight source frames, then compares the returning ray to a continuously visible pointer at the same mouse location. The synthetic hand can move two pixels at release. It tests whether hiding the pointer changes the result. It cannot tell which object the game selected.

| Information available during a hold | Missing returns | Returns over 1° from reference | Largest measured difference |
| --- | ---: | ---: | ---: |
| Elapsed time only | 36 | 234 | 41.53° |
| Camera poses only | 0 | 44 | 7.26° |
| Poses with every third depth sample omitted | 0 | 11 | 5.95° |
| Poses with recorded depth | 0 | 0 | <0.001° |

Each row used 6,048 returns. An additional 216 had no recent paired pose at the end of the recordings. Missing tips are counted separately. The partial-depth test shows that heavy readback loss can still change which surface anchors a later gesture.

Build the optional `ReplayPress` target and pass it one or more Fixed Mode frame audit directories, each with a single series. Use the `pointer-study` and `pointer-planes` markers for this local audit. The latter can save up to 2.4 GB per recording. The tool reads the existing files without launching the game or generating input. The headset package does not record this data.

For local frame audits, `tools/MeasureClicks.py --client WIDTH HEIGHT <audit-directory>` now distinguishes the incoming hover from the last hover passed on by the hook before the original press. A delayed click keeps its original Windows message timestamp. The report leaves unmatched, late or ambiguous deliveries blank. A forwarded hover alone cannot establish which object GW2 ultimately selected.

## Lighting and geometry in 0.9.49.32

**Moving light boundaries.** A stripe on a wall could follow the desktop camera past the edge of its image. Two problems compounded this. The lighting grid could choose the next cell while computing a fraction for the previous one. At the boundary, a narrow strip of light could also determine the illumination of a whole surface outside the image.

The cell and fraction now start from the same signed offset. Both eyes share a robust estimate of light intensity and colour on each plane. Beyond the measured area, the renderer checks for a consistent gradient at two distances inward and handles horizontal and vertical edges separately. Known surface history still takes precedence. The estimate cannot reconstruct an unseen cast shadow.

| Moving desktop camera, static test geometry | Previous | This build |
| --- | ---: | ---: |
| Worst wall error outside the image, out of 255 | 106 | 2 |
| Largest step between wall samples | 56 | 1 |
| Worst floor error outside the image | 69 | 8 |
| Largest step between floor samples | 35 | 3 |
| Measured stripe error | 0 | 0 |

Each scene uses 12 poses and both eyes. The software renderer and Radeon agreed on the limits above. Use `LitStereoTests --edge-projection` or `--gpu-edge-projection` to repeat the test.

**Recorded scenes.** Four pairs of previously captured game views supplied eight comparisons in both directions. For each pose, the left eye at 3036 × 3036 was compared against the original 2560 × 1440 game image and a second view of the same place. Lighting replays had identical depth buffers. The figures below are mean absolute differences in the worst RGB channel per sample, on a scale of 0–255, on the Radeon.

| Comparison | Samples | Previous | This build |
| --- | ---: | ---: | ---: |
| Directly visible in GW2 | 891,306 | 5.14 | 5.14 |
| Outside the first image, visible in the other, matching geometry and material | 138,681 | 42.20 | 40.10 |
| Change between eye poses across the image boundary | 196,154 | 38.78 | 36.61 |
| Change between eye poses outside both images | 134,727 | 48.73 | 44.41 |

The second row improved in seven directions. The eighth worsened from 6.19 to 6.23. The largest residual was bright ground near the character in a sunlit plaza. Captures are several seconds apart, so these measurements also include real changes in the scene. They do not measure frame pacing or physical headset motion.

For a local repeat, run each build of `LitStereoTests --gpu-study-light <output> <tag> 00 08` from the corresponding capture directory with distinct tags and the same absolute output path. Use the recorded pose numbers. Then run `python tools/CheckLightTransfer.py <capture> <output> --poses 0 8 --tags previous current --columns 640`. The comparison rejects a change of depth winner. Only the tools are distributed.

**Cost.** On an RX 7900 XT, six recorded poses and 72 measurements per version gave a median estimated stereo lighting cost of 8.47 ms before and 8.65 ms after. This adds the shared measurement to twice the cost of one eye. The estimate excludes geometry, compositing and streaming. The shared statistics require 675 KiB of additional GPU scratch space.

**Generated geometry.** Some vertex shaders read positions from a texture produced earlier in the same frame. The renderer now snapshots eligible single-level textures at the draw, even when the game reuses one texture for different meshes. Calibrated transfers use up to four shared 16 MiB pages. The receiving device keeps private copies for the lifetime of their draws and retains up to 128 MiB of spare copies. Generated draws are excluded from scenery history. Multisampled, untyped and unordered-access inputs remain unsupported.

The Radeon test verified 64 successive versions of one input byte for byte. A separate stereo test changed the field between draws and checked the rendered positions and binocular disparity. The live benefit and cost still need a new map capture. In the frame audit only, the `compare-fields` marker produces a control pass omitting these draws. `tools/CompareCanopy.py` reads the extended `input-coverage.tsv`.

**Press coordinates.** This build keeps the 0.9.49.31 input path. `python tools/MeasureClicks.py <audit-directory> --client 2560 1440` also checks the first visible source pixel acquired after each press against GW2’s last hover. Use the actual client size. Both stationary presses in the earlier Caledon Forest run were within one pixel. This small sample leaves physical mouse and headset testing outstanding.

## Clicks in 0.9.49.31

**What failed.** The game stores the position of the free mouse before a camera drag. A physical button press can arrive in the same packet as the final movement of the mouse. The old code could display that stored position even after the player took control. One count of motion could also start a drag, clear the aim and allow a late return to the old position.

**Input.** The window and raw input paths now distinguish small switch movement from deliberate travel. A queued tap keeps its original hover through duplicate moves. Native button coordinates stay intact. The return guard applies only to the previous camera capture's exact origin, once, in the foreground game. During a short capture the input mapping can expire independently of the 3D direction. A compatible ray accounts for the time spent hidden. Camera cuts, expired samples, lost focus and map changes still invalidate the relevant state.

**Edges.** Both the window queue and render loop transfer the correction that actually reached the screen at the previous mouse position. Previously a small adjustment under the bottom border could become half a screen of displacement on the next move. In Caledon Forest, moving from the character selection button to client pixel (923, 873) sent the game a hover at (978, 153). The corrected live run put it at (978, 836). A separate left click selected Warden Annwyn at the mapped hover.

**Repeatable checks.** `MouseHandoff` runs the input handlers against a hidden window, including split raw and window events, stale returns, button movement, release echoes and slow drags. `CameraAim` compares an interrupted desk ray with the same uninterrupted turn at two depths. For local frame audits with the `hand` marker, run `python tools/MeasureClicks.py <audit-directory>` with NumPy available. The tool uses the mouse position before each press to flag prior travel, reports hidden and unmeasured samples separately and reconstructs the largest angular step between registered cursor directions. The headset build keeps aggregate counts in the Nexus log. Detailed click and camera traces require the audit build.

**Results.** In the final Caledon Forest run with simulated head movement, the two left presses with a stationary mouse beforehand had 6 and 8 measured samples after press. Both had zero hidden or unregistered samples in the measurement window and no measurable step in direction. A third press followed a large mouse move and was excluded from the stationary comparison.

In a separate replay of three recorded camera and depth sequences, the test hid five samples and compared each returning direction with an uninterrupted turn. Across 441 matched returns, accounting for elapsed time reduced the worst difference from 15.896° to 0.034°. This measures continuity through a simulated gap. It does not measure targeting accuracy.

**Limits.** A continuous direction can still miss if a different object covers the source pixel, the scene moves during selection or the target is beyond GW2’s camera. A simulated headset verifies the projection delivered to the renderer. It cannot establish how a physical mouse feels through a headset.

## Environment and motion in 0.9.49.30

The field tests used a live game client with simulated head motion and captured both eyes before the headset compositor. They cover successive development builds. A physical headset check of the packaged build is still outstanding.

### What changed

* **Water and mountains.** The capture camera limits pitch according to the headset field of view to keep more of the horizon available. Reflective materials now compare the eye's depth along the source camera axis. The reflection border uses distant scene samples. The renderer retains a bounded chain of texture mip levels to filter textures on fine geometry and terrain as they recede.
* **Lighting and sky.** Some materials read scene lighting through the same kind of input used for other background effects. The renderer now checks both the resource and sampled pixels before treating that input as lighting. Sky gaps use a smooth directional estimate from verified sky pixels. Visible cloud detail still comes from the game.
* **Moving characters.** A staff or arm can hide fabric from the source camera. Where a moving triangle loses its exact lighting sample, the renderer checks nearby samples from the same draw for compatible depth and material. Unrelated geometry cannot supply color just because it crossed the old position.
* **Pointer.** The mapping uses the shared field of view of both eyes and keeps the same head compensation during a click. Button-down refreshes the mapped hover position. The game still decides which object the pixel selects.

### Field checks

At Grawlenfjord, in Wayfarer Foothills, the initial sweep lost the river during steep head turns. In each eye, 177 of 777 frames had more than 1% very dark samples. Repeating the sweep after the pitch change gave 0 of 630 in each eye. The check skips the first 500 ms and counts sampled green values below 5 of 255. The two runs had different frame rates. The counts describe the visible gap at this location only.

| Waypoint | Map | What to inspect on a repeat visit |
| --- | --- | --- |
| Hero’s Moot | Wayfarer Foothills | Lighting on grass |
| Smokestead | Plains of Ashford | Building edges behind fire |
| Arundon | Frostgorge Sound | Ice along the edge of the view |
| Commodore’s Quarter | Lion’s Arch | Brightness changes on walls |
| Shaemoor | Queensdale | Distant ridges and trees |
| Camp Resolve | The Silverwastes | Overexposed ground |
| Dry Top Entry | Dry Top | Sky at the start of a sweep |
| Soren Draa | Metrica Province | Stationary reference and motion |
| Astorea | Caledon Forest | Pond, canopy and sky |
| Gate Hub Plaza | Lion’s Arch | Ground lighting and character motion |

At Camp Resolve, the sampled ground region had a mean value of 145 in the eye image against 56 on the desktop. After separating lighting reads, the eye measured 65 against 56 at the same position. A short loss of water at Astorea occurred in one recording and did not repeat consistently. Distant scenery can still arrive late. A change in illumination or the appearance of a new object can also trigger the difference detector.

At Gate Hub Plaza the Mesmer moved forward, sideways, back and sideways again over two recordings totaling 1,927 stereo pairs. A further walk at Astorea revealed a narrow lighting gap on the outfit. The regression test covers a 5 by 24 pixel patch hidden by a foreground attachment, in both eyes over three recovery paths. The final repair passed that test. Its effect on the actual moving outfit still needs a headset check.

For offline investigation, [MeasureLandscape](../tools/MeasureLandscape.py) compares stationary views by direction. [MeasureSurfaces](../tools/MeasureSurfaces.py) uses depth to compare matching surfaces, and [AttributeChanges](../tools/AttributeChanges.py) locates brightness changes between rendering passes on new left-eye scenes. Each accepts a diagnostic series directory. The playable DLL excludes the simulator and these diagnostic captures.

## Character motion and pointing in 0.9.49.29

### What made a moving jacket come apart

The pose could change before the full scene supplied new lighting. Looking up the older lit image at the new position then sampled unrelated colors across the moving mesh. A skin or cloth material could look like two layers even with a single draw at the correct pose.

The [triangle lighting pass](Animation.md#keeping-light-on-a-moving-surface) tracks the same point on a moving triangle in the source view and each eye. It reuses shading only where position, object label, source depth and eye depth support that match. The GPU prioritizes the player's meshes. The approach requires no outfit, class or map identifiers.

In a controlled game recording the renderer displaced animated geometry sideways by 36 cm relative to the reference. The pink and gray patches across a Mesmer's robe and head cleared up when the new pass ran on the same pair. This exaggerated displacement was limited to the diagnostic renderer. The game character stayed in place. A separate synthetic stripe test on the software renderer and Radeon compared lighting at a known torso and attachment location, including when the old location overlapped the new one.

### Matched live comparison

These captures used the same character, starting location in Heart of the Mists, Fixed Mode, game graphics settings, scripted wide head turn and simulated display at 3036 × 3036 per eye. Timing excludes the first five scenes. Both runs lasted about 13 seconds. Other players and their effects can change between logins. The first attempt with the previous version stalled at the loading screen and produced no samples. The retry and the new build both completed.

| Measurement | 0.9.49.28 | 0.9.49.29 |
| --- | ---: | ---: |
| Stereo pairs checked | 680 | 816 |
| Pairs per second | 51.29 | 61.86 |
| Full scenes per second | 17.31 | 19.67 |
| Distinct skinned pose updates per second | 35.18 | 37.75 |
| Newest skinned pose age, median / 95th percentile | 47 / 78 ms | 32 / 62 ms |
| Oldest skinned pose age, median / 95th percentile | 93 / 141 ms | 78 / 125 ms |
| Elapsed time from pose capture to a completed read, median (after 60 records) | 32 ms | 16 ms |
| Independent particle packets per second | unavailable | 34.90 |

The current build refreshed 22,132 of 27,527 eligible transparent draw submissions in the measured interval, counting each stereo pair once. Both eyes used identical effect counters and packet IDs across all 816 pairs. The new packets use a narrow, validated class of dynamic draws. These numbers do not count visible bullets or demonstrate that a given effect is present. A separate run with pointing probes measured 62.42 pairs, 39.19 poses and 37.45 packets per second. [Measurement notes](Animation.md) explain how to reproduce the counts.

During active True VR gameplay the add-on requests a one-frame queue on compatible game devices and restores the prior value when leaving. It avoids sending full desktop images across devices when the world is already drawn by both eyes. A visible 3D cursor still receives depth for its game pixel. Depth Mode and the loading panel retain full images. The measured speedup includes these changes, the lighting pass and particle updates together. The simulator excludes streaming and physical headset costs.

### Pointer checks

The gold wedge points up and left. The renderer uses the original gesture and recent depth reads to solve for an aim direction that GW2 can reach. At the edge of vision, a smooth turn brings the tip back within reach. A 115° turn exercised nine stationary and nine moving positions against real game depth. After startup the measured directions stayed within 47° of the headset axis, rounded to the nearest degree. A trace without the visor correction could leave the pointer more than 90° away. These probes do not send clicks. A physical click can still hit a nearer object, a nameplate or the HUD.

## Hidden surfaces in 0.9.49.28

Some D3D11 layouts use two buffers that both advance with the vertex index. A single placement record cannot represent them. The capture worker now checks the range common to both buffers and trims them using the same index range. The second stream can supply different offsets, texture coordinates or transparency at every corner. The primary stream can still stay on the GPU as it moves between the game and replay devices. A changing second stream cannot enter the static scenery catalog.

The original and replayed D3D11 cutouts agreed pixel for pixel across eight supported input configurations on WARP and Radeon. Both devices rejected eight unsafe or unsupported combinations. In a separate two-device test, removing the second stream would collapse a panel to zero width. With that stream present, color and depth matched the reference in both eyes.

### First live measurements

At 3036 × 3036 per eye on the forest map, the first 23 journal windows contained 1,048,225 depth-tested world draws during capture. The layout check rejected zero. It had rejected 1,036,320 of 3,279,469 in an earlier session on this map. The route, duration and head movements differed. The new count includes 825,737 draws submitted to both eyes. The three vertex programs that previously accounted for most layout losses now reached both eyes. The placement path handled these inputs. The separate varying second stream under test below did not appear during this sample.

The upward sample contained 13 observations with three possible gaps among 1,880 measured points on the left and four among 1,902 on the right. The check needs previous views and can miss a whole class of geometry. In particular, a vertex program reading a texture at t3 still had zero stereo submissions in 88,592 capture opportunities. These counters cannot identify the exact shape seen in the headset.

The 10 portable checks passed. One of 91 tests failed in the last full run. The software renderer restarted a live scene under load when changing resolution from 200% to 105%. The worker was still processing a packet when the refresh deadline expired.

### Controlled check

The [synthetic foliage test](../tests/CanopyTests.inl) now checks native depth at the leaf surface and at the openings, including transparent texels with nonzero RGB. Both supported input organizations kept every one of the 41,035 exposed leaf samples across 24 eye images. The Radeon produced byte-identical final eye images for the two organizations. The control lost all 41,035 samples when the leaves were omitted from the eye's draw list. These results demonstrate one way a silhouette can occur. They cannot establish the cause at a particular in-game location.

To generate the comparison locally, choose a new output directory and GIF name. The optional standalone test writes about 42 MiB of raw synthetic frames. The [comparison tool](../tools/ShowCanopyTest.ps1) uses FFmpeg. Its crops follow the two measured Steam Frame optical centers, which differ by about 84 pixels at this test size. It never uses the position of the figure to align the eyes.

```powershell
.\build\Release\InstanceTests.exe --canopy-hardware .\canopy-test
.\tools\ShowCanopyTest.ps1 -Directory .\canopy-test -OutputGif .\canopy-test.gif
```

### Readback during movement

On the RX 7900 XT a completed event sometimes preceded a successful nonblocking read of an actor buffer. In a series of 120 hardware fixture runs the single-poll assertion failed 11 times. Seven first-pose failures directly recorded `S_OK` on the event and `DXGI_ERROR_WAS_STILL_DRAWING` on the buffer. A separate series with subsequent producer callbacks passed all 120 runs. Thirteen observed a busy read before recovery. These measurements describe the fixture. The frequency during gameplay is still unknown.

The producer keeps a busy pose together with its original capture time. It retries on a later callback within the original 120 ms lifetime. A newer update can overtake it. The test can also delay the very last streamed vertex read after mapping a full queue of 384 rows. Successful mappings are released before returning to the host.

For primary scene transfers the producer resumes at the first incomplete draw. It preserves completed constants and the original calibration depth across callbacks. A busy mesh page releases its borrowed views and keeps the original staging buffers. The producer retains mapped textures until every busy image is ready or the packet is cancelled. The test changes a material on the source device after submission, delays each class of read in turn and verifies the original color constants and all three meshes. A second test cancels with a texture still busy. The game loop does no additional flushing, sleeping or synchronous GPU waits.

An initial portable test occasionally lost a position texture. In a follow-up series of 210 hardware cases, three needed an additional host poll after the original retry. All 210 preserved the exact bytes of both versions of the changed mip. The main scene and the short optional effects samples have different lifetimes. Only the primary packet can retain these views across callbacks.

The [player image test](../tests/PoseRecoveryTests.inl) now samples eight combinations of walking and steering while circling a target. The source camera pitches independently and the two eye rays include pitch, yaw and roll. At 3,036 pixels per eye the unprotected control counted 3,055,798 stale or overwritten samples across 16 images. With pose ownership enabled the count was zero. All 240,298 foreground pixels and 8,396,838 current mesh samples were retained. This exercises the rendered layers of a synthetic character. It cannot measure the player's experience in SteamVR.

### Checking actual game sessions

The [local journal](../tools/RenderLedger.py) now separates earlier scenery outside the desktop image from scenery *inside* the desktop image but hidden behind a foreground surface. Only counters leave the GPU for this check. The journal never inserts a historical surface into either eye.

1. Two recent observations on this map must agree on position, normal and brightness. The checker rejects ambiguous desktop silhouettes and rays with less than two pixels of separation at the blocker.
2. At the earlier surface's current eye position, a genuinely closer surface counts as an occluder. A match counts as present. A more distant surface or empty depth is a possible gap. This is a sample of previously visible points. Scenery that has never been seen cannot enter the sample, and even two observations can go stale.
3. In `summary.json`, look for `spatial.hidden_left` and `spatial.hidden_right`. Compare `up`, `level` and `down` using the number of measured points as well as the gap fraction. Level means within 15 degrees of horizontal. A null fraction means there is no evidence in that range. The separate `close_blocker` count uses a foreground depth of at most five metres and can include objects other than the player.
4. The signed `camera_elevation_deg` in `spatial.csv` describes GW2's camera. The original `pitch_deg` measures the magnitude of the difference between views. A zero difference can occur with both cameras pointing upward. Older recordings lack the hidden-surface rows.

In the controlled 30-degree upward check, the desktop and eye directions agreed. Each eye detected 1,777 hidden samples when the wall was omitted. The test also covers a matching surface, a true blocker, a farther surface, an unstable edge, coincident views and a map change.

Use `python tools/MeasurePlayer.py path/to/Nexus.log --windows` for paired actor and input counters. An `inputs` group appears only when the session supplied its counters. The readback group counts deferred reads by type and recovered poses that were actually adopted. Repeated delays can refer to the same frame. Split stream staging counts refer to captured scenes. Left and right submissions count all presentations, including reuse of an older scene.

## Foliage and walking in 0.9.49.27

In Fixed Mode the two eyes can see behind a character who blocks part of the desktop camera's image. In that area a copy of the desktop color and depth cannot supply a missing tree. If the tree is in the game's draw list we can instead draw its triangles, including the original cutout pattern, for each eye.

The forest recording from 0.9.49.26 counted 1,036,320 calls stopped at the layout check over 4,292 captures. Three vertex and pixel shader pairs accounted for 900,891 of those calls. Those pairs also reached the eyes through instanced draws. These counters locate a gap in the capture path. They do not identify which pixels belonged to the trees or how many of the calls are now supported.

The renderer now handles single placements supplied alongside ordinary draws and validated 2D vertex textures, including the selected mip levels and sampler. Mutable textures are read for each use. Changes within a batch cannot reuse an earlier upload based on a partial hash. A placement or deformation texture from this path is excluded from long-term scenery. Other layouts, unsupported resources and exhausted capture budgets can still leave gaps.

| Controlled check | Original or omission control | With the change |
| --- | ---: | ---: |
| Missing leaf samples where the desktop figure blocked the tree | 41,035 of 41,035 | 0 of 41,035 |
| Visible leaf samples retained outside the silhouette | 263,273 of 263,273 | 263,273 of 263,273 |
| True openings left clear | 80,070 of 80,070 | 80,070 of 80,070 |
| Walking samples with over half a pixel of sideways error | 456 of 3,072 | 0 of 3,072 |

The [foliage test](../tests/CanopyTests.inl) uses an artificial foreground figure, a textured grid with deliberate gaps and twelve tilted poses in each eye. The control deliberately omits the grid from native replay while keeping desktop recovery active. WARP and Radeon gave the same counts. The [walking test](../tests/RegistrationTests.cpp) uses a 1,973-pixel eye model, four walking directions, head circles and mouse steering. Maximum modeled error fell from 42.14 to 0.013 pixels. A measured partial step or a recent matching camera can now confirm which view belongs to a draw. This requires agreement among calibrated independent bindings. Contradictory animation updates cannot overwrite a valid pair.

These are controlled regressions. The two subsequent simulator test windows stopped at character selection before reaching the forest. The actual canopy, headset motion and live frame cost still need verification.

### Measuring a tilted view

Run `InstanceTests --canopy` for software, `InstanceTests --canopy-hardware` for hardware and `RegistrationTests` for walking. The [isolated test package](IsolatedTesting.md) includes the foliage check. The regular headset build only records counts for these inputs.

For a local frame audit, use `motion-check`, `skyline`, `canopy`, `stages`, `compare-input` and `input-survey` with the per-take `fixed`, `physical` and `probe-10` markers. Keep the character still. The simulator omits the new inputs for the first part of the sweep, then includes them. For poses 5 and 10 it draws the opposite condition again from the **same recorded scene and eye**. Readbacks affect timing, so use a separate run for frame cost.

```powershell
python tools/CompareCanopy.py path/to/eyes/series/01 5 10
```

[CompareCanopy](../tools/CompareCanopy.py) verifies both eyes' submission counts, compares left-eye native depth before desktop recovery, and separates new coverage, nearer surfaces, lost coverage and receding surfaces. A newly drawn surface counts as hidden from the desktop only when all four neighboring source depths support that conclusion. Edges and offscreen rays stay separate. Use `--overview` for an older capture with no control. It can describe a scene but cannot measure improvement. Inspect both final images as well. A depth difference alone cannot establish the right material, visibility or animation.

## Movement and resolution in 0.9.49.26

The previous player test stopped at mesh rendering. Extending the test through composition reproduced a second body. Gap repair could reinsert the older desktop pose, even covering part of the new pose during forward movement. The [source depth and draw checks](Animation.md#why-a-moving-character-can-appear-twice) now apply to the sparse, dense and combined recovery paths.

The test renders a moving body and attachment in front of a wall with a separate, nearer object missing from the mesh pass. It checks both eyes with the protection off and on. Each count below sums samples across the stated views.

| Synthetic scene | Eye images | Old samples before → after | Current samples overwritten before → after | Separate foreground retained |
| --- | ---: | ---: | ---: | ---: |
| WARP, 493 square | 16 | 80,773 → 0 | 34,369 → 0 | 5,791 of 5,791 |
| Radeon, 1,973 square | 16 | 1,277,991 → 0 | 541,094 → 0 | 99,248 of 99,248 |
| Radeon, 6,072 square | 4 | 4,820,236 → 0 | 2,517,606 → 0 | 196,275 of 196,275 |

Run `MaterialTests.exe` and `MaterialTests.exe --player-hardware` for forward, backward and lateral translations with and without simultaneous head and mouse turns. The optional `MaterialTests.exe --frame-200` uses more video memory. It tests a forward step and a right strafe with turning at twice the 3,036-pixel reference size. It also exercises reflection allocation, depth and projection above 4,096. These are offscreen checks with synthetic inputs. They cannot establish sustained frame rate, reflection quality or disappearance of the real character's trail on a streamed headset.

[Eye resolution](SteamFrame.md#choose-the-eye-image-size) has 31 scale positions and an exact square override. `EyeResolutionTests` drives the actual ImGui widgets in memory and checks persistence. `ProjectionTests` exercises a failed second-eye allocation and restart. `WorldTransitionTests` resizes a running scene without a new map visit. The desktop input bounds remain independent of the larger eye images.

## Source texture matching in 0.9.49.25

The full capture test exposed an assumption in 0.9.49.24. Two draws can sample the same Direct3D texture view while the material importer makes separate private copies. Comparing those copies prevented the renderer from linking a moving attachment to a nearby body. The producer now labels the original shared view within the scene. A match still needs the [player geometry checks](Animation.md#how-the-player-gets-priority).

In a five-second hardware test, the original code recognized no joined parts in 254 simulated stereo pairs. After the correction a repeat recognized both parts in 258 of 259 pairs. The remaining pair had no verified group. The test observed 232 distinct pose changes and 200 full scene changes. There were no backward timestamps, mixed poses or eye disagreements. The test moves two authored surfaces and turns the simulated head. It exercises the production capture worker and OpenXR submission with synthetic game callbacks. Frame rates in the full game will differ from this small scene.

When the portable checks ran alongside a build on the same CPU cores, one transition timed out and one run did not produce a complete timing report. The standalone repeat met the same deadlines and joined the actor on all 257 stereo pairs with no mixed poses or eye disagreement. Those outcomes do not identify a specific cause for the timeouts.

Run `WorldTransitionTests.exe --player-hardware` to reproduce this check. The [portable suite](IsolatedTesting.md) also tests two different source views that share a private image, a corrupted index range, an invalid position and a missed readback. A live headset run is needed to evaluate the reported double.

## Player animation in 0.9.49.24

A character can use two animation paths in the same frame. The shader moves some parts from a table of joint transforms. GW2 rewrites the vertices of others before drawing. Updating just the joints can leave a head ahead of its hair or separate a moving torso from its clothing.

In an earlier stationary game capture with a simulated headset, 263 complete scene samples each contained seven nearby joint-driven draws sharing a texture with three rewritten meshes. In 949 of 959 corresponding stereo pairs at least one joint-driven part used a pose sample. Its newest observed pose timestamp was typically 47 ms ahead of the scene. The old path had no update slot for the rewritten meshes. A separate view with draw identifiers placed several such pieces on the character’s face and clothing. These observations show a timing mismatch. They cannot identify every reported ghost or prove what appeared on a moving player’s headset.

The [player update path](Animation.md#how-the-player-gets-priority) reserves room for nearby character draws first. It verifies dynamic pieces against the captured scene and moves recognized groups together. This does not change camera control, headset resolution or the number of full scenes requested.

* The capture test fills the ordinary queue before the player arrives, reorders actors, changes the topology, discards buffers and supplies missing or ambiguous draws. A deliberately late sample expires and the next one is accepted in the same scene.
* The image test compares both eyes against separate full redraws. A partial scene handoff originally changed 6,400 pixels in one test eye. With the link check, the tested frames matched byte for byte, including ten walking pairs with head turns and two missed updates. These are authored test surfaces rendered on D3D11 hardware and software. The test excludes streaming compression and the physical headset.
* The normal build records aggregate [player timing](Animation.md#checking-player-updates-in-a-game-session). A game session with this build is still needed to measure the effect on the original symptom. See [offscreen checks](IsolatedTesting.md) for the independent test procedure.

## Partial animation updates in 0.9.49.23

A newer animation sample can omit some parts of a character. Those draws used to revert to the original full scene for a few frames, even as the rest of the character kept moving. [Pose continuity](Animation.md#when-an-update-is-incomplete) keeps the last eligible constants and the matching camera for each omitted draw. It can never add an actor to the scene.

* In a 500-pixel-wide D3D11 software stereo test, alternating updates previously moved an unchanged part by 40 pixels. A second case moved it 100 pixels when the next scene became active. Both now stay within 0.05 pixel of the expected position in both eyes. The tests also cover a different camera for each part, a pose that predates the scene, a menu, a channel reset and a full upload buffer.
* The offline [binding replay](../tools/ReplayBindings.cpp) processed 48 older simulator recordings of live GW2. The recordings contained 40,968 stereo pairs and 5,774,577 observations of skinned draws. Within a full scene, 24,057 draws used older animation data than their previous appearance in 3,579 pairs. Replaying those decisions with the new code left 91 such observations in one pair. That pair had no recorded refresh and the replay resets there. These counts describe animation timing. They cannot tell which pixels were visible or measure perceived judder.
* The replay uses small tagged constants to verify slot, timestamp and camera. It resets on a full scene change. The stereo tests exercise the scene change separately. A separate estimate using actual recorded sizes found a peak of 4.07 MiB for all incoming data plus the omitted skinned rows, across 2,250 partial updates with both sizes available. That estimate excludes missing size records and any additional rigid rows. The renderer still limits the total to 6 MiB.

## Walking in 0.9.49.22

A brief sideways snap can occur on a straight run when the reported camera and the submitted objects are a game tick apart. Previously the camera fit assumed that the pivot stayed put throughout a turn. A reliable world projection could fail that check while walking. The renderer now checks that translation against [a measured step](Scenery.md#what-prevents-a-jump). The steering, tracked head pose and avatar heading are unchanged.

* `RegistrationTests` pairs full scenes with intervening character poses at 30, 60 and 90 Hz. Of 4,320 simulated samples, 1,428 have a deliberate offset in either direction. The old check missed 983 in each path. The new check missed zero. Maximum error at the test point near the avatar went from 38.1 cm to 0.10 mm. These are synthetic projection errors. A headset can still show timing, animation, visibility and transport artifacts.
* Fresh, independently verified [pose samples](Animation.md#how-a-pose-reaches-the-eyes) can now reach both eyes even when the full scene has crossed its age limit. Each of the two intervals, scene to sample and sample to use, is limited to 120 ms for a new pose.
* In the Nexus log, `Travel` separates scenes from poses. It counts moving samples, measured camera comparisons, agreements, corrections supported by a measured step and rejected comparisons. A step can corroborate a small correction that the original check already allowed. The counters do not represent an exact count of visible jumps.
* The gold pointer is about 16% larger. Its point faces down-left and the white light at the tip is gone. The stereo shader test measures the projected angle, tip and boundary behavior.
* Starting True VR Mode again respects a saved eye scale above 65%. The original report of a soft image occurred at a constant 1,973 × 1,973 per eye across three starts. The scale change alone cannot explain it. The log now includes material transfer and fallback counts alongside the per-eye dimensions.

### Would a square window help?

`cmake --build build --config Release --target MeasureViewport` builds an offline tool. Pass it a directory with paired `frusta.tsv` and `pairs.tsv` files. It checks that the original geometry of each frustum reproduces the logged near and distant overlap before substituting a square lens. The table reports the mean percentage of the narrower overlap between the two eyes at each distance. Both recordings used a simulated headset with live GW2.

| Source lens | Fixed 5 m | Fixed 100 m | Orbit 5 m | Orbit 100 m |
| --- | ---: | ---: | ---: | ---: |
| Recorded 102.46° × 70.02° | 96.47 | 43.74 | 41.10 | 38.53 |
| Square, keep vertical angle | 91.04 | 27.42 | 23.54 | 24.06 |
| Square, keep diagonal angle | 100.00 | 56.11 | 49.69 | 48.85 |
| Square, keep horizontal angle | 100.00 | 78.22 | 70.10 | 65.97 |

Each column compares the same poses within one run. The Fixed recording has 937 pairs and the Orbit recording has 983. The two runs use different scenes and trajectories, so they cannot rank the two cameras. These are image-plane intersections only. A real window change can also affect the game lens, submitted geometry and workload. A useful option would have to preserve horizontal coverage while adding vertical coverage. The [historical WSGF report](https://www.wsgf.org/dr/guild-wars-2/en) describes different behavior for single and multiple screens. A controlled test on the current client would compare a 2,560 × 1,440 source with a 1,920 × 1,920 source, which has exactly the same pixel count. Record both lens angles at identical zoom before measuring overlap and game time.

The desktop render supplies world submissions, material bindings, depth and lighting to the add-on. Hiding the final desktop picture behind a small menu would leave those costs in place. Keep the game visible and measure changes in source resolution separately from eye resolution before making any default change.

## Steering in 0.9.49.21

With [independent strafing](Desk.md#how-the-controls-work), a right pan starts from the angle you chose with left drag. It no longer gets a second turn from the automatic return behind the avatar. Pause the mouse while holding right to start that return. A lost start can retry the endpoint of the existing free look request twice within its original 135 ms deadline. The add-on checks the current frame before choosing another clear spot. Releasing the button or giving input to another window still takes priority.

Orbit mode now measures GW2's arm, height and shoulder offset together, then computes one pivot from the two eye directions at display time. This separates the delayed game camera from the view the headset presents. A pan preserves its current speed between packets where possible and stops at the last measured angle. Head rotation itself still comes from OpenXR.

### Steering measurements

* Across 20 simulated game and display timing profiles, the average of each profile's 95th percentile change in pan speed dropped from 20.96 to 12.76°/s. On the uneven 60/80 Hz profile it dropped from 40.79 to 22.30°/s. The mean of the profiles' 95th percentile scene angle errors fell from 10.82 to 10.65°. Mouse angle error also fell on average, but got up to 0.39° worse on some profiles.
* In 144 left-to-right handoffs there was no measurable extra turn during active steering. In 34,560 paired replays, changing only the headset motion did not change the avatar path or lose the grip. These tests exercise the controller in memory. They bypass Windows button capture.
* Replaying 36 earlier simulated-headset recordings through the old and new controllers reduced the model's 95th percentile scene angle error from 14.55° to 11.52°. Of 24,336 matched frames, 612 and 374 respectively exceeded 20°. That estimate holds the capture schedule and game path fixed. The recordings themselves had 498 such frames.
* In the Black Citadel a live GW2 test with a simulated headset measured 983 pairs and 300 different scenes. The early horizontal orbit correction reduced the 95th percentile offset from the intended pivot from 1.498 m to under 0.1 mm. Its 95th percentile step fell from 0.740 to 0.487 m. Scene yaw still lagged by 14.41° at the 95th percentile. A follow-up with pitch checked the pivot only because the game lost focus. A pivot check cannot establish visibility or comfort.
* The Steam Frame playtest confirmed much smoother steering while looking around. It also exposed a separate problem with nearby characters and objects snapping sideways during movement in Fixed Mode.

To repeat the offline checks, build `StrafeTests`, `WalkAnchorTests` and `ReplayCamera` in Release. Run `StrafeTests --sensitivity` for the long sweep and `StrafeTests --display-trace` for timing profiles. The diagnostic build records the old and adjusted origins together in Orbit mode. Use `python tools/MeasureOrbit.py path/to/eyes/series/01` to compare them. For recordings with a changing game tick, use `python tools/StudyCamera.py --cadence --out new-folder --controller candidate path/to/ReplayCamera.exe path/to/eyes`. Duplicate ticks consume no additional motion. The response model is fitted to observed clocks, and the tool rejects recordings outside its error limits.

## Map changes in 0.9.49.20

When GW2 sends loading artwork, True VR Mode keeps the last loading image on a stationary panel over black while the new map prepares. The desktop keeps running. The headset waits for the first successful scene refresh and two consecutive stereo frames. There is no fixed delay before switching into stereo. Opening the full map or selecting Depth Mode cancels the hold. [Map travel](MapTravel.md) describes the limits.

In live GW2 with a simulated headset, a trip from Lion’s Arch to the Heart of the Mists and back exposed a 406 ms pause before the final zoom step in **both** directions. The previous 350 ms check started a calibration that the first scene refresh rejected. An animated lens now gets an extra settling interval within the existing upper limit.

A second run under heavy graphics memory pressure kept the Mists artwork through ten seconds of preparation. After that, many incoming scenes were already older than the 650 ms input deadline. The fix separates display continuity from input. A recently delivered scene can still render at the current head pose for a bounded time. Stale steering and targeting remain disabled. This cannot make slow gameplay comfortable or restore missing frames.

In a live GW2 round trip before the final lighting check, using the simulated headset at 2480 × 2480 per eye, the final hold lasted 5.61 s on entering the Heart of the Mists and 4.38 s returning to Lion’s Arch. Each hold used one released image. All 33 and 25 sampled headset images respectively matched the corresponding artwork. The desktop had 39 and 31 distinct samples during the same intervals. From the first stereo submission the recorder saw 2,513 consecutive pairs in the Mists and 624 on return, with no intervening flat gameplay. The first pair looked darker than the settled scene, particularly around the Mists waypoint. This test covers those trips and does not measure the Steam Frame compositor.

With the lighting check enabled, a further live transfer into the Mists held one image for 5.17 s after the desktop resumed. All 30 sampled headset images matched while 37 desktop images changed. The first two scene refreshes had no effect materials ready. The headset switched 282 ms after the first of these, with the fourth capture lit in both eyes. The recorder then saw 3,521 consecutive stereo submissions over about 56 s with no flat frames. This last recording ended before the return journey. The lighting check has a 500 ms limit for scenes where effects never arrive.

## Preparing effect shaders in 0.9.49.19

Animated bodies and blended effects never enter the scenery cache. Their geometry shader can skip two checks used exclusively to reject old scenery near the player or behind fresh surfaces. It still reconstructs the same homogeneous coordinate, rejects flat sky triangles when requested and forwards every varying to the original material. Static draws keep the full shader. The cache distinguishes both versions even for an identical vertex signature and can fall back to the full version.

On this PC, a small Direct3D 11 test with six new combinations per variant measured a median of 32.17 ms for the first draw and flush with the full shader, 21.38 ms for the shorter one. Repeat draws were below 0.1 ms. This measures a specific first-use cost, not average gameplay. One 12-second timing pass in Lion’s Arch still had nine flushes above 30 ms after the first second. The simulated 80 Hz run averaged 72.17 complete pairs/s at 2480 × 2480 per eye. Crowds and the driver cache vary between launches. New programs can still hitch.

A separate live comparison rendered each sampled pose twice in both eyes. The control used the full shader for the same materials, lights, camera and instant of animation. Across two poses and 1,630 shader substitutions, the four pairs of main color buffers, depth buffers and post-effects color buffers matched byte for byte. These are comparisons with the preceding VR implementation. They do not establish a match with desktop GW2 or a wearer’s experience.

For a local check, add `compare-links` to the frame audit with `motion-check`, `stages`, `skyline` and the per-take `probe-10` marker. Run `python tools/CompareLinks.py <take-directory>` on the completed take containing `links.tsv`. The tool rejects missing eyes or pass counts, partial files, blank controls and mismatches. Use a separate `timing-only` run without readbacks for performance.

## First mouse movement after a drag in 0.9.49.18

The first moving pointer can now aim from the Fixed Mode seat without waiting for the mouse to stop. Start from the preceding depth read and apply the entire physical delta in that projection. Require consecutive submission numbers, a recent sample, matching mouse positions and a continuous camera. The old and new positions may share a clock tick. Reject warps, teleports, changes of seat and surfaces behind the observer. Orbit mode retains its own projection.

The depth read covers at most 129 × 129 floats in Fixed Mode. Project the requested ray into the previous game camera and check candidate distances along its line in the image. Prefer agreement with the measured surface and nearby texels. A missed read never waits for the GPU. The older single-point estimate still works when the line misses the patch, the baseline is too small or there is no good candidate. The window and both eyes still agree on the game pixel. The desktop rectangle keeps all four endpoints and accepts larger offsets during a turn.

- `Bridge` reads a known pattern through the hardware staging ring, including its clipped corners. `CameraAim` checks the first moving contact with parallax, incompatible samples and the expanded coordinate range.
- The simulator's `pointer-study`, `pointer-motion` and `pointer-restart` markers run matched virtual probes on the actual depth feed. They do not issue mouse events. After every 40 samples the moving probes start over. `tools/MeasureAim.py` rejects readings from an earlier run, matches by submission number, limits the comparison to recorded stereo time and checks the exact game pixel.
- In Lion’s Arch with 2480 × 2480 simulated eyes and a 36° horizontal sweep, nine moving probes had 117 restarts after warmup. A step exceeding the requested movement by over 0.5° occurred twice in 3,830 adjacent comparisons, versus 171 with the same mouse paths aiming from GW2’s camera. Both jumps were at the left edge. Stationary probes had zero steps above 0.5° in 3,989 comparisons. These controls use the same executable and scene.
- The displayed tip still differed from the nearest surface by more than 0.5° on 136 of 4,262 moving samples. A silver tip warns of depth disagreement. A wider, faster head turn can also take the desired point beyond the game rectangle. These measurements test motion and projection. A wearer still needs to check actual target selection and comfort.

## Turning during uneven game updates in 0.9.49.17

A right drag has three different measurements. The mouse supplies the requested turn, the avatar confirms how far GW2 has turned, and the headset sees a view between those steps. Keep the key decisions and the avatar heading separate from the preview. Allow the displayed heading to bridge a longer gap only once a sustained drag gets a response. Withdraw the extra range as responses age. A fresh, authorized stroke after an interruption starts without any old preview.

Both drag paths use the same game camera feedback checks. During a hitch GW2 can apply several pending deltas in one update, even directly after a small counter-steer. Check the direction against actual commands and the preceding measured step. Predict the arriving movement from earlier observations before considering it a takeover. A tentative fit has a tighter error allowance. Bound new requests while calibrating or when a single long update can exhaust the smoothed turn. The existing hard limits on total rotation, silent commands, pose age and loss of focus remain.

- `DisplayPan` includes shorter counter-steers and a tighter steering test on recorded frame timings. Run `StrafeTests.exe --sensitivity` for all 34,560 pairs. Each pair varies head motion with identical simulated mouse and A/D inputs. No changed avatar path or dropped grip in the extended run. All these inputs are in memory.
- Across 20 simulated timing profiles, the 95th percentile of visible steering error and the 95th percentile of changes in angular speed fell in every profile. For recorded timing at 80 Hz, steering error fell from 5.82° to 3.50°, speed changes from 37.37 to 17.18°/s, and pauses from 2.03% to 1.07%. The scene camera still lagged. Its 95th percentile alignment error against the moving view rose from 10.80° to 11.43° on that profile. Eleven profiles had more short pauses.
- In the live Lion’s Arch game with simulated 2480 × 2480 eyes, a programmed pan and a head sweep, the view paused on 0.66% of 754 moving pairs. The earlier 0.9.49.9 run measured 1.39% of 722. Steering error at the 95th percentile was 2.92° compared with 3.59°. Scene alignment error was 21.86° compared with 26.08°. Other rendering changes and different live scenery also affect this comparison. The longest moving-pair interval was 56.76 ms. This test exercises the render path with a stationary character. Physical grip, simultaneous strafing and Steam Frame presentation still need a wearer.

## Per-eye position rows in 0.9.49.16

Some opaque draws now send the eye projection directly to the original vertex program on the private rendering device. This saves an extra geometry stage on every eligible triangle. The renderer reads a program's layout once and accepts only an isolated sequence of four dot products with a point whose fourth component is exactly one. It checks the captured depth law, deduplicates packed ranges and writes a single buffer per view. The game device and shader bytecode stay unchanged.

Unrecognised programs, old scenery, skeletal pose updates, biased depth, glass and effects retain their existing paths. The same fallback covers missing D3D11.1 range support, the 2 MiB page limit or a failed upload. Reflection guides retain the original clip calculation. A trial applying the new path there changed the presence of depth at 932 and 745 pixels in two 2480² samples, mostly on edges.

In a same-frame comparison in Lion's Arch, 483 of 743 and 542 of 856 main draws used the direct route. Across both stereo pairs at 2480 × 2480, average worst-channel differences ranged from 0.016 to 0.032 on a 0–255 scale. Between 65 and 160 pixels per eye differed by more than 15. The largest contiguous group above that threshold was two pixels. This test compares two projection paths over identical inputs. It cannot establish that GW2 supplied every object.

After removing the comparison renders, a gentle turn with simulated head steering produced 1,804 eye images. Of 1,746 tracked transitions, none had a common shift over one pixel at the 620 × 620 tracking resolution. The 95th percentile shift was 0.080 pixels and the peak was 0.902 pixels. A timing-only repeat delivered 73.43 pairs/s after the first 1.2 seconds. Median GPU time for geometry on reused pairs was 1.42 ms, compared with 1.82 ms in the previous timing survey. The latter had the game camera still. Scene content and input differed.

The worst gap was 82.18 ms with 75.62 ms in the graphics driver flush. The 95th percentile gap was 19.56 ms. This still misses a 12.5 ms refresh budget. A physical Steam Frame check remains necessary.

### Busy texture copies

One regression test found a race on the CPU staging fallback when the shared lighting surface was occupied. Even after the GPU event, 48 of 4,000 forced fallback reads reported `DXGI_ERROR_WAS_STILL_DRAWING`. All returned correct data later. The forced fallback rate does not measure how often this happens in gameplay.

The game now checks those busy copies once more after other setup, with `DO_NOT_WAIT` on both attempts. It leaves successful maps and GPU tickets alone, then continues even if a texture is still unavailable. The offline test can wait for up to a second to check both aliases against the source. This also covers the smaller packets of short-lived effects.

## Stereo timing in 0.9.49.15

True VR Mode now looks up the nearest 16 light samples one row at a time. The four reads can proceed together. Surface checks, sample order and the fallback to a wider area stay in place. The sky and water survey runs once per measured scene. Each eye still looks up its own rays, refraction and reflections. A new depth or colour surface, camera, lens, session or change to the refraction pass invalidates the shared result.

A hardware replay of six 2480 × 2480 views from three recordings in Gendarran Fields and Lion's Arch produced identical output bytes with the grouped light samples. A narrower filter ran faster but lost visible detail and was discarded. The software renderer also checks that a ten-view head turn shares one survey and that surface, layer and session changes repeat it.

The table covers a stationary character in the live Steam game at the Mystic Forge in Lion's Arch. An 80 Hz simulated headset drove a gentle turn at 2480 × 2480 per eye. The first 1.2 seconds are excluded. The GPU columns show median milliseconds to draw both eyes. Updated pairs receive new scene data. Reused pairs still render from new head poses.

| Version | Pairs/s | 95th percentile gap | Longest gap | GPU reused | GPU updated |
| --- | ---: | ---: | ---: | ---: | ---: |
| 0.9.49.14 | 66.79 | 24.46 ms | 63.79 ms | 9.27 | 13.26 |
| Grouped light samples | 71.86 | 20.78 ms | 186.81 ms | 8.19 | 11.68 |
| Plus shared survey | 73.33 | 20.47 ms | 53.30 ms | 7.60 | 11.51 |

These are separate short runs with different players and effects. The first run also saved images. The last two focused on timing. The median survey cost on a reused pair fell from 0.612 ms to below 0.001 ms. The middle run spent 182 ms inside a Direct3D flush. In the last run one flush still took 48.5 ms. First use of a new graphics pipeline remains a source of stalls. Sustained 80 Hz and physical headset comfort remain unverified.

For a simulator capture containing `passes.tsv` and `series/01/pairs.tsv`, run `python tools/MeasurePasses.py <capture-folder>`. The report includes every submission gap, scene age, incomplete samples and sampled GPU timings by pass. GPU timestamps can include time waiting on other work. Normal headset builds omit these probes.

## Directional highlights in 0.9.49.14

In Fixed Mode the GW2 camera can travel around the character while the seated observer stays in place. A broad, bright patch swept across paving during a simple head turn. The game shaded that reflection correctly for its own camera. Copying it to VR made the light move as if the observer had changed position.

The capture now pairs the normal and gloss image with the exact light texture that the opaque materials consume. It checks the screen dimensions, projection, inverse camera basis and direction of the light. Only a small block of constants reaches the CPU for this calculation. The image travels through a keyed GPU surface. The game render targets stay untouched.

The private renderer predicts the directional component at the game camera and compares it to the observed fourth light channel. When the depth and light agree, it estimates the material response from the existing neutral pass, then recomputes the reflection for the middle of the VR eye pair. This runs once per adopted scene. Both eyes retain independent geometry. Unsupported layouts, absent evidence, incompatible depth and nearly coincident origins use the existing lighting. An individual material’s response is an estimate. The method needs a measurable highlight and cannot recover an entirely unseen one. It does not solve water, transparent effects or local light sources.

### Motion evidence

A stationary character in Lion’s Arch faced a plaza. The live game supplied the scene for an 80 Hz simulated headset with 2,480 × 2,480 pixels per eye. A mount passed through the view. To hold its moving shadow constant across the comparison, the private GPU replay used exactly the same two observations with the correction off and on. The comparison tracked 30,430 positions on the left-eye paving after removing the head rotation. Differences are absolute changes in 8-bit brightness between two angles, before the final display response.

| Same two observations | Mean change | Positions changing by more than 20 |
| --- | ---: | ---: |
| Previous lighting, replay | 17.67 | 11,366 |
| Directional update, replay | 5.17 | 2,055 |
| Directional update, live game | 5.23 | 2,064 |

The live run produced 872 pairs in 13.19 seconds. The 95th percentile of common image motion after subtracting head rotation was 0.086 pixels at 620 × 620. None of 1,676 tracked transitions exceeded one pixel. After the first 1.2 seconds the 95th percentile interval was 24.46 ms, with a 63.79 ms peak. The previous run measured 24.08 and 71.89 ms. The scenes had different players. Neither result proves smooth 80 Hz headset delivery. These measurements end before SteamVR, encoding and display.

The simulator’s optional `light-channels` marker alongside `motion-check`, `stages` and `skyline` exchanges the clean and after-pass previews for two raw BGRA images. Each `field.tsv` row starts with pose, source sequence, normals present, lens matched and correction dispatched. The remaining eight float4 values are the camera axes with lens and scale, directional light with gloss scale, light colour and three ambient coefficients. The playable add-on does not record those files.

### A delayed display worker

The final diagnostic image write held the display worker past a 1.5-second deadline. Capture 170 was published, 169 imported and 168 still displayed. The worker finished saving 23 ms after a retry had begun. A healthy contiguous queue in that state now shares the existing one-time GPU allowance, up to five seconds total. This changes neither the normal frame interval nor the timeout for an empty result, failed capture or stale map. Queue agreement, a missing intermediate capture and the hard deadline are covered by automated tests.

## Repeated scenery in 0.9.49.13

A tower near the Lion’s Arch plaza could lose its roof, then disappear against the sky during gentle turns. Its mesh was present in the desktop draw stream, with a different **number of placements**. The new [scenery logic](Scenery.md) follows stationary members individually. It adds missing rows to the current stereo draw and retires stale whole groups. It changes neither input nor camera distance.

A stationary live game ran a programmed head sweep with two 2,480 × 2,480 targets and an 80 Hz simulated runtime. Each trial lasted about 13 seconds. For two parts of that tower, the audit matched the same physical placement by its unchanged transform within each trial. The IDs are local to each recording.

| Observation | Previous behavior | Updated build |
| --- | ---: | ---: |
| Omitted source observations, first part | 15 | 13 |
| Omitted source observations, second part | 8 | 11 |
| Individual rows restored | 0 | 24 |
| Restored rows that were already present | 0 | 0 |
| Left-eye samples with a bright sky gap in the tracked roof region | 5 / 750 | 0 / 756 |
| Stereo pairs per second after 1.2 s | 65.9 | 66.4 |
| 95th percentile time between pairs | 24.3 ms | 23.8 ms |
| Longest interval | 59.4 ms | 76.5 ms |

The brightness check uses a 21 × 26 region at quarter resolution rotated back to a steady left-eye view. It counts mean luma above 137 when the entire region is in view after 1.2 s. A passing mount briefly obscured the tower in the second run. This check only detects bright holes at this location. The second run also measured shared image drift of 0.079 pixels at the 95th percentile and 0.197 pixels at peak over 1,632 adjacent eye transitions after 500 ms. Local motion, moving lighting, long frames, physical input, streaming and compositor behavior require separate checks. The two sessions had different crowds. The comparison cannot establish a speed gain or a fix for every building.

To repeat the numeric placement audit with a local frame-audit build, add an empty `instance-study` marker alongside `motion-check`, `gentle`, `motion-survey` and `steady-images`. The extra files are capped and disabled in the playable build. `groups.bin` uses the [64-byte record](../tests/InstanceAudit.h) for source observations. In `placements.tsv`, five columns give scene, observed rows, additions, additional indices and expanded draws. Three columns identify scene, draw and added row ID. Match the row ID to the bytes ID in the same recording. `disable-groups` turns off individual restoration for a local comparison.

[MeasureChanges.py](../tools/MeasureChanges.py) reads the same motion trial as [MeasureJitter.py](../tools/MeasureJitter.py). Install the optional NumPy and OpenCV Python packages. Use `python tools/MeasureChanges.py <take> --events changes.tsv` with the folder containing `steady.bin`. It aligns the end of one scene with the start of the next, using headset-only rotation and each eye's actual lens. It ranks changed neighborhoods on a common 620 × 620 grid for the standard 2,480 trial. The shared score allows four grid pixels of horizontal or vertical disparity. The individual results include areas visible in only one eye. The `--every` flag includes frames between scene updates.

A local change is a review candidate. A moving creature, a real shadow, parallax or an animation can also cause one. In the repeat session, a passing mount and its moving shadow appeared in the list alongside the recurring ground brightness change. There was more visible change overall in this busier recording (1.48% of shared pixels compared with 0.46%). Use the recorded pair numbers, locations and source draws to check the cause before attributing a difference to an intervention.

## Moving pointer in 0.9.49.12

Fixed Mode uses the seat's offset from the avatar as the origin of the pointer. A physical mouse move changes the direction in the original projection. A delayed depth sample refines the distance along that direction using the mouse and camera that produced the sample. This keeps a step from a roof to the sky from steering the tip sideways. The correction still requires a compatible camera and a recent depth sample. There is one asynchronous texel read per game frame. Orbit mode keeps the earlier projection.

In a live Lion’s Arch session, an 80 Hz simulated headset swept through 36°. The frame audit measured the same nine moving probes with and without the seat adjustment on the same desktop scenes. The probes issue no game input. Only samples available for both methods count. A jump means the tip moved more than 0.5° beyond the maximum angular movement requested by the mouse on consecutive samples. The comparison includes horizontal strokes of up to 108 client pixels each way.

| Paired observation | Previous projection | Seat projection |
| --- | ---: | ---: |
| Unexpected jumps over 3,261 steps | 95 | 0 |
| Largest excess step | 6.79° | 0.04° |
| Difference from live surface exceeding 0.5° over 4,020 picks | 63 | 229 |

The second measurement matters when clicking through a crowd. The wedge and the hover coordinate used the same desktop pixel in every measured sample. Two different depths at that pixel can be degrees apart when viewed from the VR seat. The old method often snapped straight to the new surface. The new one can point behind an obstruction. Silver warns of depth uncertainty. Neither a matching pixel nor a matching depth establishes which target the game will select. This test covers the central part of GW2’s image, with the player stationary. A separate walking simulation checked 2,694 moving picks with depth delays of one to three frames.

To reproduce, enable `pointer-study` and `pointer-motion` on a stationary Fixed Mode run of the frame audit with a gentle sweep. Run `python tools/MeasureAim.py <audit-directory>` with NumPy. The audit also retains the original nine stationary probes. The playable DLL has no such probes.

## Left drag and headset movement in 0.9.49.11

A physical left drag used to pause headset steering until the button came up. The game now keeps the original click and horizontal movement. Once GW2 hides the cursor and confirms a drag, the observer uses the measured mouse travel at a sensitivity held constant for this press. A separate camera calculation accounts for those counts and adds corrections for the headset. If the first gesture has no measured sensitivity and the headset is level and still, it starts as an ordinary GW2 drag.

The camera can only receive this extra movement during the original physical press. Receipt checks include the press identifier, age, focus, tracked pose, capture and other buttons. Left dragging never requests a character turn. Both-button movement stays with the game. This feature uses **Keep left and right drags level**. It works with either value of **Strafe with independent head look**.

### Display replay

The in-memory LeftDrag test compares identical mouse and strafe input with a still headset and with a ±40° horizontal sweep and vertical movement. It follows the desk angle through the display tracker and measures the direction of the scene available at that instant. The input handlers and observer are the production code. This test simulates GW2's camera response and the headset. Each timing profile has 6,084 display samples with head motion.

| 95th-percentile yaw error | 0.9.49.10 | 0.9.49.11 |
| --- | ---: | ---: |
| 60 Hz game, 80 Hz display | 43.49° | 6.17° |
| Recorded game timing | 42.92° | 5.66° |
| Uneven timing, exponential smoothing | 43.04° | 6.94° |
| Uneven timing, longer scene preparation | 45.03° | 9.64° |

Across all four profiles, switching from a still head to a moving head changed the mouse-controlled heading by less than 0.05°. The test also exercises 1,620 combinations of mouse gain, frame rates, capture delays, fast sweeps and tracking loss. An interruption test verifies that old corrections expire and cannot be applied to a later press. The measured direction alone cannot establish object visibility. A real player still needs to assess comfort, clicks and control feel.

### Optional pointer depth recording

Only the frame audit build recognizes `pointer-study` and `pointer-planes` together. It copies every other row and column of game depth at 1440p using three staging slots and skips busy slots. The resulting `pointer-planes.bin` is limited to 2.4 GB. Each little-endian record starts with five unsigned 32-bit words (0x31525047, source serial, width, height and step), then the far distance in metres as a float and a row-major array of normalized 32-bit float depths. Use integer division by step to get both stored dimensions. Match the serial to `id` in `mouse-rays.tsv`. This optional capture can affect timing and must stay off for performance comparisons.

## Drag recovery in 0.9.49.10

A hitch could leave the view facing the wrong way even after tracking resumed. The controller now accounts for a turn the game reports late. During a tracking break it stops the key immediately and accepts only measured travel consistent with a recent turn in that direction, for up to two further game samples. Focus loss, menus, a new map and native mouse control discard the pending response.

A right press arriving just after a long frame can remain eligible for split steering for up to 260 ms from the last permission check. Command permission still expires after 110 ms. An explicit loss of permission ends both paths immediately. A fresh pose, a verified hidden game cursor and a current hold are required before steering. If the first drag move failed to hide the cursor, the add-on can repeat its endpoint twice within the same press.

The offline DragRecovery test replays 4,608 combinations of irregular frame timing, tracking loss, release timing, wheel use, delayed movement and camera capture. It alternates A and D through the real handlers with mocked window and game input. The comparison counts the VR steering route only. A missed split press can still go to GW2's native handling.

| Measurement | 0.9.49.9 | 0.9.49.10 |
| --- | ---: | ---: |
| Press after 96–242 ms frame, split path accepted | 144 / 576 | 576 / 576 |
| Released while tracking paused, final error above 0.1° | 220 / 576 | 0 / 576 |
| Largest final error in that release test | 19.2° | < 0.001° |
| Frame gap during a turn, final error above 0.1° | 40 / 576 | 0 / 576 |
| First turn after a simulated 96–242 ms refusal, p95 | 476 ms | 340 ms |
| Normal turn after a wheel scroll, p95 | 47 ms | 47 ms |

The 215,192-sample display replay retained its previous p95 change in pan speed of 27.93°/s. None of these input tests sends controls to a real client. Headset comfort still needs human confirmation.

### Slow frame investigation

The diagnostic renderer now times the end of drawing, the Direct3D flush and the return to the simulated runtime separately. In one Lion's Arch pan, five long submissions coincided with 45–56 ms spent in the flush call. In six recordings, all 24 measured mid-run submission gaps above 22 ms occurred on the first presentation of an updated scene. A separate instrumented trial isolated long stalls on the first use of particular shader and input combinations. These observations leave other sources of latency open.

An experimental shader variant for dynamic meshes increased slow frames. It was removed. Production builds do not contain the diagnostic file writer or that experiment.

## Turning and walking in 0.9.49.9

Right-drag steering issues turn keys at the same times as before. The visible observer can move through part of the next turn as soon as GW2 captures the drag. The horizontal mouse stroke supplies that motion. Each reported turn consumes the corresponding angle, with the remaining preview limited to 4.8°. The preview settles back to the confirmed direction after a stop. The camera controller aims between those headings during the handoff and continues measuring how GW2 responds as frame intervals vary. The feedback that steers the character never includes the preview or the headset angle.

Each presentation copies the current avatar position into the same timeline as the game camera. This also happens when the previous textures are still in use. Fixed Mode can now move between scenery updates. Interpolation starts at the point already reached if the next packet arrives early. It leaves the source camera, captured animation, eye poses and pointer pixel intact. The camera retires its history on tracking cuts, teleports and generation changes.

The Strafe, DisplayPan and PresentedCamera simulations pair identical movement inputs with moving and stationary headsets. All 4,320 holds in DisplayPan reached the controller without a retry or a changed character path. The separate 80 Hz walking test uses a 4.95 m/s peak strafe and 16 Hz scene delivery. Following each new position at 60 Hz reduced the largest position error from 0.497 to 0.082 m. The repeated-sample and 30 Hz cases stayed below 0.17 m. These are software tests.

Use the motion check in Fixed Mode with the observer pan enabled. Leave the `physical` file absent. [MeasureStability.py](../tools/MeasureStability.py) takes the resulting `series/01` folder and `--pan`. A moving pair lies between 1.6 and 11.9 seconds. Still means less than 0.01° of desk rotation since the preceding pair. The target is the requested stroke at pair time. Speed change is the absolute difference between consecutive angular speeds. The lateral sway is intentional.

| Lion’s Arch, 2,480 × 2,480 per eye | 0.9.49.8 | 0.9.49.9 |
| --- | ---: | ---: |
| Stereo pairs during motion | 730 | 722 |
| Still intervals during the pan | 72.88% | 1.39% |
| Speed change, 95th percentile | 232.06°/s | 58.36°/s |
| Error from requested pan, 95th percentile | 5.24° | 3.59° |
| Final heading error | 0° | 0° |
| Freshest GW2 camera axis error, 95th percentile | 11.38° | 11.45° |
| Delivered scene axis error, 95th percentile | 20.92° | 26.08° |
| Delivered scene age, 95th percentile | 219 ms | 250 ms |
| Longest mid-pan interval | 65 ms | 102 ms |

Both recordings used the live Steam game with simulated head turns, lean and a synthetic desk pan. The avatar stood still. The synthetic turn never issues a movement key. The game supplied different characters and workloads in each take. Turns were smoother, but the second take had older scenery and some long frames. These recordings cannot establish physical mouse responsiveness, headset latency or visual comfort.

## A stable cursor in 0.9.49.8

In Fixed Mode the desktop camera can be several metres away from the headset. When it moves, a foreground object can cross a stationary aim point. The old tip jumped to that new depth even though the mouse had not moved. One live probe changed by almost six degrees.

Each depth read now carries its original camera, lens, client coordinate and mouse position. The game and stereo pointer use the same mapped pixel. While stationary, the pointer keeps the original point at subpixel precision inside that pixel. Motion of the mouse, walking away, a zoom change or a discontinuous camera releases it. A small delay in a depth read need not release it. The marker turns silver if current depth and the held point disagree. The current game view still determines hits. Clicking through an obstruction is impossible.

Run the simulator with the usual gentle turn and physical flags plus `pointer-study`. [MeasureAim.py](../tools/MeasureAim.py) takes the audit folder containing `mouse-rays.tsv` and `series/01/pairs.tsv`. Nine imaginary stationary cursors share the game's linear depth and run through the production pick code. They send no control input. The tool matches each completed read to its submission and checks the client pixel before measuring world direction from the stationary seat. The first 700 ms are excluded. Missed depth reads do not count as successful transitions.

| Lion’s Arch, 36° simulated sweep | Adjacent samples | Jumps above 0.5° |
| --- | ---: | ---: |
| Original live depth | 3,653 | 137 |
| Held contact with original edge limits | 3,663 | 21 |
| Final contact with wider edge correction | 3,730 | 0 |
| Current depth at those same final pixels | 3,730 | 147 |

The last two rows use the same take. The largest final step was 0.0031° or less. The finished eye images also stayed within 0.174 pixels of estimated common motion error across 1,620 transitions. The probe measures placement from the recorded rays. A separate D3D test draws the actual wedge in both eyes while a foreground object passes. Neither result measures which entity GW2 selects on a physical mouse click, compositor latency or headset comfort.

## Keeping the world steady in 0.9.49.7

A stationary character in Lion’s Arch showed two separate jumps. The camera accompanying a scene sometimes described a different instant from the one used to draw it. A second mismatch could occur when animation data reached the previous scene just before the new one was ready. [Scene registration](Scenery.md#what-prevents-a-jump) now checks both paths. The fix leaves the headset pose untouched.

With the native wheel target at 15.24 m, Fixed Mode moved from 7.41 m behind and 7.58 m above the avatar origin to 8.45 m behind and 8.36 m above it. The game’s field of view, seat clearance and eye optics affect these figures. Orbit mode still uses the native camera.

### Motion in the rendered image

Live GW2 supplied both eyes in Lion’s Arch. A simulated 80 Hz headset requested 2480 × 2480 per eye. The character stayed still. The gentle path used repeated 5°, 10° and 18° head turns. The full turn paused at 180° and crossed the signed yaw boundary on the way back. Each run lasted about 13.2 s. Separate launches can have different players, camera reports and timing.

| Run | Eye transitions | Over 1 px | Shared p95 | Shared p99 | Largest shared step |
| --- | ---: | ---: | ---: | ---: | ---: |
| Gentle, 0.9.49.6 | 1,588 | 124 | 3.09 | 16.05 | 50.16 |
| Gentle, faster poses disabled during diagnosis | 1,682 | 107 | 2.30 | 14.02 | 25.82 |
| Gentle, angle and scale correction on full scenes only | 1,678 | 0 | 0.18 | 0.53 | 0.81 |
| Gentle, both corrections | 1,668 | 0 | 0.09 | 0.11 | 0.39 |
| Full turn, earlier 7° gate | 1,636 | 4 | 0.08 | 0.12 | 109.41 |
| Full turn, wider gate with scale and pivot checks | 1,534 | 0 | 0.09 | 0.13 | 0.36 |

The local check exposed a problem the shared metric missed. Between full scenery updates, the worst frame’s 90th percentile point motion reached 32.30 px during the scene-only fix. It was 0.66 px in the next gentle test. On the full turn, a separate [depth comparison](../tools/VisibilityAudit.py) checked 201,358 current-view points across the two eyes. It found 91 depth gaps, none opening into empty space. Points visible only from a neighbouring camera still showed holes. New content, effects, changes of detail and off-axis visibility remain separate problems.

All numbers above come from development runs. The gentle run preceded widening the rotation gate. The full-turn run included depth capture. The runtime requested a retry as the simulator finished writing the capture. All 12 snapshots and both eye traces were saved. Capture overhead affects pacing. These are image measurements before the compositor, with no measurements of physical tracking, display latency, encoding or network quality. A particular moving object or an edge can still jump in a frame with a low median.

### Reproducing the motion measurement

Use the separate frame audit with `motion-check`, `gentle`, `steady-images` and a `series/01` take containing `ready`, `fixed` and `physical`. The physical flag disables the simulated lateral translation. Keep the character still. For a full turn replace `gentle` with `revolution`, `visibility` and `stages`. Optional `motion-survey` writes aggregate matrix and animation comparisons. Optional `disable-poses` isolates the scene path. None of these flags affect the player DLL.

[StabilityTrace](../tests/StabilityTrace.h) copies the green channel of each finished eye at one quarter the width and height. A bounded ring skips a busy slot and records misses. The binary trace is capped at 2,400 images, about 880 MiB for 2480-square eyes. Stage images require separate space. Keep these game images local.

With NumPy and opencv-python-headless installed, run the following from the checkout, substituting your take folder.

```powershell
python tools/MeasureJitter.py path/to/series/01 --tsv motion.tsv --max-slide-px 1
```

[MeasureJitter](../tools/MeasureJitter.py) predicts the new pixel of each corner from the requested head angles and the individual lens tangents. It tracks corners forward and back and subtracts that prediction. It reports estimated full-size pixels. The shared step is the length of the median residual vector across corners in one eye. The local numbers include animation, shading changes and small parallax from the eye offset. The report splits scene changes from reuses and gives the median, p95, p99 and peak. It omits the first 500 ms, never bridges a missing frame and flags samples with fewer than 24 tracks. The optional threshold fails if images are missing, transitions lack enough evidence or a shared step exceeds the limit.

## Independent character updates in 0.9.49.6

In Gendarran Fields, a live Steam game supplied the scene to an 80 Hz simulated headset at 2480 × 2480 per eye. The simulator moved the headset through a sequence of turns. All 993 recorded pairs agreed on their pose, scene and aggregate refreshed draw counts. The measurement below excludes the first five scenes, leaving 967 pairs over 12.812 seconds.

| Measurement | Observed |
| --- | ---: |
| Stereo submissions per second | 75.40 |
| Complete scene changes per second | 23.65 |
| Distinct skeletal pose samples per second across the scene | 45.89 |
| Skeletal draws using a refreshed pose | 81.0% |
| Median source age at pair time, full scene / latest skeletal sample | 63 / 31 ms |
| Regressions in the shared pose sequence | 0 |
| Eligible mesh bytes skipped over 311 captures | 90.4% |
| Mean eligible mesh traffic skipped per capture | 11.31 MiB |

The [timing guide](Animation.md) explains how to reproduce the measurements. The transfer fraction applies only to eligible immutable vertex and index data. Every full scene still performs visibility and material work. A representative recording from this development cycle cannot establish a frame rate for a particular character, map or headset. A later change lets a completed query remain queued until the matching scene’s pose anchors become available. The numbers above precede that change.

The windmill previously contributed a live sail assembly and three historical copies. With the new motion checks the sampled moving sails and carried equipment received no permission to persist. The nearby building still qualified. Future materials and different attachment transforms remain open cases. The release also warms verified shader links for reuse and reports the range of predicted display periods. Mouse steering, controller mapping and the HUD are unchanged in this release.

## Scenery and head turns in 0.9.49.5

**True VR Mode keeps characters live.** If GW2 stops drawing a player or mount, the new scenery catalog does not try to keep their last pose. It can reuse a verified stationary prop when it slips outside the desktop view during a small turn. Both eyes draw that prop from the current headset pose. There is no extra toggle or manual sweep.

GW2 still controls what reaches Direct3D. A first look into an unseen area can expose a gap. Skinned models, effects and moving objects can disappear at the boundary. The renderer does not have a list of game entities or a reliable owner for every accessory. An object destroyed while off-screen could briefly remain until the next observation or expiry. The [scenery notes](Scenery.md) describe those limits and the tests.

In **Fixed Mode**, the wheel reaches farther back and higher up at the long end of the game orbit. In one recorded 14.85 m orbit with the Steam Frame lens, the calculated position went from 4.18 m behind and 4.99 m high to 7.20 m behind and 7.41 m high. A wall, a smaller orbit or a different lens can limit the result. A confirmed obstruction is held through transient gaps in the depth probe.

The camera now checks the captured viewpoint against rigid geometry before drawing either eye. The check is conditional. A disagreement between unrelated landmarks leaves the supplied camera alone. The solid surface renderer also compares older geometry against fresh depth to reduce switching between two versions of one surface.

The tests include a moving actor in a wider stereo scene, a removed prop, a stuck source frame, two nearly coincident versions of one surface, scroll zoom and simulated head turns. The recorded image measurements use earlier game recordings. A fresh play session is needed to measure coverage and comfort on a headset.

## Wheel zoom and newly visible objects in 0.9.49.4

In **Fixed Mode**, scroll over the world. Distance comes from the measured GW2 orbit after a scroll. Height adjusts automatically to fit the camera and headset. The old distance and height sliders and the zoom selector have been removed. Earlier configuration files are still readable. The Nexus log reports the measured game distance, accepted zoom, fitted position and counts of scroll frames.

An earlier version multiplied changes in distance relative to the first view. A temporary close-up could leave little range even after scrolling out. The new calculation starts from the current absolute distance and fits the horizontal and vertical offsets together. Offline tests check a clipped start, 100 return trips, 720 pivots and 3,002 measurements along two zoom paths. A separate test uses simulated OpenXR swapchains and checks that both eye images change on scroll.

Some new objects used to wait for three independently verifiable draws to appear together. After the initial scene establishes a shared camera, a single new solid draw can now qualify. Its projected vertices, depth calibration and independently sampled scene depth must agree. New objects do not redefine that camera. Sampling stays bounded. The renderer still needs GW2 to submit the geometry and the checks can reject small or occluded objects.

The observations below are from earlier builds. The new wheel path and admission rule still need a live headset check, including head turns at the Mystic Forge.

## Camera and scenery in earlier builds

The seat uses the actual OpenXR lens bounds and independently tracks the game camera. In Fixed Mode, looking around retains the calibrated distance unless the user zooms or the add-on finds an obstruction on the path from the avatar to the seat. An obstruction on the separate desktop camera path should no longer move the VR seat. Recheck on stairs and against a wall.

A full turn exposed a problem in the three saved views. A newly saved view could be too close to use, while two older views faced away from the player. The renderer now considers which directions along the current view boundary each saved camera actually covers. The number of views, geometry budget, avatar mask and age limits stay in place.

The development build ran against the live game with simulated OpenXR poses and two asymmetric 2480 × 2480 eye images. Both turns covered 360° of yaw and about 26° of pitch in Gendarran Fields. Results describe the simulator and this location.

* On one turn, a distant ridge had 597 missing samples in the outer left eye. With the new selection policy, the mesh pass matched 567 depths, found nearer surfaces at 28 and disagreed at two. No sample remained clear. A wider comparison across the same 2,006 distant points seen in earlier views reduced empty depth from 196 to 11.
* The two runs produced 991 and 990 pairs in about 13.2 seconds each. They showed 334 and 327 distinct world captures. The 95th percentile age of the world geometry was 94 ms. Neither the number of pairs nor alignment of the camera axes proves smooth headset display or complete content.
* Steam Frame’s measured outer image bounds spanned roughly 119° horizontally and 110° vertically. The game supplied roughly 102° × 70°. Even at maximum desktop field of view, there are parts of these eye images for which the game has supplied no geometry. Screen bounds and the wearer’s actual visible field also differ.

## Light and materials

The first comparisons found a second silhouette projected onto the sky and bright stripes where short patches of light hit sloping ground. The renderer separates far-plane draws from finite surfaces, checks receiver depth from both directions and reduces reliance on local illumination samples seen almost edge-on. A synthetic ground test reduced a peak local error of 113 levels to zero while preserving a real shadow. In a recorded grass scene there were fewer large brightness disagreements but more moderate ones. Flicker remains under review.

### Scene colour during transparent draws

A late refraction draw at the Mystic Forge was replacing the luminous pool with the image from before the glow. The game refreshed the same texture between groups of effects. Reusing one background all the way through the pass also left the floating crystal dark.

The renderer now samples eight scanlines of the actual input to identify changes, maps one staging texture without waiting, and carries a version number into the ordered draw list. Each eye builds its own background at the first draw that reads the new version. It preserves the scene image across intervening draws until the game changes that input. Opaque water has its own earlier input. There are no tests for map, item, mesh size or shader ID in this decision.

In a sampled left-eye trace, 1,391 changed pixels in the pool draw returned to the exact pre-pass colour. With the new ordering, the same draw no longer erased the pool. The total for **all** background readers in the trace went from 1,567 resets to zero in Fixed Mode. A second comparison in Orbit mode went from 28 to zero. Both eyes showed the bright pool and crystal. Foreground foliage, players and the time of day varied between runs. These counts cover 16 scanlines per trace, and a reset by itself can be legitimate.

Each pass probes at most 127 readers and uses a staging allocation of at most 16 MiB. It retains up to four background versions, including the last observed change. Very small changes can miss every row and GPU pressure can invalidate a measurement. The fallback uses the earlier eye image. This approach still needs testing with other refractive effects and rapid action. See the [developer notes](Development.md) to repeat the comparison.

### Soft particles and refraction

Some effects faded out even with a correct draw order. Their pixel shaders read the distance to the wall or ground and compared it with the distance of the effect. The vertex data kept the game camera’s distance while the texture reported the eye’s. Those viewpoints were over 13 m apart in one capture.

The late pass now reconstructs the position of the surface seen by each eye along the game camera’s forward axis. It uses that eye’s actual projection, depth and pose. A clear pixel stays clear. The test for whether an object is in front of another still uses the eye’s own depth buffer. The earlier water pass is separate.

The audit rendered the same left-eye pose twice, changing only the distance input. During a turn, all 127 draws were identical and in the same order. Two refractive draws at the Forge changed 285 and 306 sample locations instead of zero. A particle draw around the character changed 1,342 instead of zero. A second test at the end of a shorter sweep replayed 117 draws. In each pair ten depth-reading draws that had no visible contribution now affected at least one sample. No active draw lost all its samples. Counts use 16 rows and a difference above eight in any RGB channel. They do not establish that every added pixel was appropriate.

The second view also showed an overlapping player missing from the mesh pass. Only parts of that character were visible in the depth recovery pass. That issue is independent of the particle input.

### Earlier transparency work

A faint copy of a transparent object could stay on the sky, ground or wall behind it after the viewer moved. The receiver behind the object lost a brightness correction that nearby clear pixels kept. The correction now comes from clear samples in the same game frame. A small GPU lookup table stores separate responses for sky and solid surfaces. Its inputs contain no object names, shader IDs or screen positions. The real foreground stays on its own depth. The sky cache also measures the age of neighboring observations so a cloud bank is less likely to end in a hard rectangle.

**What the comparison measures.** For each affected sky pixel, find other clear sky pixels of identical RGB before effects in that frame. Compare the reconstructed sky with the typical final color of those pixels. Exclude ambiguous or unsupported colors. Across 12 saved views, 476,997 of 481,960 affected pixels had controls. The count with a difference of over eight levels in any 8-bit channel dropped from 473,640 to six. Ten views needed the original display transform refitted from the saved game buffers. In a new simulated-headset run in Gendarran Fields, one of 136,563 matched pixels in the upward view exceeded eight levels. The last pair of that run exceeded the staging budget and was excluded. This measures background brightness. It cannot establish which objects were drawn, whether all particles appeared, or whether a player saw a particular artifact.

**Optional developer evidence.** No images are recorded in a standard installation. A local draw journal with a third line of `scene-pairs` also accepts a one-time request in its output directory. Write `pair` or `up` to `geometry.once` to request an in-game True VR Mode pair or wait for the camera to look up. A request expires after 30 seconds. The source is pre-HUD game color, source depth, available intermediate passes and both final game eyes before the cursor. One request can stage up to 384 MiB. There are at most eight requests per run. A capture may hitch. Treat the `complete` receipt as required. No data leaves the PC.

## Changes in 0.9.49.2

* Geometry can follow a valid tracked head pose while SteamVR is showing the game but has yet to grant OpenXR input focus. GW2 must have Windows focus. A hidden VR session, missing tracking or a stale pose stops camera steering. OpenXR controller actions are not used for this.
* This build introduced a camera fit based on measured position, view angles and zoom. Version 0.9.49.4 supersedes the controls described in early builds.
* In Geometry the pointer tip and border use the same depth, even after a hit on the sky. The heel turns inward near an edge. GW2 still controls what can be clicked.

The automated comparison evaluated 25,920 eye positions across a full turn with aligned game and headset directions. At 5 m the measured fraction of sample rays inside the game view increased from 51.4% to 96.6%. This checks projection math. The result cannot count objects the engine omitted, predict lag, or guarantee that peripheral scenery is complete. A simulated OpenXR test also checks delayed focus, loss of visibility and recovery. The prior live observations below predate these three changes.

## What to look for

* Select **Fixed Mode** and scroll over the world. At an arch or wall the renderer checks for solid surfaces between the character and the requested camera position. It draws closer when blocked and eases back when clear. The test uses a small depth pass of nearby static geometry. It can miss objects that GW2 never submitted. Orbit mode follows the game camera.
* Look through bursts of particles and at lit scenery as you turn. Repeated material masks now share a texture copy within the same pass. Native materials can reuse the matching shadow comparison texture. Camera-sized scene depth is excluded. Supporting these inputs does not guarantee every effect has the right color, shape or timing.
* Over water, watch the reflected bank as you turn. The reflection and lighting changes were checked with recorded game scenes. Physical headset motion remains a separate check.
* Right-drag still steers while the headset can turn independently. A/D must be bound to strafe and the arrow keys to turn. The system now uses measured scene age to predict the heading. Rapid turns can still expose scenery outside the latest game view.
* True VR Mode can still show a fixed panel during startup, loading and the full map. A new instance requires calibration. A brief glow at the pointer edge is intentional. The Geometry HUD is deferred.

## Earlier live evidence for 0.9.49.1

The game ran in the Heart of the Mists. A separate instrumented target with a simulated OpenXR display used the same renderer at 2480 × 2480 pixels per eye. The subject stood still while the simulated head looked around. The comparison used two runs with different player activity. Each row identifies a shader family observed in the scene. No family identifier is used to choose how to render content.

| Material input | Earlier run, both eyes / resolved | Updated run, both eyes / resolved |
| --- | ---: | ---: |
| Particle mask | 19,869 / 39,579 | 36,568 / 37,151 |
| Shadow comparison texture | 0 / 3,535 | 3,819 / 3,897 |

These are draw submissions. A fragment can be clipped, occluded or visually wrong. A fleeting effect can occur between world captures. The new run recorded 700 stereo pairs and 202 distinct scene numbers in 13.22 seconds. Median sampled scene age was 109 ms. The previous run recorded 741 pairs and 215 scene numbers with a 94 ms median. The new run had two long stalls during the first second. The result does not establish SteamVR display timing, 80 Hz performance or full rendering parity. The experimental two-slot capture path is excluded.

## Optional local observation

The release contains the observer, disabled in the absence of `observe-world.txt` next to the settings file. For an existing local study the first line points to an absolute directory reserved for this journal. The second line `desktop` includes desktop material families in addition to stereo evidence. Remove that marker while the game is closed to disable observation. The ring has eight 16 MiB files, with no game screenshots or player chat. The separate development capture target produces the stereo images and is excluded from the playable build.

The source package includes `tools/RenderLedger.py`. Run it with a journal folder and `--out` pointing to a separate reports directory. An optional `--archive` path retains deduplicated observations in a SQLite file. Keep that archive separate from the ring. Compare desktop draws, staging, material preparation and both-eye submissions. Only a matching camera and image comparison can establish visual fidelity. Unobserved shader families still need visual confirmation.
