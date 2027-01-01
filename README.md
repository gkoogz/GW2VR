# GW2VR

For maintainers, start with the [GW2VR system reference](reference/README.md). It connects the original game, graphics pipeline, runtime and hardware to the shipped implementation, past trials, their limits and unresolved decisions.

**0.9.51.31 candidate.** The [controller and playtest report](docs/Control31.md) shows how a ray can land on the right button and miss the ground behind it. True VR now extends that ray from the tracked hand. The change has passed simulated pointing and window tests. Physical controller use and ground skills still need confirmation. The public download further down this page is an older release.

**0.9.51.30 playtest.** Choose **Depth** or **True VR**. Enable **Orbit** to turn the camera inside Depth's screen or move around the character in True VR. Each mode remembers its own sensitivity. [Controls and everyday settings](docs/Control30.md) covers the camera adjustments, controller ray, mouse handoff and recommended Advanced options.

**0.9.51.26 performance candidate.** True VR keeps frequently used meshes, reuses more texture storage when memory is available and can wake the renderer as soon as the GPU finishes. Fresh scenes arrived sooner in some comparisons. Fixed Mode at 80 Hz showed little difference at similar workloads. See the [test results, limits and reproduction steps](docs/Performance5126.md). No new settings are required.

**0.9.51.25 test build.** [Smooth head motion](docs/SmoothHeadMotion.md) in True VR now takes a fresher stereo view, keeps Orbit on its pivot through a turn and updates mouse steering between renders. Improved depth checks reduce foreground outlines on distant scenery. To try it, enable **Smooth head motion** in Advanced, then stop and start VR. See the [measurements and limits](docs/SmoothHeadMotion.md#evidence) for what the headset rate means.

**0.9.51.24 test build.** The [character-select model](docs/MapTravel.md) has 30% less stereo depth. Its lighting and the shift you see when you lean follow the same 1.4× scale. The background, portraits, controls, map, loading screens and gameplay keep their previous depth.

**0.9.51.23 test build.** In the standalone install, [head turns keep steering GW2](docs/Desk.md#aim-the-game-camera-with-your-head) while you use VR Settings in Fixed or Orbit. **Picture → World** shows the [combined effect of World size and Stereo depth](docs/StereoDepth.md). Both apply as you drag. Leave World size at **1.00×** and compare **100%** with **120%** while looking past a nearby object. The view stays at the same zoom.

**0.9.51.22.** Character select lights the model separately for each eye, including while you tilt your head. Stereo depth is shared between Fixed and Orbit. Depth Mode remembers a separate value.

**0.9.51.21.** [Character select, loading screens and the world map](docs/MapTravel.md) gained twice the layer separation. The character model has its own depth setting in the renderer as of 0.9.51.24.

**0.9.51.20 test build.** Fixed Mode now [zooms out with GW2](docs/Desk.md#camera-position-and-pointer). Under **Interface → Aspect ratio**, use [GW2's own narrower layouts](docs/Interface.md#bring-the-corners-closer) to see chat and the minimap with less head turning. This build also fixes [ground effects flashing on alternate captures](docs/GroundEffects.md) and a brief blank scene when the world map opens. See [Windows and display checks](docs/DisplayCompatibility.md) for the tested configurations and remaining limits.

**0.9.51.19 test build.** [Character select](docs/MapTravel.md) now draws the selected model separately for each eye on supported previews. [Head tracking while mounted](docs/Desk.md#aim-the-game-camera-with-your-head) can recover automatically after a brief coincident turn. The installer linked below is the previous public release.

[Session recovery](docs/SessionRecovery.md) keeps loading newly encountered materials after long play sessions and restores the camera when two overlapping captures lose their projection. It works automatically.

In **Advanced**, leave **Everyday** selected for normal play. [Favor character animation](docs/SceneryTiming.md) can make characters move more smoothly while you stand still, but new scenery and short effects can appear late. Try **Original timing** if highlights shimmer. In [Depth Mode](docs/Interface.md#depth-mode-theater), the gold ring follows the depth of the game picture and comes forward for controls.

**0.9.51.8** · Experimental Windows x64 add-on for playing Guild Wars 2 in a PC OpenXR headset with a keyboard and mouse. It brings its own loader, menu and [installer](docs/Install.md) and needs no other add-on manager. [What is new](docs/Release518.md) · [Download 0.9.51.8](https://github.com/gkoogz/GW2VR/releases/tag/v0.9.51.8)

**Please replace 0.9.50.3.** GW2 reported an unrecoverable graphics driver error during a combat test with that build. Versions from 0.9.50.4 on omit the extra shader dispatches between individual label draws. The cause of the error is still under investigation.

[Steam Frame](docs/SteamFrame.md) · [Quest 3S](docs/Quest.md) · [Mouse and movement](docs/Desk.md) · [HUD and labels](docs/Interface.md) · [0.9.50.26 character motion, bubbles and clicks](docs/Release5026.md) · [0.9.50.25 turning, pointer and names](docs/Release5025.md) · [0.9.50.24 map, loading and Nexus windows](docs/Release5024.md) · [0.9.50.23 scenery and resolution](docs/Release5023.md) · [0.9.50.22 movement and aim](docs/Release5022.md) · [0.9.50.21 cursor recovery](docs/Release5021.md) · [0.9.50.20 fast turns and ground aim](docs/Release5020.md) · [0.9.50.19 pointer through turns](docs/Release5019.md) · [0.9.50.18 ground targeting](docs/Release5018.md) · [0.9.50.17 clicks, framing and HUD](docs/Release5017.md) · [0.9.50.16 pointer and turning tests](docs/Release5016.md) · [0.9.50.15 continuous HUD](docs/Release5015.md) · [0.9.50.14 sky and GPU timings](docs/Release5014.md) · [0.9.50.13 visibility and timing](docs/Release5013.md) · [0.9.50.12 motion tests](docs/Release5012.md) · [0.9.50.11 character motion](docs/Release5011.md) · [GPU timing](docs/Release509.md) · [Earlier measurements](docs/Release5010.md) · [Rendering tests](docs/Review49.md)

In **True VR Mode**, windows, menus and skills share one gently curved surface. On a 16:9 screen the default upper center sits 20° above eye level and the skill centers sit about 48° below. Use **Ctrl+Alt+V → Interface → Reset HUD position** to try the current defaults. At long zoom **Fixed Mode** uses the available space behind your character to move horizontally back. Aim with the gold ring at the end of the beam.

Names and damage numbers with a reliable depth estimate appear in stereo near their subject. The add-on keeps supported health bars and names together, groups combat digits into hits and separates GW2's own lettering before later panels cover it. During head turns the add-on can use the same corrected camera for the moving character, its label and short particle effects. Each supported name and bar sits on an upright plane in the world. The game still decides which labels to show. See [how the interface works](docs/Interface.md) for controls, tests and limitations.

**Aim with the gold ring.** The faceted wedge follows your mouse across a smaller copy of the HUD curve below eye level. Its tip points toward the target. The beam fades before the ring. If the camera briefly loses its grip, the add-on keeps the mouse position while it reacquires the view. When you click a panel, the ring stays on the control through the press and release. In the world, both eyes use the same estimated contact. Check the game's highlight when aiming through foliage, transparent surfaces or between closely spaced targets. [Pointer controls and limits](docs/Desk.md#camera-position-and-pointer)

**Casting from the keyboard.** Keep your usual bindings and targeting mode. With instant cast, aim at a spot of reachable ground and press the skill key. The add-on returns its camera drag and updates GW2’s target before passing the key through. During an independent right hold the mouse steers while the aim stays at the grip’s starting position. Fixed Mode now keeps its estimate of ground distance through fast turns. GW2 determines the final impact. [Tests and limits](docs/Release5020.md)

## Choose a view

Click the cyan **VR** icon at the top of the game screen (a headset on older releases), or press **Ctrl+Alt+V**. On **Start**, choose **Depth** or **True VR** to start or switch. The **Orbit** switch carries over between them. You can prepare it while stopped. **Next mode** changes just the primary mode.

| Mode | What you see |
| --- | --- |
| **Depth · Orbit off** | A stationary theater with adjustable size, position and curvature. Depth from the game produces stereo for the world and supported labels. Mouse turns move the world inside the screen. |
| **Depth · Orbit on** | The same stationary theater and settings. Head turns orbit the camera inside it. Mouse drags change the direction you return to when you face forward. |
| **True VR · Orbit on** | A separate view for each eye, with head tracking, a seated HUD and experimental 3D labels. The camera uses GW2's own distance and shoulder offset and moves around your character as you look around. |
| **True VR · Orbit off** | The same view, always from behind your character. Scroll over the game to set your distance. Height adjusts automatically. |

**Start VR when a headset is connected** is off by default. When it is on, VR starts in the last mode a few seconds after GW2 is open and in front. **Stop VR** keeps it off until the headset was away. The add-on recognizes a headset by the running SteamVR compositor. With other OpenXR runtimes it may make only a single attempt.

**Interface** holds size, height, distance, curvature and name size. Depth and True VR remember their layouts separately. Each tab keeps the same performance readout at the bottom while you scroll. **Ctrl+Alt+C** recenters the HUD while you face the keyboard. **Ctrl+Alt+B** shows the full game screen when you need a large window. **Keys** changes every shortcut. Side mouse buttons work too.

**Picture** sets the eye image size, from 50% to 200% or as a width in pixels. **Dynamic resolution** below it has four choices: none, light, medium and strong. Each gives up more for speed than the one before: a smaller world while the graphics card falls behind, then also a larger share of the card left to the game, black corners in each eye and, at strong, no edge smoothing. The grey text under the dropdown says what the chosen one gives up, and [the table](docs/Interface.md#dynamic-resolution) has the details. Menus, text and pointer keep the chosen size. [Steam Frame sizing](docs/SteamFrame.md#choose-the-eye-image-size) explains the live numbers.

Both mouse drags now respond sooner to a short stroke. After a left drag, you can pick up the turn with the right button. With independent strafing enabled, the camera waits until you hold right with the mouse still before easing back behind your character. See [steering checks](docs/Review49.md#steering-in-094921).

**0.9.50.14** repairs the black shapes that appeared across the sky below floating islands in a Heart of the Mists capture. It also fixes delayed GPU measurements that could leave **Adapt world resolution to GPU load** without enough evidence to respond. If that option is on, watch the **World** size in the menu. The 3D scene can soften under load while the interface keeps your selected resolution. The [replay and timing report](docs/Release5014.md) includes the last headset session on 0.9.50.13 and the checks on 0.9.50.14. Both fixes carry over to this build.

The [0.9.50.13 visibility changes](docs/Release5013.md) remain active. Each eye can skip retained scenery outside its own view and reflection work behind opaque surfaces. The renderer also reuses unchanged draw bindings and streamlines lighting before refraction.

**Scenery during turns.** In True VR, open **Advanced → Picture details → Scenery limit**. The default is 768 MiB when memory allows. Select 512 MiB for the previous limit, or 1,024 MiB to try a larger history. The menu shows the active limit. Extra scenery can take longer to draw. See the [comparison and testing steps](docs/Release517.md#try-a-different-scenery-limit).

The [scenery catalog](docs/Scenery.md) can briefly keep a stationary object in view during a turn. Live characters and mounts still depend on the current game capture. The add-on cannot recover objects the game has never drawn.

When looking up, GW2 can place its camera below the character while the headset stays above and behind. The renderer now handles additional vertex streams and records [how much scenery the eyes see behind desktop obstructions](docs/Review49.md#hidden-surfaces-in-094928). See also [the foliage and walking checks](docs/Review49.md#foliage-and-walking-in-094927).

In **True VR Mode**, [independent animation updates](docs/Animation.md) can refresh characters and moving parts between full scenes. Unchanged mesh data can remain on the GPU. Both features work automatically. While walking or strafing, both updates check whether the game camera and the objects it drew came from different steps. The player gets priority when the pose queue is busy. Verified moving attachments share a pose with their connected body parts. When filling gaps in the scene, the renderer checks whether a newer pose has already replaced that part of the character. See the [player tests](docs/Review49.md#movement-and-resolution-in-094926) and the [offscreen test setup](docs/IsolatedTesting.md).

## Install and play

1. Close GW2 and run **GW2VR-Setup.exe**. [Install](docs/Install.md) explains what it changes and how to remove it.
2. Connect your headset to a PC OpenXR runtime that supports Direct3D 11.
3. Start GW2, face your keyboard, press **Ctrl+Alt+V** and choose a mode.
4. **Ctrl+Alt+C** recenters the headset. **Ctrl+Alt+B** brings up a screen for menus. **Stop VR** ends the session.

In True VR Mode, left drag looks around your character. Right drag steers while you move. Independent strafing expects A/D to strafe and the left/right arrow keys to turn. The headset can look sideways while your character continues moving. See the [desk controls](docs/Desk.md) for the settings and current limitations.

## Before playing

GW2VR runs inside the game process. It reads MumbleLink data, checks the loaded executable's headers and [reads small sections of code](src/host/Hooks.cpp) to manage hooks. Those hooks change how graphics and mouse calls are handled in memory. GW2VR can also send camera and steering input. Good Render supplies camera and depth data and [reads map position and scale from game memory](third_party/good_render/good_render.h). The installer leaves the game executable on disk unchanged.

This is an independent prototype. Review [ArenaNet’s third-party program policy](https://help.guildwars2.com/hc/en-us/articles/360013625034-Policy-Third-Party-Programs) before using it. It has no endorsement from ArenaNet.

GW2 decides what to draw for a single camera. True VR Mode replays available geometry, steers that camera and can retain recent stationary scenery. Distant objects can still disappear and fast effects can be missing or misplaced. A fresh headset pose can use an older world capture. During [map travel](docs/MapTravel.md), the headset holds GW2’s loading artwork while both eyes prepare. The full map and interruptions can still use a panel. Native headset performance, all graphics settings and all maps remain open test cases.

## Build the headset add-on

Use Windows x64, Visual Studio 2022 with Desktop development with C++, the Windows SDK, and CMake 3.24 or later. Run these commands from the checkout in PowerShell.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DBUILD_TESTING=ON
cmake --build build --config Release --target GW2VR-Setup HeadsetCheck
```

The first configure downloads a pinned OpenXR SDK. `GW2VR-Setup.exe` contains the loader, GW2VR and Good Render. You can set `BUILD_TESTING=OFF` for a player-only build. Both configurations use the same standalone renderer. With tests enabled, a missing Good Render DLL leaves only a clearly named `GW2VR-Setup-Fixture` target for installer tests. Restore the bundled DLL or supply its path through `GW2VR_GOOD_RENDER` to build the player installer. Packaging checks the DLL against the same [Good Render release hash](src/host/GoodRenderRelease.cmake) the host uses at startup.

`HeadsetCheck.exe` shows a standalone courtyard to check the headset without the game. With tests enabled, `GW2VRLab.dll` is available for players who already use another add-on loader. Use only one copy of the add-on.

## Development

* [Renderer and controls](docs/Development.md) covers the main entry points, test targets, and the distinction between game and headset timing.
* [Interface](docs/Interface.md) describes how both eyes share the HUD and how to test label placement.
* [Rendering review](docs/Review49.md) records comparisons and known limitations. Older notes under `docs` describe earlier builds and use their original mode names.
* [Third-party notices](THIRD_PARTY.md) lists the included interfaces and dependencies. The source tree excludes game assets, captures, local settings and per-session observations. The only runtime binary in it is the unchanged Good Render 1.14.1 release file, listed there with its hash.
