# Measuring game capture

This branch is for local rehearsals. `GW2VRDesk.dll` emulates a headset and never connects to an OpenXR runtime. Keep a verified copy of the headset add-on before swapping it for a test. Restore it with the game closed after the session. The game directory, shader cache and per-user settings must refer to the same installation on both sides of the comparison.

## Which data moves when GW2 supplies a new world?

The control file lives at `%LOCALAPPDATA%\GW2VR\DeskRig\control.txt` unless `GW2VR_RIG_DIR` is set for the game. Use `flag copy-census 1` during a short sample and `flag copy-census 0` afterward. The flag defaults to off, applies from the next game picture and exists only on the rig branch. Keep it off for comparisons of different presentation orders.

The recorder counts nominal source bytes and D3D copy calls on the game thread using the sizes already known to the capture code. It issues no extra GPU commands. Each set of totals travels with the existing GPU timestamp queries from the same game picture. The report drops pictures missing either the linear depth or surface end mark, disjoint timestamps and skipped renders. This can bias the sample when the GPU is far behind. Check the ordinary card and missed-picture counters alongside it.

```text
python tools/measure/copies.py PATH_TO_LOG
```

- **Captured** means a picture armed for a new world. **Full** is an ordinary game picture drawing the world without a new world capture. Both may include animation copies.
- Each family has four integers giving total copy count, total bytes, copy count between linear depth and the end of the surfaces, and bytes in that interval. The reader weights each window by the number of pictures it describes.
- The measured paths include constants, geometry pages, streamed vertices, particle vertices and indices, materials and mip levels, shared colour, depth and lighting. Block compression is counted at block size. An atlas transfer through three intermediate copies counts three times. Counts exclude the original game's own operations, CPU reads, presentation, eye-side imports, texture allocations and unrelated add-ons.
- A payload measures what was requested. The driver may compress, pad, cache, defer or stall. The time span also includes scheduling and other GPU work. Test one proposed change at a time under matching load, position, zoom, head motion and eye size. Check both eyes and the original game before claiming an improvement.

## Checking an order change visually

Use one local rig session per folder. With GW2 in front and external panes closed, set `scale 25`, `flag late-alternate 1` and `order-snaps 1`. Keep the head and movement still around a few minute boundaries. The desk rig saves stereo JPEGs within 175 ms on either side of each minute of visible gameplay. A HUD may be visible. It skips background and open external panes for these automatic samples. The file `out/pairs.txt` identifies the submitted frame, world, head pose, size, block time and how many eyes actually acquired late. For timings, run separately with `order-snaps 0`.

```text
python tools/measure/headset/boundary.py PATH_TO_OUT
```

Review per-eye brightness changes and edge energy against adjacent pairs at the same size. A new scene is compared with other scene changes. The reader flags missing frames, head movement and mixed orders. Images are compressed and the scene keeps animating. Inspect captures around outliers and do not count a skipped crossing as a success. Disable both controls after testing. The headset add-on contains no such image recorder.

## Local diagnostics

The rig creates a fresh `diagnostics/<UTC time>-<pid>` directory inside its own root per launch. Existing runs are never reopened for output. A collision creates a separate directory. A failed directory creation disables those files. Keep recordings, player data and game captures off the public repository.

* `flag rig-detail 1` enables the old per-draw lighting, camera fit and producer logs. They can affect frame time. Leave them off in a comparison.
* `flag cast-trace 1` enables the local position trace near a cast, off by default. The optional `castframes.txt` input now belongs in the rig root.
* Explicit outline, reference, light and sky dumps use the session's `outline`, `light` and `skydump` subdirectories. Like exact recordings, they can use significant space.

## Scene stalls

`flag scene-times 1` enables paired clocks until `flag scene-times 0`. Run `python tools/measure/spans.py PATH_TO_DIAGNOSTIC_DIRECTORY` after the session. The rig worker writes `builders.csv` and `pairs.csv` with up to 120,000 records each. No file writes on the two rendering threads. Both tables use the same monotonic millisecond clock. The reader rejects dropped data and skips gaps, maps and changes of generation. It requires ordinary True VR Mode with the separate head thread off.

