# GW2VR measurements

Run these commands from the repository root with Python 3.10+ and NumPy. Some of the older image tools also need SciPy and Pillow. Use `python -B tools/measure/test_analysis.py` for the generated samples. Test assets, game logs, headset recordings, shader headers and private machine paths belong outside the repository.

## Return from a desktop window

Run `python -B tools/measure/headset/returns.py STEAM_LOGS_DIR GW2VR.1.log GW2VR.log` with the matching logs. This reads the SteamVR client and system UI logs locally. For each session with game focus returns, it counts outgoing GW2 dashboard requests and interruptions in OpenXR focus within 600 ms. The last column requires both in that order. An interruption must have resumed to count, so rerun after resuming. Closing VR is excluded. Old logs include regular Alt+Tab returns too. Compare with the click counters in the add-on log. Missing records and log rotation can reduce these counts. Coincidence alone cannot establish the cause.

## Diagnose the right clock

```text
python tools/measure/headset/session.py PATH_TO_LOG
python tools/measure/headset/session.py PATH_TO_LOG --focus foreground
python tools/measure/headset/order.py PATH_TO_LOG
```

The first report separates game presentations, submitted stereo pairs, fresh worlds and new player poses. A pose can be carried with the seat without a new animation sample. None of these rates measures the physical display. The percentiles are summaries of the existing five-second reports. Movement labels describe the mix of source pictures within each report. They do not identify any individual key or guarantee a simultaneous movement and camera turn.

A window spanning a focus change goes in its own group. For logs that start mid-session, supply a contiguous portion with known starting focus. The initial assumption is that the game was in front. Compare a single version and mode at the same eye size. A partial log after rotation can omit a focus change.

The order comparison matches report serials even when lines land in different milliseconds. It drops background windows, fixed order, failed or mixed windows and changing sizes. It compares each new block with nearby old ones from that session at the same size. Treat early stops as evidence, even if the remaining blocks look good. A handful of overlapping blocks cannot establish a speedup. The simulator cannot measure another program's compositor or a wireless link.

## Test the recording path

`work/vr51-rig` is a separate test branch. Keep its DLL out of a headset release. Its default working directory is `%LOCALAPPDATA%\GW2VR\DeskRig`. Set `GW2VR_RIG_DIR` in both processes before launch to override it. Set `GW2VR_TAKES` in the analysis process to read an existing directory of captures. A capture needs a matching .txt and .bin pair.

```text
python tools/measure/light/rec.py straight01 100 480 680 860 930
python tools/measure/light/visibility.py straight01 --stride 12
python tools/measure/hop/body.py straight01
python tools/measure/hop/hop.py straight01
```

Only the first command controls the local simulator. It centres the simulated head. Check the crop with a small sample before recording motion. Each pair costs 8 bytes per pixel. At this example size 100 pairs cost about 640 MB, in addition to GPU staging. Only record gameplay you have permission to inspect. Avoid chat, external windows, maps and changes of display size during a recording. The recorder refuses reused names. Never treat a missing pair or interrupted write as smooth motion.

The default world alignment test groups by adopted scene number, including still-camera replacements. `hop/hop.py` reports usable unknown transitions separately. To reproduce the handover's historical selection of frames with more than 2 cm of game camera movement, use `python tools/measure/hop/judge.py straight01 --camera-step`. This selection measures movement of the source camera and can miss scene replacements during a standing turn.

The visibility report follows a grid of stable surface interiors through two successive eye poses. It separates the central 40° by 40° from the rest of the recorded crop and checks coverage in the original game camera. It counts a loss only where even the nearest depth in the next neighbourhood is farther away than expected. A new foreground occluder is allowed. A return one pair later can indicate flicker. A moving object, an actual LOD change or a changing scene can also explain a loss. Inspect outliers. No samples beyond the game camera means peripheral culling remains untested.

The body report unprojects the visible depth near the seat's avatar position. It compares median waist, chest and head positions along and across a straight route. A coherent jump needs a change greater than 10 cm in the same direction in all three bands on consecutive submissions. It excludes missing depth and gaps. It is a diagnostic for humanoids in a clear view. Turning in place, stepping, a nearby wall or an outfit shape can move a median. Check the eye images, coverage, body height and a standing control before accepting the result. Fix `--height` and `--radius` for comparisons and repeat the route in alternating order. The older `paths.py` measures a particular shirt colour. It cannot by itself identify a rigid pose fault.

### Capture format

The .bin layout is [frame, colour or depth, height, width, 4 bytes]. The second plane holds little-endian float reversed depth. Camera-forward distance in metres is 0.08 divided by the positive sample. Each depth value corresponds to the nearest pixel centre in the source world for the submitted eye. There is no depth interpolation across silhouettes. Dynamic resolution can change the source depth extent between frames.

Zero-based metadata columns in the text file are listed below. Earlier recordings can end after column 37, 51, 60 or 72.

