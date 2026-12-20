# Phase 1 · Rendering and verification

The standard renderer and the experimental Lab have separate camera paths. [0.9.5 tracking](Tracking.md) covers the Lab’s optional headset input, character heading check, anchored observer and per-eye camera field estimates. The standard renderer leaves input unchanged.

## Source layout

This is a separate local project based on Garret's TexRip master at `2b245fcf9342301364cc4776daee9ede6c8b9e4c`. The original repository is unchanged. [Pipeline.md](Pipeline.md) traces the DirectX hook. [Walking.md](Walking.md) covers automatic scenery retention in 0.9 and the simulated walking test. [Orbit.md](Orbit.md) covers the 0.8 live four-angle tests and timing. [Transfers.md](Transfers.md) covers 0.7 GPU transfers, timing and angle capture. [Performance.md](Performance.md) covers 0.6 game-thread readback, transfer, lighting, and timing. [Rendering.md](Rendering.md) records the 0.5 Steam tests and cleanup. [Native.md](Native.md) covers 0.4. [Progress.md](Progress.md) covers the earlier silhouette tests.

- **Addon.cpp** adapts TexRip's Nexus v6 lifecycle, shared ImGui 1.80 context, window, Configure checkbox and key registration. The original image index, hashing, highlighting, extraction, replacement and package code are absent. The standard DLL installs no extra DirectX detours. The opt-in Material Lab and simulator builds observe D3D11 through Nexus. The local signature is `0x47575652`. No automatic updater or remote registration is configured.
- **Bridge.cpp** copies world color and R32 linear depth at Good Render's world-finished callback. It keeps the camera's vertical FOV, aspect and far distance with that frame. [Nexus post-render](https://raidcore.gg/gw2/guides/tools/nexus/addon-development/rendering-and-imgui) adds the final image and clears pending depth. The implementation expects the callbacks to be serialized on the render thread. Missing world data, maps or invalid lenses cause screen fallback.
- **Session.cpp** owns the OpenXR worker, adapter check and frame loop. Two separate D3D11 devices share images through a single slot and keyed mutexes. The producer skips busy slots. Texture copies and explicit Flush calls can still cost GPU time. An unresponsive driver or runtime can delay shutdown.
- **Project.cpp** implements the single-frame reconstruction and estimates directional coverage. **Blit.cpp** retains the separate flat and optional depth screen modes.
- **Scene.cpp** generates the courtyard mesh and shaders. **ReferenceFrame.cpp** renders one 1920 × 1080 view at 1.2 radians vertical FOV with linear axial depth. **DesktopPreview.cpp** and **HeadsetCheck.cpp** let you compare full geometry and reprojection from the same observer position.
- **Survey.cpp** samples the reported graphics state for one frame on request, including when the VR worker is off. See [survey instructions](Pipeline.md#survey-one-live-frame).

## What the headset receives

An immersive frame uses [xrLocateViews](https://registry.khronos.org/OpenXR/specs/1.1/man/html/xrLocateViews.html) at the predicted display time. The worker keeps the supplied orientation, position and asymmetric field of view for both eyes and submits one [projection layer](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrCompositionLayerProjection.html). The app removes the recentered position and yaw from its own rendering coordinates. It submits the runtime's original LOCAL poses to the compositor. World scale divides the eye offsets and head translation. Invalid eye tracking suppresses projection until tracking recovers.

The courtyard uses a 1.8 m observer height. Its traveler is three metres ahead. Each eye runs an independent depth-tested geometry pass. The two eyes share static mesh and shadow data. The scene has geometry behind the observer, so turning around can reveal it.

The observer follows GW2's camera position. Heading.h can anchor the axes at recenter so the headset controls world orientation. The add-on leaves zoom, collision, steering, aim and visibility selection alone. The view still inherits movement and sudden zoom changes. The HUD is estimated from differences between final and pre-HUD color and placed two metres away in the forward camera frame. This works best with matching SDR colors and resolution. It cannot reliably separate transparent UI from postprocessing.

Surround.cpp stores up to eight recent directions in memory. For camera movement plus eye offset under 30 cm, each output pixel traces a ray back into the earlier view and refines the depth three times. The minimum accepted depth ramps from 2.05 to 4 m with motion. Larger offsets use a 240 × 135 cell mesh that rejects large depth jumps and depths below the greater of 4 m and the camera displacement plus 1 m. Both paths use reverse depth testing to keep the nearest remembered surface per eye. Views more than 25 m away expire. The live frame takes precedence. At most 32 million color/depth pixel pairs are retained, about 256 MB before additional render targets, swapchains and driver allocations. At 2560 × 1440 this fits eight views.

The bridge changes generation on loss of world data or a long gap between frames, including when its shared slot is full. The reader rejects stale generations. After one second without new game data the worker drops the old image and waits for a fresh frame. Standalone calibration deliberately keeps its stationary source. Sustained flat output releases unused world and depth copies.

## Reconstruction math

In the recentered camera space the observer looks along −Z. A headset ray has origin O and direction D. A source point at positive axial depth d lies on Z = −d. The ray intersects that plane at t = (d + O.z) / (−D.z). Projecting that point onto the original camera gives a texture coordinate made from a direction term plus an offset proportional to 1/d.

The shader samples linear depth along the possible displacement, starts from the closest candidate and refines the intersection three times. On a depth discontinuity the solution can oscillate. For an unresolved gap it borrows the farther sample and softens the result. No single-frame method can see a surface hidden in the original render. Missing directions fade to a dark background. They never wrap to the opposite edge.

The coverage indicator samples a 32 × 32 grid of eye rays for each eye before translation, antialiasing, lens distortion or the border fade. It reports an angular estimate. It cannot measure occlusion holes, object accuracy or headset comfort.

## Build and reproduce

### Software rendering checks

The 18 checks include a WARP fixture for the two optional GPU readiness checks. It exercises calibration, disordered callbacks, early and late completion, interruption, a missed opportunity and duplicate callbacks. See [capture timing](CaptureTiming.md) for live measurements.

After configuring a build with tests enabled, use this subset to test without Steam, GW2, a headset or the physical GPU. It includes the one-use recorder guard, frame timing, shared light, geometry transfers, stereo motion, maps and dry shorelines. It uses D3D11 WARP for graphics. A pass establishes software behavior only. A skipped test means a required capability was unavailable.

```powershell
$env:_CL_ = "/MP1"
cmake --build build --config Release --parallel 1 --target AuditRunTests AuditRuntimeTests SharedLightTests GpuStreamsTests LabTests WorldTransitionTests LitStereoTests DrawBatchTests
cmake --build build --config Release --parallel 1 --target StrafeTests HeadHoldTests MouseHandoffTests HeadMouseTests CameraDriveTests HeadingTests WalkAnchorTests CameraBudgetTests CameraAimTests
ctest --test-dir build -C Release -L "^offline-vr$" -j 1 --output-on-failure
```

The **Strafe** test runs the game-window message handler, relative mouse path, headset controller and desk transform against a simulated client. The test target replaces OS input with an in-memory queue at compile time. No game, runtime, accounts or real key presses are involved. For a detailed run, execute `build/Release/StrafeTests.exe --trace` in a scratch directory. This overwrites `strafe.csv` with per-frame samples and `strafe-runs.csv` with the 180 paired trial summaries. Angles are degrees. Positive game yaw turns left. A strafe value of −1 means A and +1 means D. The time, age and step fields are milliseconds. See [the motion comparison](RenderingReview.md) for the assumptions.

**DisplayPan** uses the same executable. Run `build/Release/StrafeTests.exe --display` for twenty timing, camera and sensitivity profiles. Use `--display-trace` for the same checks and a representative subset in `display-pan.csv`, overwritten in the working directory. The profile number follows the order in `tests/DisplayPanTests.inl`. Each row samples the latest available captured view at a display refresh. This can repeat a scene. The display clock, source tick and keyboard actuation can all differ. See [the field test and replay design](StrafeMotion.md).

**Frame handoff** · While the runtime waits for the next frame, the existing XR rendering thread can start importing one completed immutable scene. The helper only calls `xrWaitFrame`. It finishes before the frame begins or the session is destroyed. If the helper cannot start, the renderer uses the inline wait. Both eyes change scene together. The software lab tests deliver a packet after the preceding pair and again during a blocked wait.

### Full build

Use x64 Windows, MSVC 2022 C++ Build Tools, a Windows SDK and CMake 3.24 or newer. From the source folder with CMake on PATH run

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel 8
ctest --test-dir build -C Release --output-on-failure
```

Release outputs are under `build/Release`. Configure fetches the [Khronos OpenXR SDK 1.1.65](https://github.com/KhronosGroup/OpenXR-SDK/releases/tag/release-1.1.65) with a pinned SHA-256. To use an existing extracted SDK add `-DFETCHCONTENT_SOURCE_DIR_OPENXR=C:/path/to/OpenXR-SDK-release-1.1.65` to the first command. The loader is static. The simulated runtime is linked only into tests and the isolated GW2VRSim diagnostic DLL. To reproduce the courtyard images run `SceneTests.exe --preview` in a scratch folder. It writes BMPs there.

For an ordinary build add `-DBUILD_TESTING=OFF`. Only GW2VR.dll belongs in the normal add-on package. The test-only GW2VRSim.dll activates after two seconds in gameplay. With Nexus hooks active it holds a neutral view for 5.5 seconds, then measures 42 one-second poses. It observes indexed draws, input layouts and shader creation through Nexus, calibrates the first batch on WARP, and submits textured draws on a separate hardware device. Starting at 27 seconds it requests fresh batches for two 4.7-second intervals, leaving 300 ms per interval for completion. The first limits capture requests to one per 80 ms. The second measures throughput without that timer. One capture may overlap private-device resource creation after the XR thread imports all shared surfaces. Only complete scenes are switched between pairs. The final five poses alternate conventional staging and GPU transfer while holding CPU copies on a worker. Configure with `-DGW2VR_SIM_COMPARE=ON` to add two consecutive 4.7-second measurement windows and eleven additional frozen views. Instead use `-DGW2VR_SIM_PAN=ON` to wait up to 95 seconds for a stationary right-drag sweep. Pause at each quarter turn, then return to the initial heading. The simulator finishes the pan early once the four views are in. This mode adds paired replay benchmarks and fixed-pose comparisons. See [Orbit.md](Orbit.md) for the separate live-front measurement. For the standalone [Lion’s Arch walking diagnostic](LiveWalk.md), configure `-DGW2VR_SIM_WALK=ON` without PAN or COMPARE. This build waits for a stationary capture click, then measures avatar movement after the walking cue. It offers an optional single forward press in response to a second click. All three switches default off. The simulator writes aggregate results to `addons/GW2VRSim/report.txt`. Configure with `-DGW2VR_SIM_MIRROR=ON` to show a temporary local window with selected game eye views during the live simulation and extend the final hold by ten seconds. For an L/R recording use `-DGW2VR_SIM_EYE_PAIRS=ON` without the mirror. This test DLL uses 1120 × 1000 symmetric lenses and writes the selected composited simulator views to `eyes` under the CMake build directory. Both options default off. The Lab and ordinary add-on exclude both options. SimHost tests the protocol offline with no Nexus hook service. The ordinary DLL contains no draw interception or replay experiment. GW2VRLab.dll is an alternative build linked to the real OpenXR loader. See [Material Lab](MaterialLab.md).

## Local results · 17 December 2026

Windows x64 Release build, MSVC 19.44, Windows SDK 10.0.26100.0. This PC has a Radeon RX 7900 XT. The following tests run outside GW2. The live client tests used a simulated headset.

| Test | What passed |
| --- | --- |
| Blit | WARP pixel readback for panel stereo direction, convergence, HUD, mouse ring and sRGB. |
| Host | The actual DLL loaded and unloaded twice in the same mock Nexus host with real ImGui 1.80. Menu, keys, Configure and cleanup worked. |
| HostRetry | Start VR, missing-runtime message, Try again, swapchain resize and unload. |
| Bridge | Two hardware D3D11 devices. Exact color and depth copies, dropped frames, map fallback, resize, adapter mismatch, simulated mono and stereo session lifecycles. |
| MissingRuntime | The actual OpenXR loader reported the absent runtime twice under a process-local test override. |
| CalibrationChart | Hardware chart publication and missing-runtime handling. |
| Scene | WARP checks of six viewing directions, asymmetric eye projection, recenter and measured disparity. |
| Projection | Real GPU and simulated OpenXR peer. Predicted poses and FOV, independent projection targets, tracking loss and recovery, leaning, full turns, fallback, resolution change and switches between the three display paths. |
| Survey | Synthetic WARP bindings, FOV, target and depth sizes, constant-buffer sizes, callback order, timeout, state preservation and resize. |
| Reproject | A simulated 16 cm lean shifted a marker 16 pixels at 2 m and 4 pixels at 8 m. The HUD stayed at its own 2 m plane. Opposite lean, asymmetric lens, rear fade and settings migration passed. |
| Desktop | Hidden D3D11 window, resizing, lean, live mode comparison and recenter. |
| CameraCheck | Consistency of the camera axes, field of view, projection, combined matrix and malformed data handling. |
| Replay | Stereo disparity, asymmetric lens, snapshots of changing constants, culling at 90° and 180°. |
| Linkage | Reflected vertex outputs matched geometry shader inputs on WARP for eleven synthetic position registers from 0 through 10. |
| Indexed, IndexedSingleThreaded, IndexedHardware | Synthetic triangle on WARP and the Radeon, read-only draw counts, private context state, two silhouette centers 16 px apart and a check of the original output. |
| SimHost | The actual test DLL in a hidden Nexus host with synthetic world and depth, eight head poses, projection submission, cleanup and resize. |
| Observer, Heading | Asymmetric lenses, clip transforms, reversed depth, head translation, camera orientation changes, reset and invalid inputs. |
| Surround | Camera headings, depth rejection and occlusion, pose changes, lifetime, memory limits and alternating eye dimensions. |
| ShaderLink | Generated geometry shader inputs, varied vertex output registers and rejection of incompatible signatures. |
| StereoReplay | Twenty synthetic eye renders compared with fresh geometry and depth. [Details](StereoReplay.md). |
| DrawBatch | Separate-device replay of two calibrated depths, exact disparity, invalid index rejection and preserved bindings. |
| Material | Original sampler, texture colors, occlusion, eye displacement, unbound textures, simplified color shaders, signature checks, cutouts and rejection of unconverted programs. |
| SurfaceStereo | Depth-checked world colors on a perspective-correct mesh. |
| Turn | Heading-locked sweeps, pitch, missing directions and history expiry. |
| Lab, LabHost, LabRetry | Native material packets on a simulated runtime, forward and rear views, eye motion, restoring live depth, DLL reload, UI and missing runtime. |
| Instance | Shared mesh with three transforms and texture coordinates, opposite draw orders, depth and disparity, culling, truncated streams and byte-level cache invalidation. |
| EyeDepth | Opposite-eye depth agreement for known planes, rotated views, lens asymmetry, mismatched depths and invalid samples. |
| AngleSweep | Stability, motion thresholds, direction spacing and translation limits. |
| GpuStreams | Hardware tile transport, changing vertex bytes and CPU fallback for calibration. |
| StreamReplay | Eight exact eye color and depth comparisons across hardware devices. Invalid ranges and old tickets are rejected. |
| SharedBlocks | Byte comparisons across ten compressed texture views and a real sampled mip with a busy transfer page. |
| MatchedFrame | Paired color and linear depth on separate D3D11 devices. |
| LitStereo | Scene color transfer with depth validation, sky rounding, foreground recovery, occlusion protection, asymmetric multi-view projection, lifetime checks and off-camera haze. |
| ViewWatch | Simulated second camera in one post, ordinary turns in separate posts, 64 mm displacement, invalid data and restart. |

HostRetry, Scene and Projection also passed five consecutive runs each. The hardware tests exercise real D3D11 graphics resources. The projection tests use simulated poses and compositor behavior. No performance or comfort claim follows from these tests.

**Measured comparison.** At 960 pixels wide, 90° horizontal FOV and 64 mm eye separation, a point 3 m away should shift 10.24 pixels between eyes. The traveler's hood measured 11 pixels in geometry and 10 in reconstruction. The initial reconstruction shifted only 6 pixels, which revealed a silhouette error. The test now guards against that regression. At a 30° right turn, only 64.1% of rays remained inside the source view in this configuration. About 63.6% of the image pixels cleared the darkness threshold. These are synthetic scene results, not measurements from Tyria.

## Remaining physical headset checks

Start with headset mode 1. Check scale, eye order, stationary world landmarks, translation and recentering. Use mode 2 at the same head angle to reveal missing coverage. Compare runtimes and headsets separately.

In a quiet PvE area first survey a frame and record the actual game lens and surface formats. Test idle, Screen and Immersive modes from one position. Compare frame times, skipped copies and headset timing. Check the mouse, UI, transparent effects, character edges, map transitions, loading screens, window resize, headset sleep, session restart and add-on unload. If the world data or registration is wrong, the survey and screenshots of visible artifacts will help distinguish the failure from a runtime issue.

Before any distribution, confirm signature availability and review [Raidcore's add-on policy](https://raidcore.gg/gw2/addon-policy) including AI assistance.