The build table includes only finished builds. Program time includes layout preparation, lookup and shader creation. Flush and acquisition are part of recording both eyes. These times overlap. A slow submission may overlap a build without having been caused by it. Use the actual interval, compare against steady intervals, and verify changes in a second run. GPU timestamp results arrive later and belong to a different picture.

## Optional attended movement check

The standalone rig can use a separate Nexus panel for a short straight or sideways sample. Build the optional `GW2VRWalkPanel` target explicitly. Keep it outside the installer. With the game closed, save the Nexus add-on configuration, then place the panel DLL in the Nexus add-ons folder alongside a standalone test rig installation. Remove that DLL after the test and restore the saved configuration. A normal headset build has no handshake for this panel.

The panel only accepts a click during an exact capture. Check the path first. A click invokes one existing Nexus movement binding for 0.5 or 1.2 seconds. A recording cannot request movement. The panel requires a recent, focused, stationary player on foot in Lion's Arch, outside combat and menus, and an available binding. A rejected or unbound control cannot be counted as walking. Verify displacement with the recorded avatar positions.

## Recording a motion sequence

See the [measurement guide](../../tools/measure/README.md) for recording commands and analysis. The status file reports outstanding frames and the number saved. A short count means some submissions were lost. Exact takes wait for all issued copies to retire before the next take can start. Stopping a session ends its take. A completed text index appears only after the binary file and index have both closed successfully. Unfinished files are preserved for inspection. Always use a new base name.

The adaptive crop reads the submitted left eye at the requested position. It matches each colour pixel centre to the corresponding depth sample in the actual world render, including at lower adaptive resolutions. The original depth dimensions and the avatar, observer and pose data are stored in the index. The rig does not write a recording unless requested.

## Checking movement of the player

Exact takes from this rig include optional `# body` rows. The ordinary numeric table and pixel file keep their existing format. Each row contains the pair number, a label valid only within this scene, a draw size and two centres in metres along the left eye's right, up and forward axes. Each centre follows the same group of submitted points, including parts behind other objects. The rig uses the existing player labels and the actual positions emitted by the eye shader. It records up to 16 matching draws per pair. No model data, character names or persistent object identifiers are written. The headset DLL has no such recording path.

Only exact recording issues the extra copies, at most 48 KiB per pair. The rig checks the existing event and uses a nonblocking map. Late or absent data produce no row. An eye with no measured parts cannot establish stability.

Run `python tools/measure/hop/patches.py NAME` and `python tools/measure/hop/body.py NAME` on the same straight run. Check the image first. A nearby object in the crop can move the apparent silhouette. The first report requires three or more matching draws with both patches moving together by more than ten centimetres in at least two thirds of them. A change of scene invalidates the match. The second report measures visible depth near the waist, chest and head, including across scene changes. Compare the affected pair numbers. A motion of the submitted body and a change of the visible outline have different causes. Check seated position and field of view separately for world changes.

Use stationary recordings as controls. Neither report establishes a fix without a repeated in-game comparison.

## Simultaneous motion

Use `record-step` in place of `record` to wait for an attended click before taking the first sample. A pending capture expires after 30 seconds of headset frames. With `flag walk-swing 1` the same click starts a simulated 7.4° yaw swing and 4.2° pitch swing lasting 2.4 seconds. Keep the first camera and player samples even when a movement is blocked. Check the actual displacement and angles.

The VR settings panel pauses private camera control. The rig command `flag walk-resume 1` allows an accepted, attended movement click during a recording to hide that panel on the next game frame. There is no command to walk. The optional Nexus panel and the rig are separate from the headset build. Verify the actual game-camera motion in the saved data.

`python tools/measure/hop/run_quality.py TAKE [TAKE ...]` puts headset yaw range, game yaw and pitch ranges, pose age, the 95th percentile of the submitted displacement and the counts of coherent 10 cm changes side by side. The two denominators differ. A nonzero camera span is necessary but cannot prove that the camera followed on time. A curved path, an obstruction, a limited crop or a change of outfit needs visual review. Use `--height` to compare the same band definitions across repeat trials.