| Columns | Data |
| --- | --- |
| 0–9 | Submission number, time in ms, scene, crop width and height, crop x and y, eye width and height, BGRA flag |
| 10–15 | Six simulated head coordinates |
| 16–26 | Eye orientation, position, signed projection tangents |
| 27–37 | Source position, front, up, FOV and aspect |
| 38–51 | Camera fit evidence |
| 52–54 | Actual depth width and height, valid observer flag |
| 55–60 | Seat avatar and observer world positions |
| 61–66 | Pose available, smoothing, shown and newest age in ms, step available, content speed |
| 67–72 | Blended, seated and snapped parts, carry in metres, rejected carry, parts blocking the blend |
| 73 | Format 2, scene and camera fit associated with this pair |

An old rig read the previous scene number during the left eye, before the right eye reported the new pair. The reader preserves the raw values in `reported_scene` and recovers the true value from the next consecutive row only. A gap, a delay of at least 125 ms, a non-increasing clock or the last row can leave the scene unknown. `change` labels transitions as 1 for new, 0 for held and −1 for unknown. Format 2 uses the current row directly. The old camera fit sometimes belonged to a pending import and cannot reliably be recovered. Use `fit` only when available. The reader never modifies a recording.

## Scenery timing

Use the regular add-on log from a single session. Keep the character, headset trajectory, menu state, resolution, graphics options and location comparable. For each setting, collect at least three complete five-second windows with the game in the foreground. Leave a gap around changes. Record the window numbers and repeat in the opposite order. The comparison accepts either chronological order.

```text
python -B tools/measure/headset/session.py PATH_TO_LOG --focus foreground
python -B tools/measure/headset/pace.py PATH_TO_LOG --before 2 5 --after 7 10
```

The range endpoints are inclusive. Use `--session N` for earlier sessions. The tool rejects incomplete windows, changed picture sizes or image order, a changed scenery limit, mixed movement classes, a fallback to a different setting and inconsistent sample counts. A movement class describes the character and camera. It cannot prove the same head motion, map or combat state. The settings pair is lighting (0 every frame, 1 per scene, 2 automatic) then updates (0 full speed, 1 balanced, 2 favor characters).

Compare `shown_rate` (distinct poses that reached the eyes per second), `pose_age`, `pose_p90`, `fresh` (complete scenes per second), `age` (scene age), `p95` (stereo interval) and `gpu` together. `stereo` includes repeated content. Totals such as `expired` are over the whole range. A zero probe count means coverage was not measured. The latest skip time in the log measures age at the decision to defer. It cannot bound the time until a new world reaches the eyes.

For the [recorded lighting comparison](../../docs/SceneryTiming.md), build the **LightingCost** target in this tree. Use a local recording with matching camera rows and textures. The example uses a pose index of 8. Pick one that exists in the recording.

```text
python -B tools/measure/light/scenery.py --exe PATH_TO_LIGHTINGCOST --scene gate CAPTURE_FOLDER 8 --size 1822 --rounds 2 --samples 8 --motion first still micro sway gentle lean 3deg 20cm --out NEW_REPORT.csv
```

The program alternates order and rejects changed depth hashes, unexpected reuse and changes of more than one level in a stationary RGB channel. Each trial uses the same recorded view for both lighting calls. These are lighting costs, not total headset frame times. For small changes, also check the fraction of pixels differing by more than 8 and 20 levels and review high-contrast edges in motion.

## Offline lighting

Build `LightingCost` from the separate `handover/light-tool` tree. The optional comparison shaders stay out of the headset DLL. Use a folder containing `eyes.tsv`, `camera.tsv` and the recorded textures for a single scene. The following example compares a later pair with and without the fine texture work. It leaves the game closed.

```text
python tools/measure/light/repeat.py --exe PATH_TO_LIGHTINGCOST --scene gate CAPTURE_FOLDER 8 --size 1822 --rounds 5 --samples 8 --variants lasting no-fine --csv NEW_REPORT.csv
python tools/measure/light/repeat.py --exe PATH_TO_LIGHTINGCOST --scene gate CAPTURE_FOLDER 8 --size 1822 --motion still 1deg 3deg 6deg 20cm 40cm 80cm --variants prior lasting kept --rounds 1 --samples 1
```

`fresh` makes a reference, `prior` uses the old refresh thresholds, `lasting` extends them, `kept` and `strip` are experiments. `no-fine` is a cost estimate only. Pair timings include just the two lighting passes measured by the tool. The image check is the final eye read back by that tool, with alpha excluded and the largest RGB channel difference per pixel. Every round records a median. Image differences come from the first round, measured against a fresh eye. Motion is synthesized from a fixed recording. Test moving figures in the game separately.

## Check release inputs

```text
python tools/measure/team/check-shaders.py --same RELEASE_BUILD SIMULATOR_BUILD
```

Pass build directories or paths to FixedStereoShaders.h. This verifies entry names, profiles, order, DXBC length, chunk bounds and, with `--same`, byte equality. It cannot tell whether a material looks right. The remaining handover scripts are historical experiments and may still reference the original research workspace.
