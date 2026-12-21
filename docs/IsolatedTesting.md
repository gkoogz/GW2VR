# Testing stereo without desktop input

For daily renderer work, run the offscreen programs locally. `WorldTransitionTests` exercises the real capture, shader calibration, shared resources and stereo path with a synthetic scene and a simulated OpenXR runtime. `GpuStreamsTests` and `SharedLightTests` exercise transfers between D3D11 devices. All three work without Steam, a headset, visible windows or mouse and keyboard input. Omit `--warp` to require the hardware path.

Three additional checks exercise [player updates](Animation.md) on a hardware adapter. One saturates the pose queue, moves and discards dynamic vertex buffers, and changes index topology. The second compares both rendered eyes against an independently generated full scene on the software device. The third runs a moving torso and an attachment through the production capture worker and simulated headset on a hardware device. It checks that connected draws reach both eyes at matching times. These are synthetic characters made from test surfaces. No GW2 assets are included.

```powershell
./build/Release/DrawBatchTests.exe --player-hardware
./build/Release/MaterialTests.exe --player-hardware
./build/Release/WorldTransitionTests.exe --player-hardware
```

The paired software test uses up to two logical processors from the existing process affinity mask so the simulated game and headset can both make progress during high-resolution resizes. Other single-device software checks retain their original limit. All world freshness, heartbeat and timeout checks still apply.

For the recorded Steam Frame target, the following two optional Radeon checks draw at 3,036 and 6,072 pixels per eye. The latter uses only selected poses to keep memory traffic bounded. The headset can request different dimensions on other systems.

```powershell
./build/Release/MaterialTests.exe --frame-100
./build/Release/MaterialTests.exe --frame-200
```

Two more hardware checks exercise the vertex inputs and the complete opaque eye pass. The first changes a texture mip between consecutive draws. The second looks up from behind a synthetic figure through a cutout surface. It compares a full render with an omission control over a circular head motion. The control must reproduce a hole where the figure blocks the desktop camera.

```powershell
./build/Release/InstanceTests.exe --position-hardware
./build/Release/InstanceTests.exe --canopy-hardware
```

Two more tests compare mixed CPU and GPU vertex streams against a complete reference and check the [hidden-surface measurements](Review49.md#hidden-surfaces-in-094928) at a 30-degree camera tilt. The latter uses a standalone in-memory journal.

```powershell
./build/Release/StreamReplayTests.exe
./build/Release/WorldLedgerTests.exe --hardware
```

The test programs write to standard output. Code 77 means unavailable, so a skipped hardware test needs separate investigation. Run one suite at a time. The transition test requires a new frame for a requested pose. The player test requires a continuous five-second timing window. An overloaded machine can miss either deadline. Keep a failed report and compare a repeat under normal load.

## Optional Windows Sandbox check

Use this to test whether the guest exposes the GPU features the renderer needs. A separate sandbox window opens when you start it. After you minimize the window the tests require no user interaction. This profile has no network, clipboard, microphone or camera access. Only its report directory is writable on the host. The profile has absolute paths and belongs on the machine where you generated it.

Build a self-contained test set with the static C++ runtime from a Visual Studio 2022 developer shell.

```powershell
cmake -S . -B build-sandbox -A x64 -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded
cmake --build build-sandbox --config Release --target WorldTransitionTests GpuStreamsTests SharedLightTests DrawBatchTests MaterialTests InstanceTests StreamReplayTests WorldLedgerTests
./tools/New-StereoSandbox.ps1 -Build build-sandbox -Destination C:\GW2VR-Probe
```

To check an ordinary Windows host or guest, run `Bin\Probe.cmd --local` inside the generated folder. It writes the result under `Results`. This uses the same tests as the Sandbox profile. The local runner needs neither Steam nor a running headset and does not enable any Windows features.

On a PC with [Windows Sandbox enabled](https://learn.microsoft.com/en-us/windows/security/application-security/application-isolation/windows-sandbox/windows-sandbox-install), open `Check stereo.wsb`. Check the final line of the newest file in `Results`. A missing report or an incomplete file is inconclusive. Close the guest when finished. It discards its local state.

A pass verifies D3D11 feature level 11, the stereo path, the three player checks and shared transfers. It cannot verify a Steam login, game compatibility, live controls, headset tracking or frame pacing under gameplay load. Windows Sandbox uses [virtualized graphics](https://learn.microsoft.com/en-us/windows/security/application-security/application-isolation/windows-sandbox/windows-sandbox-architecture). Both systems still share GPU capacity. Keep private files, game credentials and the live add-on folder outside these mounts.