`flag seat-stride 0` is the control. With 1, a shared horizontal correction can be applied for consistent camera and body motion. The optional `# stride` row starts with frame, game picture, time step, time without an advance, confidence (0 absent, 1 body, 2 corroborated camera), candidates, votes, agreed count and test state. Seven XYZ triples follow, in metres except for the direction. These are reported position, advance, joint median, candidate adjustment, direction, camera residual after orbit compensation and scene pivot. The row does not replace measurements of the actual rendered body. Never infer a displayed correction just from a nonzero candidate.

With `flag walk-pan 1`, a local movement click during `record-step` can also turn the simulated desk view. The excursion is about 15.4° to each side and back over 1.1 s, starting 80 ms after the click. The test passes horizontal counts through the same angle and velocity calculations and uses the normal source-camera feedback. It never requests a turn key or a mouse grip. A real grip, skill targeting or a long pause cancels it. Verify actual desk rotation, path length and source yaw from the recording. This tests view motion during a game movement. It cannot validate physical grip acquisition or prove the character will face the right direction after a real mouse turn. The option defaults off.

## Material and sky evidence

With `scene-times` enabled, `builders.csv` includes additions to the material cache and the built-in subset. The dynamic count is the difference. `layouts.csv` gives the scene, dropped record count and reflected interface. Deduplicate across workers. Only the interface, including live/history use, registers, component masks and types, is recorded. No vertex programs or textures are in this table.

Only during a requested pre-HUD geometry pair with `scene-times` enabled, the rig can also copy three coarse levels of the sky. The files `sky-light-K.f16` and `sky-age-K.f32` are six faces of four channels each, with side length 256 shifted right K bits for levels 3, 4 and 5. Use `python tools/measure/sky_edges.py PATH_TO_PAIR [...]` for known cube-aligned discontinuities. A long step away from geometry warrants inspection. It is not by itself evidence that the sky is the cause. The optional age estimate is only for interiors of cube faces.

Run `python tools/measure/material_coverage.py MaterialPrograms.h layouts.csv` against the generated table from the build under test. The tool checks the entire interface key. Its short layout codes are suggestions to try with the generator. Never ship a layout based on counts or program length alone.

With `scene-times` on, a requested pair may include `surface.tsv` with the original slope, bias and normalized depth ceiling. When present, `00-0-coverage.f32`, `00-0-linked.f32` and `00-0-readers.f32` contain the source-camera D32 coverage, the native subset and the source-scene reader depth. An older pair may lack them. Do not substitute the replay projection from `eyes.tsv`. Run `python tools/measure/sky_separation.py PAIR [...]`. It finds adjacent source rays with little difference before blending, after blending and at world completion, but a large difference in the isolated sky. For those candidates it projects the two sides into the actual left eye. A long run seen in the eye warrants inspection. A depth-only triangle can cover a pixel without changing its colour.

### Which draws changed the colour?

In a rig session with scene pairs enabled, write a single integer from 0 through 999 to `surface-line.once` in the scene journal directory. The value is thousandths of the height measured from the top. The next eligible world pass records that one horizontal row at classified draw boundaries on the verified scene target, up to 2048 draws, followed by one final row before UI. When opaque drawing resumes and replaces the background, the earlier rows are discarded. The completion file reports the number of retired intervals. A recording without a final blend is incomplete. This may perturb timings. Exclude the interval from performance measurements. A request expires after 30 seconds if no scene starts. Each run accepts up to six rows, individually requested. There is no path or command field.

Only inspect directories with the `complete` marker. For example,
`python tools/measure/surface_line.py LINE_DIRECTORY --start 100 --end 240`
compares those columns, exclusive of 240. Image row N is the colour **before** draw N. The next row can include unclassified work. Compare the draw route, element count, depth and blending flags with the spatial evidence from a stationary pair. Recheck at another angle. A family ID is for investigation, never for deciding what is a sky material. The scan is independent of the stereo pair recorder. Do not claim that the two samples show the same instant.

### Checking a feature after it leaves the native picture

