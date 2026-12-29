# Diagnostic recording storage

Recording is off by default. A developer build needs one explicitly configured data folder on a fixed local volume separate from Windows. Reuse that same root across build directories. Keep the archive outside the working root. Source, game files, installer and headset settings are independent of this option.

## Player builds

Starting with 0.9.51.18 the installer packages a separate player menu. The player DLL ignores old observation files and comparison requests. The developer reports, camera probes, frame inspection tools and detailed stereo timing reports are compiled out. This applies even when the developer window is enabled for a separate lab target in the same build. The regular performance display, Rebuild the view and rotating local application log remain available.

Run the Standalone_shipped test against the installer input. It checks the DLL for developer menu strings and recording controls before exercising startup. Use a separate diagnostic target for the procedures below.

For rotating ground marks, see the [waypoint comparison](GroundEffects.md#reproduce). It records both eyes and the reference pixels from the same session.

## Configure a data folder

Here is a PowerShell example for a configured build and a separate data drive. The folders must already exist when the tools run.

```powershell
$root = 'D:\GW2VR'
$folders = 'frame-audit', 'audit', 'name-check', 'study', 'replays'
foreach ($folder in $folders) {
    [IO.Directory]::CreateDirectory((Join-Path $root $folder)) | Out-Null
}
cmake -S . -B build "-DGW2VR_CAPTURE_ROOT:PATH=$root"
cmake --build build --config Release --target CaptureStorageTests LitStereoTests GW2VRFrameHost
```

Use the directory containing the built executables for the next steps. With a multi-configuration generator that may be `build\Release`.

```powershell
$bin = '.\build\Release'
& "$bin\CaptureStorageTests.exe"
& "$bin\CaptureStorageTests.exe" --exercise $root
& "$bin\CaptureStorageTests.exe" --inspect $root "$root\frame-audit"
& "$bin\LitStereoTests.exe" --check-storage "$root\replays" 5000000000
```

The last command checks whether another 5 GB would fit. It exits without creating replay frames or a GPU device. Check the exit status before proceeding. The exercise uses an 8 KiB fixture, verifies an exclusive writer and removes its own temporary files. A zero-byte `.gw2vr-recording.lock` at the root is normal. The exclusive handle is released on close, including process termination.

| Developer target | Directory under the root |
| --- | --- |
| GW2VRFrameHost and GW2VRFrameAudit | `frame-audit` |
| [GW2VRMotionHost](SmoothHeadMotion.md#reproducing-the-check) | `frame-audit` |
| GW2VRAudit | `audit` |
| GW2VRNameCheck | `name-check` |
| GW2VRStudy | `study` |
| GW2VRSim and WalkingTests with GW2VR_SIM_EYE_PAIRS | `eyes` and `court` respectively, created by the operator before use |
| LitStereoTests study exports | An existing subdirectory such as `replays\sample-01` |

Use the selected directory for the audit request and its inputs. Do not arm the recorder unless a capture is intended. Empty or stale requests leave the recorder off. For a new take, rename the previous output **within the data root** and create an empty recording folder. Preserve the run manifest with the take. For replay, the input can be external. Choose an output under the same working root. Older in-place export commands require a working copy under that root. Never run them in an archive.

## Checking character select, loading and map travel

Use the developer **GW2VRFrameHost** only for a planned, local test. Pictures can contain the account name, roster, chat and other game UI. Keep the raw directory private. The headset installer contains no panel recorder. The test host omits desktop-window capture and control, so use the `PanePointer` and `PaneSession` tests for the window handoff.

1. With GW2 closed, preserve the headset DLL and preferences, check storage as above and use an empty `frame-audit` directory. Allow at least 2.12 GB of working space for this run in addition to the common reserve. The panel audit caps its allocations at 1.5 GB and the simulated eye recorder at 460 MB. There are also logs and support files.
2. Place empty files named `panels`, `panel-eyes` and `scale-60` in that directory. Just before launch, write the current decimal UTC Unix time in seconds as plain ASCII to `run.once`. For a model-only check add an empty `portrait-only` file before startup. It suppresses desktop back-buffer copies, final eye images and individual draw snapshots in this recorder. Only the pre-menu painting and model rows 02–05 of a recognized character preview can be saved as images. The recorder must claim the request within three minutes. A stereo panel run has a 390-second limit and disables the separate scripted world sweep.
3. Keep the game in focus. The host simulates the headset, enables the golden pointer, writes `panel-phases.tsv` on the game thread and `panel-vr.tsv` on the headset thread. It samples both eyes on the first recognized screens. The simulated gameplay HUD is normally disabled. For native controls such as the compass, open the VR settings panel to keep the mouse in the game interface. Close settings before checking the unobstructed image.
4. For additional samples, use sequential, two-digit files starting at 01. Write each request atomically. In `eye-01.txt`, use the requested layer count (6 stereo character select, 5 layered character select, 1 loading, 2 map) and pose (0 center, 1 and 2 opposite leans, 3 down, 4 side, 5 behind). Separate the numbers with spaces. An optional third number from 6 to 300 sets how many matching frames to hold the pose before sampling. The default is 6. Automatic samples and requests share a 30-pair limit. Match the sample and request columns in the trace. For a game-side inspection, `panel-01.txt` containing `12 2 18` selects the map (10 plus the layer count), requests full-size layers and skips 18 matching frames before collecting the next draw list. For a stereo preview, use a longer hold such as `6 1 230` with `16 2 53` in the corresponding panel request. Rows 03 and 05 contain the left and right model views. Row 02 contains the near painting and row 04 the game's central view after post-processing and before menus. Compare eyes from the same packet. These readbacks can hitch.
5. Exit the game, restore the headset DLL, confirm preferences and recheck the budget. Analyze the closed trace before moving the take. For a run with two True VR loads and one map return, run the following commands from the source directory.

```powershell
python -B tools/TestCheckPanelTravel.py
python -B tools/CheckPanelTravel.py "$root\frame-audit\panel-vr.tsv" --loads 2 --maps 1
```

### Checking camera turns with Settings open

For a separate stationary test with the standalone host, follow the panel procedure above. Use a fresh recording directory and add an empty `menu-turns` file alongside `panels`, `panel-eyes` and `scale-60` before launch. The panel recorder can still save private images. The extra measurement only writes camera data to `menu-turns.tsv`. The player installer includes neither recorder.

Enter a quiet spot, keep the character still and leave the mouse alone. Starting with the first live world pair, the simulator opens Settings, places its pointer over the panel, looks to each side and behind, then returns to center. It stops the sweep after about 20 seconds. Exit the test host before reading the file. Save each recording separately and repeat in the other camera mode.

```powershell
python -B tools/CheckMenuTurns.py "$root\frame-audit\menu-turns.tsv"
```

The checker compares the requested headings with the headset samples and the game camera reported through MumbleLink. It checks that the camera passes intermediate headings during each turn, the pointer stays over Settings and character facing and desk direction stay put. The camera can stop sending movement once aligned. Fixed Mode can aim up to eight degrees farther into a turn to cover the approaching edge. The report includes offsets during turns and at rest. It cannot establish how quickly every surface appeared. Use `HostUnit`, `PanePointer` and `Ux` for button and slider events.

### Checking character depth

A character-select-only run does not have to load a world. For example, use a stationary simulated head and the game-side request `9 2 60` once a preview is visible. The model-only flag above is recommended. Then check the trace and actual pictures separately. The image check needs NumPy and OpenCV.

```powershell
python -B tools/CheckPanelTravel.py "$root\frame-audit\panel-vr.tsv" --loads 0 --require-stereo
python -B tools/TestPortrait.py
python -B tools/MeasurePortrait.py "$root\frame-audit" 1
```

The first command rejects a missing, flat or stale character pair. The last compares one request's two model rows against the underlying art. It tests whether several different depths are visible, rejects a uniform offset and reports vertical error before and after filtering patches that have little detail along one axis. That filter uses the left image alone. The outer margins are reported separately to spot a displaced backdrop. Wide characters can reach the margins. The coverage check compares high-contrast regions from the central preview to each eye and reports the largest missing patch after allowing for parallax. Occlusion and post-processing can also change coverage. Use level, centered poses for this test. An extreme pose, low texture or a model that fills very little of the picture can make a sample inconclusive. The numbers do not establish that every surface, material or eye is correct.

### Interpreting a map return

A projection layer alone cannot prove a successful return. The checker follows the stored picture and its frame number until a live stereo pair takes over. It rejects flat arrivals, stale layers, empty submissions after startup, lost pointer positions and a second fade-in of a departing map. The ray check covers submitted frames with a panel at least halfway visible. It measures whether the renderer prepared the beam, not physical headset comfort or click accuracy. Compare actual left and right images as well.

## Accounting and failure behavior

The working limit is 100,000,000,000 bytes across all retained files in the configured tree. The recorder and bulk replay executable take an exclusive lease, inventory that tree once at startup and reserve output bytes before exporting images or streams. Hardlinked names count separately. Renaming an earlier take does not create new capacity.

The tools also keep 100 GiB of volume space free and withhold 256 MiB for allocation and small supporting records. They recheck free space and process writes at reservation boundaries after 32 MiB or one second. Other writes from the same process may cause an early stop. They reject the Windows volume, linked directories, uncountable trees, missing paths, concurrent writers and insufficient space. An incomplete audit is not a successful capture. Keep it separate from usable results.

If the allowance is exhausted, stop and archive completed takes. Verify paths, sizes and SHA-256 digests before removing any duplicates. Recheck headroom before starting another run. The tools neither delete old recordings nor choose an alternate drive automatically.

This is an application limit. Other programs, ad hoc scripts, older binaries and a separately configured root cannot be held to it by the recorder. Keep those writes out of the system volume, check their worst-case size before starting and avoid concurrent writes to the working folder. The normal headset build performs no recording inventory or storage polling.
