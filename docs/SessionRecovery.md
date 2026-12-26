# Session recovery in 0.9.51.11

If water develops holes behind a mount after several map changes on 0.9.51.9 or 0.9.51.10, **exit GW2 completely and relaunch**. Restarting VR alone keeps the game's graphics device alive. The new build changes how the add-on learns the shaders it encounters. There is no new switch or manual cache to clear.

### What does Rebuild the view reset?

**Rebuild the view** drops the current scene and remembered scenery, retires pending captures and refits the camera from a fresh world. It leaves your settings and headset connection alone. Programs and layouts already created by GW2 can stay in use for hours without another creation call. Deleting that information while GW2 was still running could make those objects disappear. Reusable immutable textures can also survive a view rebuild.

**Stop and start VR** also restarts the headset session. This applies a change to **Smooth head motion**. Both operations keep the same game device. **Exiting and relaunching GW2** starts a fresh graphics device and shader directory. None of these operations resets your saved preferences.

## Two different failures

| What a player could see | Evidence | What changed |
| --- | --- | --- |
| The view fell back to a game panel or stopped updating during a camera change | Two periods of repeated empty scenes. The first began before the shader cutoff. In a recorded retry the game supplied hundreds of draws, their projection had changed, and none fitted the calibrated camera. | Two captures may overlap in normal play. After a failed fit, finish evaluating the pending view and its retry. If the replacement lens persists, release steering and wait for a stable camera to recalibrate. |
| Water disappeared behind the rider and effects projected across the scene after travel | The game had already made 4,201 vertex shader creation calls at the last map start. The old hook stopped registering them after call 4,096. Closing and relaunching GW2 restored surface coverage. | Register the renderer's inputs independently of all survey limits. Share identical shader code and layout descriptions while keeping the active draw's own textures, constants and transforms. |

All 580 logged empty-frame retries had zero fitted draws and a nonzero count of changed projections. These are retries within two periods of instability, not 580 separate incidents. The session did not establish which event changed the camera. There is no direct death or boss identifier in this feed. The interruption tests reproduce the camera, map and gameplay signals available to the renderer. A deliberate cutscene, map or loading picture may still be flat while the game is withholding a usable world. Automatic return only applies when True VR is still selected.

## What the measurements show

The comparison uses two intervals on the same map from the old version. The first is the end of a long trip. The second starts shortly after a clean game launch. The views, scene contents and active head worker differed. These are diagnostic samples, not a matched visual test of the fix.

| Counter | Long session | Fresh start |
| --- | ---: | ---: |
| Captures armed in the comparison windows | 5,241 | 1,467 |
| Draws rejected at the vertex shader check per armed frame | 219.18 | 1.50 |
| Draws resolved per armed frame | 656.15 | 874.08 |
| Draws with a material per armed frame | 352.98 | 874.08 |
| Sampled surface grids | 472 | 189 |
| Changed samples with no located surface | 84.2% | <0.1% |
| Changed samples with a transmission depth | 0% | 89.5% |

Each sampled grid uses 128 × 72 rays. A changed sample is a difference between the game's opaque image and the next surface image. The measurements include many kinds of transparent material. They cannot identify all changes as water, prove a specific pixel belonged to a wing, or explain every black edge. There is no matching pre-HUD stereo capture of the broken flight.

The optional journal had its own limit. It retained 8,192 shader objects, of which 4,136 content hashes were distinct. Newer programs could become unidentifiable **in the journal**. That limit was independent of the earlier production hook's 4,096-call cutoff. The old session cannot establish whether a separate pixel program budget was also exhausted.

## Lifetime rules

| Lifetime | What is kept | What releases or invalidates it |
| --- | --- | --- |
| Game device | Immutable shader metadata and normalized layout descriptions | Device directory teardown. A different directory gets a new private GUID. |
| World and calibration | Projection fits, missed material input attempts, temporal history, transfer surfaces and pending poses | A real world or device change, a persistent incompatible projection, or a full VR stop and new capture. The headset reader retires before the producer reuses sequence numbers. |
| Capture | Draw data and the input resources that belonged to that interval | An uninterrupted packet publishes in order. An incomplete interval after a camera gap is discarded. A fresh complete capture is required after the map. |
| Eye pair | Pose interpolation and projection for both eyes | The next pair samples the current choice. Smooth character motion can change in play. Smooth head motion changes workers on the next VR start. |

Depth Mode may park a validated capture on the same map. A map change while parked cannot bring the old scene into a new map or change a deliberate Depth Mode choice. Fixed and Orbit change the viewing position. Neither should require rebuilding the shader directory.

The fast lookup holds up to 2,048 recent D3D objects per program directory and 512 for layouts. When an entry is replaced, an opaque numeric identifier on the old D3D object permits later lookup without holding every game object alive. Full program bytes or normalized layout fields must agree before two objects share data. A search key alone never establishes equality. Original and adjusted bytecode are both charged where a material needs both.