Record a pair showing a bright feature clearly in the native view. On the same map, move the native camera until that direction is outside the game image but visible to the simulated eye. Record a second pair. Use a crop in the later left eye around that direction.

`python tools/measure/sky_retention.py EARLIER LATER --rect X0 Y0 X1 Y1 --replay LEFT_A.ppm LEFT_B.ppm`

The last two files are optional study-sequence replays of the same later view. The reader projects directions onto the earlier game image. It excludes later geometry in the eye and earlier foreground or effect depth. It reports a bright core retained, spill into dark surroundings and the 95th percentile of absolute dark-region luma differences in display codes. Check both the picture and denominators. The threshold test is for a bright feature against dark sky. Moving clouds, source exposure, less frequent captures in the replay and missing directions at the start of a replay can all affect the result.

### Visibility in a head turn

Use Fixed Mode, a stationary avatar and one seated origin. In one run take two independent slow sweeps before testing a fast sweep from the same place. The following blocks are separate control files. Let each wave and its capture finish, wait for the game camera to settle and check for drops between blocks. Pick unused names. Run the two slow blocks with different names.

```text
center
yaw 88.5 pitch -11
wave yaw 88.5 14 1
sight slow1 630 2
```

```text
center
yaw 88.5 pitch -11
wave yaw 88.5 1.64 8
sight fast1 600 2
```

`sight NAME PAIRS EVERY` takes 1 to 2400 sparse pairs, every 1 to 12 presented frames. It cannot overlap a normal take. The rig copies the full depth surface before each reuse, gathers 24 rows per eye and samples 224 columns per row on a worker. No scene colour, interface pixels or desktop images. About 26 MB per 600 pairs. It still costs GPU time. Benchmark timing separately with recording off.

```text
python -B tools/measure/turn_visibility.py TAKES/slow1 TAKES/slow2 TAKES/fast1 --skip-ms 1100 --duration-ms 11800
```

Compare matched counts, the proportion with reliable reference geometry, empty and more distant samples, lag and longest consecutive gaps. Investigate unmatched orientations, dropped frames or low reference coverage before comparing results. Compare the slow control first. Two separate reference scenes, camera matrices, actual placement of both displayed eyes and subpixel ray projection distinguish motion lag from an absent surface. This is evidence of changes in opaque depth only. A geometry omission shared by both recordings is invisible to it. Moving actors, LOD changes or objects intentionally omitted by the game can also contribute. Review the images at the worst angles.

Each .bin frame has 2 × 24 × 224 little-endian float32 reverse depths in eye, row, column order. Format 3 has 104 space-separated columns, numbered from 0.

- 0–5 frame number, ms, displayed scene, full depth width, height, valid.
- 6–11 head, 12–22 left and 23–33 right eye (quaternion, position, four tangents), 34–44 game camera, 45–50 avatar and observer.
- 51–62 primary calls, KiB, active history slots, calls, KiB, drops, instanced calls, stationary calls, still calls, KiB, evictions and early calls.
- 63–74 absent motion and located permits, claimed locations, narrow calls, failed slot, byte and record checks (can overlap), stored records excluding primary, offered records, kind of offer (0 none, 1 narrow, 2 wide), suppressed instances and saved slot count.
- 75–102 seven groups of four. Camera heading and elevation in hundredths of degrees offset by 18000 and 9000, retained records, flags (1 present, 2 narrow, 4 visible, 8 seeded). A seeded slot's original transform also matters.
- 103 format number 3.

Like other diagnostics, keep these files local. They include game coordinates.


The edge check reports whether an active history packet pointed toward the exposed side. A slot qualifies between 8 degrees behind the gaze and 95 degrees ahead along the direction away from the game camera, with at least 2 degrees of separation between the two cameras. This is an angular opportunity. A qualifying view may still lack the particular surface, and an unqualified wide view could still supply it. Use the per-eye depth checks to judge the actual result.

### Testing material preparation

Start a fresh rig session with `flag early-materials 1` and `flag scene-times 1`. Use a separate launch for the control. The first world starts an optional low-priority CPU worker. The program registry supplies weak references. No shader code, pictures or filenames enter the counters. The session cache of verified results stays warm while you move into a new area.

