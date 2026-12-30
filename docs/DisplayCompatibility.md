# Windows and display checks

GW2VR targets the x64 game on Windows 10 and 11. The player build, the optional Windows test kit and live play cover different things. This page records what was actually checked for 0.9.51.20.

## Choosing a layout

- **Match game** keeps GW2's usual window and field of view. This is the default. The wheel in Fixed Mode now reaches [GW2's full camera distance](Desk.md#camera-position-and-pointer).
- To bring chat and the minimap closer, select **Window** in GW2's graphics options. Start True VR and choose **Ctrl+Alt+V → Interface → Aspect ratio → 4:3**. The [layout table](Interface.md#bring-the-corners-closer) lists all six choices. Narrowing the game also narrows the world that GW2 submits.
- **1:1** uses the height of the monitor with a small allowance of one extra column on each side. At 1080p the game has less room for open panels. At 4K, use GW2's own **Interface Size** to adjust game text. The GW2VR menu adapts separately.
- The monitor controls the source layout. The OpenXR eye size is a separate setting. A 4K monitor does not require two 4K eyes. The tested 4K path uses 3840 × 2160 at native render sampling and a standard 8-bit game surface. A source depth image wider or taller than 4096 pixels exceeds the current calibration limit. This can matter if you increase render sampling beyond native at 4K. HDR swap chains remain unverified.

## Render Sampling in GW2

Leave **Render Sampling** at **Native** for the clearest input. The setting
controls how many pixels GW2 draws before it fills the monitor.
[GW2 graphics options](https://wiki.guildwars2.com/wiki/Options#Graphics_Options)
describe the available choices. Changing this setting leaves the display
aspect ratio and the requested OpenXR eye size alone.

Depth Mode builds on the game image and depth. A softer source carries
through to the headset. True VR draws geometry separately for each eye.
It still uses the game's depth, lighting and effects. On a lower resolution
source a thin branch or a shadow can span fewer samples. The pointer maps
the same normalized client position to the HUD and to the actual depth
grid separately. Near a sharp edge a coarser depth grid can sample a
different surface.

### True VR measurement

Six runs of the 0.9.51.26 candidate in one private home instance used an
80 Hz simulated headset in Fixed Mode at 1821 × 1821 per eye (60%).
The character stood still. Only GW2's Render Sampling changed. The order
was Native, Subsample, Subsample, Native, Native, Subsample. Each column
averages the three runs during head turns from 10 to 26 seconds. The
percentiles are averages of the individual runs' percentiles.

| Measurement | Native | Subsample |
|---|---:|---:|
| GW2 world image at capture start | 2560 × 1440 | 1792 × 1008 |
| New stereo pairs/s | 49.93 | 52.08 |
| Distinct scenes displayed/s | 47.93 | 51.39 |
| 95th percentile pair age, ms | 40.72 | 38.22 |
| Elapsed time from submission to observed completion, ms | 11.43 | 9.58 |
| Wait from observed completion to next start, ms | 2.17 | 3.35 |

Subsample used 49% of the world pixels and delivered 4.3% more new pairs.
The submission interval includes competing work and completion detection.
Over 46 of 48 seconds matched by draw count and pose coverage, the result
was similar at 49.89 and 52.11 pairs/s. These are timing measurements.
They cannot establish equal image quality, targeting precision, or the
gain in combat or on a physical headset. The mod leaves this setting under
the player's control.

To verify a matching six-run experiment, point `$trial` at the private
session folder. The check compares each reported world size at capture
start with the plan independently of the eye sizes.

```powershell
python -B tools/SessionEvidence.py $trial --sources 2560x1440 1792x1008 1792x1008 2560x1440 2560x1440 1792x1008
python -B tools/PairRoomTiming.py --start 10 --end 26 $trial
```

## Coverage

On Windows 10, the Release build passed all 238 CTest cases with no skips. The portable kit below repeats a shorter selection. Those counts are separate from live gameplay. The live simulator used development builds with local measurement enabled. The player installer omits the recorder.

| Configuration | Evidence |
| --- | --- |
| Windows 10 Pro x64, build 19045.7291 | Live GW2 at a waypoint on a 2560 × 1440 desktop. Stereo simulator at 60%, 1488 × 1488 per eye. Verified GW2 zoom, 4:3 and 1:1, with the character stationary. Restored the original fullscreen choice. |
| 1920 × 1080, 2560 × 1440, 3840 × 2160 | On Windows 10, hidden native windows and real Direct3D 11 buffers on both the Radeon RX 7900 XT and the WARP software renderer. The tests exercise legacy and flip swap chains. Tests substitute display bounds and DPI. These runs do not require three physical monitors. |
| Windows scaling | Menu bounds, scrolling and footer placement at 100%, 125%, 150%, 175% and 200%, plus 250% and 300% at 4K. Monitor transitions include a negative desktop origin and simulated display and DPI changes. |
| Windows 11 x64, builds 22000, 22621, 26100 and 28000 | Static checks against system exports. Booting the game and running SteamVR on Windows 11 remain outstanding. |

On the live 1440p desktop, 4:3 produced a 1920 × 1440 client and 1:1 produced a 1442 × 1440 client. These two runs produced 370 and 561 stereo pairs. All 116 scenes in the first run and all 209 in the second contained the expected ground marks. The source camera's horizontal coverage at that spot changed from about 102° at 16:9 to 86° at 4:3 and 70° at 1:1. Vertical coverage stayed near 70°. Other game camera settings can change these numbers.

### Changing size with VR running

A separate test switched sizes during one live session. GW2's window and the game image both reached 1920 × 1080 and 1082 × 1080 on the 1440p monitor. The headset stopped receiving fresh scenes after the first change and recovered when the original size returned. The capture stage still expected the old width and height.

The capture stage now checks the dimensions of a completed world image. When those dimensions change, it retires the old scene and fits the camera to the new source. It ignores incomplete images and map overlays. The regression test changes the DXGI swap chain, depth texture, viewport and camera projection in a single stereo session. It includes a resize behind the map and one that changes only the height. With the previous capture code both WARP and the Radeon kept the stale dimensions. With the fix the Radeon delivered fresh stereo at 1920 × 1080, 1082 × 1080, 2162 × 2160, 3840 × 2160 and 3840 × 1600 in sequence. The simulated eyes stayed at 224 × 200 throughout. WARP ran the same sequence with smaller sources. A live repeat with the fix is still needed.

### Pointer and controls

The alignment test draws a synthetic scene at each source size using the GW2VR renderer. The numbers matched on the software and hardware graphics devices. It renders the curved HUD into 640 × 640 test eyes and checks the gold emitter, contact and target independently. Each layout has 60 observations across the two eyes. The error is the largest measured separation of the target center and its predicted position in a test eye.

| Desktop | Five narrower layouts visible | 16:9 visible at neutral gaze | Maximum error on visible targets |
| --- | ---: | ---: | ---: |
| 1080p | 300 / 300 | 56 / 60 | 0.432 px |
| 1440p | 300 / 300 | 54 / 60 | 0.516 px |
| 4K UHD | 300 / 300 | 54 / 60 | 0.465 px |

The widest HUD put some outer markers beyond the test field of view. The counts exclude these from the alignment measurements. Visibility in a headset also depends on the eye projection, seat position and HUD settings. This test does not measure the in-game result of casting a skill while moving.

The standalone menu prepares its font sizes once and selects one for the active client, leaving room for the tabs and footer. It uses [window DPI](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getdpiforwindow) and the available pixels, without changing GW2's process DPI settings. GW2's original window position and style are restored when you leave True VR. GW2VR waits for the actual back buffer dimensions before reporting a layout as active.

### Windows libraries

The DirectX loader supports both DXGI and D3D11. The same numeric export can identify a different function on different Windows builds. For example, DXGI ordinal 18 identifies `DXGIGetDebugInterface1` on the 19045 and 22000 images checked here, and `DXGIDisableVBlankVirtualization` on the 22621, 26100 and 28000 images. The loader resolves numbers through the installed system library's export table and uses the same entry as a named import. The release loader supplied every name and number in all ten DXGI and D3D11 tables checked. In a separate Windows 10 test, the loader’s lookup code matched 353 of 353 numbers to the correct named entry using those tables as inputs. The local tests exercise both types of lookup, including creation of a software graphics device.

The import check covered the player DLL, loader, installer and Good Render. It compared normal and delay imports against the local Windows files and export metadata from [Microsoft's public symbol server](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/microsoft-public-symbols) using the [Winbindex](https://github.com/m417z/winbindex) index. No downloaded system file was run.

| Windows build | Non-runtime imports checked directly | Missing among those checked |
| --- | ---: | ---: |
| 19045, 26100, 28000 | 596 / 596 each | 0 |
| 22000, 22621 | 593 / 596 each | 0 |

The three remaining entries on 22000 and 22621 are installer calls to `version.dll`. Microsoft documents [GetFileVersionInfoExW](https://learn.microsoft.com/en-us/windows/win32/api/winver/nf-winver-getfileversioninfoexw), [GetFileVersionInfoSizeExW](https://learn.microsoft.com/en-us/windows/win32/api/winver/nf-winver-getfileversioninfosizeexw) and [VerQueryValueW](https://learn.microsoft.com/en-us/windows/win32/api/winver/nf-winver-verqueryvaluew) on Windows versions predating Windows 10. Good Render's additional 156 runtime imports resolved against the installed x64 Visual C++ and Universal CRT libraries. Setup checks for the runtime on the destination PC.

## Checking another Windows PC

The optional **WindowsCheck** kit is separate from the player installer. It contains no game client, recordings, settings or game login. A Windows user with a trusted copy can extract the complete folder into a short writable path outside the game and run **WindowsCheck.exe**. The kit checks its files, verifies the installer payload without installing it, runs 21 local tests including resuming stereo after a size change and saves a new `check-…/summary.txt`. The numbered logs are for local diagnosis. Nothing is uploaded. No SDK, headset or PowerShell script is needed on the test PC.

The packaged build passed 21 of 21 checks after extraction into a folder containing spaces, Japanese and accented Latin characters on Windows 10. A copy with missing files stopped before it launched a test. The settings test covers saving, replacing and removing a backup with a Unicode file name.

To build the kit from a complete x64 Ninja Release build including Setup, run the following in an x64 Visual Studio developer PowerShell. Use a new destination folder. Only the listed tests and their inputs are copied.

```powershell
.\tools\WindowsCheck.ps1 -Build $build -Bundle $newFolder
```

### Remaining live checks

1. On Windows 11, test startup through the usual game loader and the installed OpenXR runtime. Check character select, loading, world map, Alt+Tab and return to True VR.
2. Change layouts several times in one live session. Confirm that scenery and ground effects continue to update at each size. On physical 1080p and 4K displays, check the skills, minimap, inventory, ray and menu footer at the display's normal scaling. Test a maximized window and a normal window. Try 4:3 and 1:1. Check the size reported by GW2VR and that the margins do not accept game clicks.
3. Move GW2 between monitors with different scaling. Minimize, restore, stop VR and return to the original window. Confirm that focus stays with the user and the game remains reachable.
4. In a physical headset, compare moving targets and scenery at the sides of the view in all three layouts. Check a short camera turn, a ground skill and a map change. Record the Windows build, GPU, runtime and desktop scale along with any difference.