The safety ceilings per program directory are 32,768 distinct programs and 96 MiB of retained bytecode. These are limits, not preallocations. The two vertex categories and pixel programs have separate budgets. Layouts have 8,192 entries and 8 MiB of tracked description data. Driver allocations, retained references and lookup structures cost extra. These limits are independent of the scenery memory setting.

## Checking another incident

The [recovery report](../tools/RecoveryReport.py) reads only the three normal GW2VR logs using Python 3.10 or later. It needs no capture mode. Give it the installed add-on folder or a list of logs from oldest to newest. Only the latest session is shown unless you pass `--all`. Closing GW2 starts a new session on the next launch. Stopping VR keeps the old session in the report.

```powershell
python -B tools/RecoveryReport.py "$game\addons\GW2VR"
python -B tools/TestRecoveryReport.py
```

The report uses elapsed seconds. Absolute timestamps, raw log lines and window titles stay out of the output. A missing program sample means that the counts are unknown. A zero count of logged retries never certifies visual correctness. A group can include quiet intervals. The reader splits it at a recorded publication, stabilization request, capture stop, start or relaunch.

On the original logs, the two groups contained 304 and 276 retries. The first sample above the old limit came after both. The next water map started with 4,201 vertex shader creation calls. An unmodified shader count above 4,096 is ordinary in the new version. Check the separate refusal counter instead.

* Look for `Render state` in the normal local log. It records changes to the selected view, the requested and active head worker, scene lanes, character smoothing, scenery and material options. The regular `Programs` line reports creation calls, distinct entries, code and layout storage, shared bindings and refusals. Repeated calls alone should never close registration. A nonzero refusal count warrants investigation.
* For a camera loss, compare the imported and displayed sequence numbers, fitted draws and projection changes around `retrying empty frame` and `waiting for stable projection`. A sustained stream of failed fits with no recalibration is a regression. Two lanes can briefly coexist when early capture is disabled while the headset still owns an import.
* With the optional local journal, compare intervals within one session ID. Separate the shader rejection counts from missing material counts and surface placement. The journal now labels the object before attempting to queue the optional description. Description overflow is reported separately.
* For a visual check, compare the same location, mount, heading and camera before and after travel. Capture the game surface pass, private source depth, native eyes and the view after refraction together. Check the gaps behind the rider while stationary and during a turn. Keep any game recordings local.

## Regression coverage

The `CameraRecovery` tests use a software D3D11 scene and a simulated headset. They create an earlier shader 4,201 times through the capture hook, then introduce a different world shader. They change the field of view and restore it, lose camera and depth data, park in Depth Mode, change worlds, dismount, jump within a map, remount and restart VR on the same game device. The combined case exercises a multi-part moving character. A successful test requires fresh steerable stereo views after recovery.

The combined case also passed on a Radeon RX 7900 XT using the simulated headset. Both lens changes recovered exactly once. The same-device returns and the switches in pose timing succeeded. This exercises the graphics driver and both headset workers without loading GW2.

An additional continuous software run alternated worlds and changed instances and field of view with overlapping captures and a separate headset worker. All 40 loads produced steerable stereo pairs with exactly 40 calibrations, 8,025 game posts and 4,115 simulated headset frames. The test checked that the headset resources were released at the end.

Two local control builds kept the new test fixture and individually substituted one header from `67ec8e3`. Restoring `DrawSurvey.h` reproduced the missing late shader. Restoring `CaptureRing.h` with overlap enabled let the producer bypass the failed fit repeatedly. Both tests passed with the updated headers. The timing and shader failures are independently reproducible. Neither test identifies a particular in-game material.

`CapturePipeline` covers the case where the headset imports the next scene before the previous eye pair finishes. `WorldLedger` exercises collisions, late lookups, directory replacement and 26,709 D3D child objects with 8,903 synthetic content records. The test uses buffers for the identity stress case. These tests run without collecting any user input.

### Water and transparency

The material test rebuilds a synthetic refractive sheet with a transparent layer in front, behind, on each side and with two layers in front. During each circular head movement it switches surface effects off and back on. An independent ray through each pixel checks coverage before compositing and the number of visible layers afterward. This catches both holes in the original sheet and an incorrect blend over a valid sheet.

WARP and the Radeon each passed 96 eye images at 500 × 300. Of 368,616 water samples per run, 368,222 had a specific expected layer count. On the remaining 394 samples at raster edges, the test allows a neighboring coverage result and still rejects an invalid colour. The fixture uses transparent rectangles with known colours. It does not contain the dragon or any GW2 assets.

### Repeating the checks

```powershell
ctest --test-dir $build -C Release -j 1 --output-on-failure -R '^(CameraRecovery.*|CapturePipeline|WorldLedger|Material)$'
& "$build\WorldTransitionTests.exe" --warp --soak --head-thread --overlap

# Optional graphics card checks, still using the simulated headset or eyes
& "$build\WorldTransitionTests.exe" --recovery --head-thread --overlap
& "$build\MaterialTests.exe" --water-hardware
```

Further live validation should include the actual scripted camera and a return to water after a long route. Offline tests cannot establish that every event in the game behaves like the simulated camera.