In `builders.csv`, `examined`, `attempted` and `ready` are cumulative worker counts. The first counts program registrations, the others count distinct variant keys. A registered program may never be drawn and the worker can prepare both historic and current variants. Per build, `links` is the number of new entries in the active cache, `baked` counts built-in entries and `early` counts hits on background results. Their remainder was prepared on demand. Check build latency, world age and frame intervals together.

The remaining new columns record packet charges in bytes before scenery filtering. The combined total includes lights, blocks, ordinary images, stream pages, packed records, later surface pages, sampled vertex fields and a residual for private buffers. These are accounting prices at import. They do not measure total GPU residency.

### Timed turn comparisons

Record a separate slow sweep, another slow sweep as the control, and repeated faster turns from the same seat. Use the same rig session, lens, pitch, desktop zoom, target size and scene timing settings. Let each motion and file close before starting the next. Compare A/B/B/A or rotate more than two variants. Mark any captures with additional readbacks separately.

```sh
python tools/measure/turn_trials.py SESSION/pairs.csv takes/slow1 takes/slow2 takes/a1 takes/b1 takes/b2 takes/a2 --skip-ms 950 --duration-ms 11850 > turns.csv
```

Each row keeps the original trial order and name. Camera matching uses the independent slow run. Check matched vs available counts, confirmed surface fraction, and both eyes separately. The empty and farther columns give percentages of the sampled region. The combined percentage counts either failure and is averaged across both eyes. The longest interval over 3% uses consecutive observations only. The worst frame number can be cross-checked against the local pairs journal. Inspect pictures before attributing any difference to culling.

Pair rates and scene changes use all submissions in the requested window, including submissions between depth samples. A scene rate counts transitions, so the first observed scene earns no credit. The join checks frame number, monotonic time, generation, scene ID and actual width. It rejects missing pairs in a window, map changes, more than 10 ms skew, and truncated recordings. Compare internal eye widths as well as requested resolution. Under dynamic scaling the average can conceal several steps.

The charged size refers to active plus held resources as accounted by the current policy. It is not a GPU memory reading. Replay draws count calls available after the first suppression pass. Each eye can still reject some later. Edge support is a count of angular opportunities among pairs with over 1% empty and among pairs with over 30 degrees of lag, separately. Record both numerators and denominators.

When present, `adoptions.csv` splits foreground preparation on the same clock. `spans.py` reports the worst of the first 100 scene adoptions and summarizes the complete run. Compare launches separately. A long first use can disappear into the 99th percentile. The splits measure elapsed CPU time, including any waits. They do not measure exclusive GPU work.

## Game camera response

Add `flag steering-times 1` to a development session. Read the resulting file in the same launch as the sight data. Stop the recording with `flag steering-times 0`. A loss counter or a malformed record invalidates the comparison. Use the same windows as the eye analysis.

```sh
python tools/measure/steering.py SESSION/steering.csv takes/a1.txt takes/b1.txt takes/b2.txt takes/a2.txt --skip-ms 950 --duration-ms 11850 --speed 180
```

The game can process a command on a repeated headset pose. Count each fresh steering decision only once. Among those decisions faster than the requested threshold, the tool measures signed yaw lag of the live game camera and the last known scene in degrees along the turn. Positive means behind. The last scene must be no more than 160 ms old. The control thread can see a different scene from the one submitted to the display. Use the paired eye measurements to decide whether a change actually helped.

The `at` column shares the eye clock. The two counters `inputTime` and `packet` belong to the same coarse game clock and must only be differenced with each other. The `extended` column counts decisions that actually exceeded the baseline clip, excluding calibration. The `saturated` count covers the absolute count limit only. The adaptive movement and pending-command limits can bind earlier. The file includes angles and counts from the controller, never desktop keys or text.

## Check changes in the mix of poses

Compare coverage on the shared portion of two trajectories. Both groups need separate recordings aligned to one slow reference. Use the same speed profile, map, seat and fixed pitch. Run again with the other slow control.

```sh
python tools/measure/turn_match.py takes/slow1 --a takes/a1 takes/a2 --b takes/b1 takes/b2 --skip-ms 950 --duration-ms 11850
```

The default comparison uses 10-degree heading sectors. It separates the two directions and requires exactly matched internal depth dimensions. Each group contributes all observations in a common sector, weighted down to the smaller of the two counts. Report the shared weight and both original counts. Low overlap means most observations did not contribute. It does not establish an improvement over the full run.

For a coverage-only analysis add `--lag 5` to compare 5-degree ranges of signed game-camera error. This removes part of the benefit of steering. Add `--speed 50` to separate ranges of 50 degrees per second if the sweep timings are less regular. Units for gap, farther and either are percent of the sampled eye area. Edge is the percentage of poses with an active view toward the missing edge. Above1 and above3 count the percentage of poses whose mean candidate gap across both eyes exceeds 1% and 3% respectively. The samples within a sweep are correlated. Keep individual trial results, check a second ordering, allow for changing weather and players, and verify candidate gaps against the actual eye images.

## Count stream work and retained memory

The last columns of builders.csv separate the builder's private allocation counts from the number of draws. The three made columns count raw index, vertex and constant uploads through the original buffer creator. Both vertex slots are included. The madePlacements count is the subset of those uploads from the second stream. The vertexSize and instanceSize fields count bytes uploaded by the original route in each slot. The placementRows and placementBytes counters independently measure the packed part of slot one. A cache hit does not create another buffer. The creates and hits counters describe the broader builder. The index fields report the number of packed draws, the byte length of their shared allocation and whether the entire page could be reused. Compare the CPU build interval, scene cadence and eye cadence over the same steady interval, including the overhead of copying and checking packed data. A drop in calls alone may lose time.

In adoptions.csv a nonzero eligible count identifies an offer to the compact scenery cache. Gross, kept and shared are the original cost, the selected subset and the remaining cost after subtracting objects still owned by the current scene. Page, light and texture partition the known additional backing storage in that last estimate. The estimate can also include draw overhead. Touched sums the selected draw ranges and may count overlap. Admitted means this candidate passed the budget and replaced a slot. Admission and later participation in a particular turn are separate events. These are estimates in bytes before accounting for sharing with additional views, not a measurement of resident GPU memory. No addresses or identifiers are exported.

## Trace the age of a submitted world

With scene-times enabled, transfers.csv records the producer lane and monotonic timestamps. Join it by scene with the builder, adoption and pair traces. A submission here means the first pair made with a new world. It does not measure arrival at a headset. This command expects one uninterrupted capture epoch.

```sh
python tools/measure/scene_path.py SESSION takes/a1.txt takes/b1.txt
```

The transfer stages are in ms. Draw ends at sealing, fence ends at GPU completion, pickup ends at the read, decode ends at publication and queue ends when the stereo consumer takes the scene. Lights includes the stream and texture imports in acquireLights. Other includes the matched world and depth. Launch ends just before starting the builder and dispatch ends at its first timestamp. Ready measures the gap from the end of building to the start of adoption. Show includes both adoption and the first submission. There can be partial timetables, for example when the GPU completion time was unavailable. Changes counts first deliveries, joined counts deliveries with all records and timed counts complete timestamp sets. A reported mean age includes repeat submissions as well. The secondary count indicates the lane identity only. After a mode change a single active lane can be either number.

The rig switch try-two-lanes allows the existing two-lane option while the saved option is off. Use capture-spacing off to test starting after one game frame. The usual memory, calibration, map and back-pressure checks remain in force. Confirm both lanes are alternating and restore both switches for controls. Include a settling period. Check throughput, age and image quality together.

## Compare camera update opportunities

Enable camera-phases and scene-times to sample the shared game tick and headset sequence at four points on the game renderer. Each mark is read-only. The rig does not send any extra movement. Use the same recording interval for both commands.

```sh
python tools/measure/camera_phases.py SESSION takes/a1.txt takes/b1.txt
```

World is the end of the 3D pass. Post is the start of the add-on update, drive immediately precedes steering and tail follows the next-picture decision. The analysis compares how often a changed game tick also sees a changed pose. A skipped tick was never seen at that checkpoint. A duplicate cannot provide fresh camera feedback. A repeated pose can retire work without triggering movement. Combinations show timing opportunities only. The procedure does not simulate cursor ownership, actual button input, sensitivity or the response of the game camera. The limit of 120,000 rows per trace also applies here. Use a complete window within that recording.

## Comparing the rolling scenery limit

To compare limits within a single simulator run, send `scenery-limit 512`, `scenery-limit 768` or `scenery-limit 1024` through the test rig's control file. Check the requested, allowed and active values in `status.txt`. Wait for fresh worlds and for at least one history lifetime after a switch, then use complete steady windows. `scenery-limit settings` returns to the saved menu choice. The override respects the memory check, leaves saved settings alone and is absent from the headset build.

Use the normal headset log for the active limit and frame timings. One steady limit, the same location, game settings, display size, world size and movement make the best comparison. The log reports memory-only refusals separately from slots and records. Use a fresh steady interval after each change. Keep the two-angle depth sampling off for timing.

```text
python -B tools/measure/headset/session.py GW2VR.log --focus foreground
```

For a 512 MiB recording with the compact history path and scene times enabled, use the adoption table and format 3 sight files from the same launch. Use separate slow reference recordings with the same stationary avatar, seat and zoom.

```text
python -B tools/measure/history_pressure.py SESSION/adoptions.csv TAKES/fast1.txt TAKES/fast2.txt
python -B tools/measure/history_witness.py SESSION/adoptions.csv TAKES/slow1 TAKES/slow2 TAKES/fast1 TAKES/fast2 --when next
python -B tools/measure/history_witness.py SESSION/adoptions.csv TAKES/slow1 TAKES/slow2 TAKES/fast1 TAKES/fast2 --when return
```

The defaults skip 950 ms and measure 11,850 ms on the short arc. For the wide arc use the corresponding two wide references and `--skip-ms 880 --duration-ms 14800` on each command. The first reader asks what one extra offer would cost alongside the actual retained set. It counts a displayed scene once, checks the scene number, time and eligible record count, and credits only sharing with the front. It cannot replay later replacement decisions.

The second reader counts nearby solid depth samples that precede a missing surface in the fast turn. The slow references must each confirm the surface in two distinct scenes. Use `--when next` for the first observation of the new scene. Use `--when return` to wait for the first reversal after at least 15° of travel, within 1.4° of the old direction and within 12 seconds. Each return counts only once. The candidate needs a free wide slot and enough bytes and records at every observed intermediate point, counting the full standalone charge after the change. `return-open` drops this last condition to study how many cases also need a different eviction policy. `--cap 1024` selects the high ceiling. The columns with 0.1% and 1% thresholds require that much of the sampled area **in each eye**.

A sparse ray cannot identify which draw or actor produced the depth. Rotational matching ignores small eye translations, rejects large changes and samples only part of each eye. An unseen intermediate scene, a different owner of the same resource or an expired motion permit could invalidate an apparent opportunity. The results describe the old recording. Only repeat measurements with the real higher limit can establish whether scenery improved.

### A moving stereo test with a known complete view

Run `StreamReplayTests.exe --history-tour TAKES/fast1.txt` on the rig branch. This takes a stationary format 3 recording at the previous 512 MiB ceiling. It reads the first sample of each distinct scene, including camera transforms, stereo eye positions, asymmetric lenses, timestamps and the primary charge. It needs no color, HUD, depth capture or game input.

The test surrounds the avatar with 72 opaque panels. It compares an all-around reference against three independent instances of the stereo renderer. They receive only the panels reaching the source camera horizontally. Each current packet uses its recorded KiB as a simulated page charge. The backing buffer holds only the vertices in use. Retained pages are unique and pay the full charge, so this stresses retention more than a live scene with many shared owners. The walls also have far fewer draw records than the real plaza. This is a controlled stress case. Use the separate cost and depth checks to understand actual exposure.

The test reports missing reference pixels, extra pixels outside the reference and incorrect panel colors for each eye. The percentages use visible reference wall pixels as their denominator. The first view starts cold. The 160-square readback and wait are deliberate, so do not use this mode to time the game.
