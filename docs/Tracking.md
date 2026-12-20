# GW2 VR 0.9.5 · Point the game camera where you look

For the current release see [desk controls](Desk.md#aim-the-game-camera-with-your-head). The measurements and control names below describe earlier experimental builds.

**Lion’s Arch, Steam, simulated OpenXR headset.** The cliff above the gate and the upper part of a right-hand roof came back in both eyes when the game camera followed the simulated head. The observer stayed 2.8 m behind the character along the original heading and 1.9 m above the character base. The physical free-look feature still needs hardware testing. The stationary trial turned the character too.

## Keep walking while you look around

Use **left drag** to orbit the camera while keeping your direction of travel. Release left before using **right drag** to steer the character. The Lab leaves WASD, strafe, turn and all game bindings alone. GW2’s [default controls](https://wiki.guildwars2.com/wiki/Controls) changed in August 2022. A/D now strafe and Q/E turn. Older or customized layouts can differ. No remapping is required.

Turn off **Use either mouse button to change direction** in [GW2 options](https://wiki.guildwars2.com/wiki/Options). That option makes both buttons steer the character. **Use Free Camera** can help if the view snaps back during movement.

**Last hold** shows the camera and character yaw changes separately. A good shoulder check shows a large camera angle and little character rotation. If both move together, the Lab pauses the mapping. It looks for at least 6° of camera movement and 8° of character movement in the same direction during horizontal input or within 250 ms of it. This check can also pause on a deliberate simultaneous turn. Some rotation may occur before it stops. It cannot undo a turn. The stop was checked against a replay of the stationary turn measurements.

## Try it in Material Lab

1. With GW2 closed, place only **GW2VRLab.dll** from this package in the game's **addons** directory. Keep Nexus and [Good Render](https://raidcore.gg/gw2/addons/good-render) enabled. Keep the standard GW2VR and simulator DLLs out. Start your PC OpenXR runtime. Run **HeadsetCheck.exe**, then exit it before starting the game. [ArenaNet’s third-party policy](https://help.guildwars2.com/hc/en-us/articles/360013625034-Policy-Third-Party-Programs) applies. This experimental build has no ArenaNet endorsement.
2. Start in a quiet public PvE area on foot. Use ordinary left-button free look. Use standard Windows mouse buttons, a zoomed-out third-person view and an open path. Keep your mouse clear of NPCs, menus and targets.
3. Open **Ctrl+Alt+V**, choose **Immersive**, start VR and enable **Keep heading when the camera turns**. Face forward with the game and headset aligned, then recenter with **Ctrl+Alt+C**.
4. In **Material Lab**, leave **Combine camera angles** off. Enable **Follow my character** and press **Start walking test**. This enables **Remember scenery as I move**, automatic refresh and a level horizon, with a ceiling of 18 world updates per second. Keep still until the first live capture appears. Shadow scenery is optional. Start with it off to minimize load.
5. Check **View inside GW2 cone**. Each value is the percentage of the eye image whose points at that axial distance lie within the captured game camera’s four side planes. The panel reports the eye with less overlap at each depth. The calculation includes eye offset, lean, pitch, roll, asymmetric lenses and the different camera pivots. The game may still occlude surfaces inside, or submit meshes that extend beyond the field.
6. Enable **Hold left mouse for headset free look**. Close the panel with **Ctrl+Alt+V**. Start with a visible cursor, look forward and physically hold the left button over the world. If needed, nudge the mouse just enough to enter free look. Wait briefly for the cursor to hide and the hold to establish a neutral pose. Keep the mouse still. Turn your head slowly about 45°, pause for half a second, then release. Release immediately to stop input.
7. Reopen the panel. **Headset sensitivity** offers **Use measured yaw** if the camera moved at least 25° and the reading settled. Repeat with a gentle pitch change of at least 12° for **Use measured pitch**. Select **Match inverted camera pitch** if appropriate. Lower degrees per count turns the game farther. The panel shows the last hold’s mean field overlap sampled on game frames. Re-align and recenter between attempts if the headings drift.
8. Only try a short walk if a stationary head turn moves the game camera independently of the character, both eyes remain stable and releasing immediately stops input. Stop if the view stutters, turns twice, or causes discomfort. The observer has no collision detection. **Return to live depth** leaves the geometry view. Uncheck free look to disable the mapping.

### How the hold works

Free look starts disabled each session. A real OpenXR VIEW pose drives relative Windows mouse movement during a physical left-button hold. The Lab sends no buttons, keys or absolute cursor positions and requests no focus changes. It reads the camera direction through Nexus MumbleLink. Feedback measures response and sensitivity. It never schedules turns or chases a target after the head stops. Changing sensitivity starts with a fresh neutral sample.

The hold requires the focused game window, a hidden cursor after the initial press, public PvE, no mount or combat, closed Lab panel, live character follow and fresh data. A missing pose, changed tracking origin, source scene over 250 ms old, camera interruption or response failure pauses the mapping. A fresh hold is required. Each axis has a separate check for 12° of accumulated requested motion without a 0.4° camera response after 120 ms of grace. Pitch limits can trigger it. Keep the mouse still during calibration and allow feedback to settle for at least 200 ms before release. Camera acceleration, sensitivity, raw-input handling and recentring can all affect the result. A physical mouse hold can still perform ordinary game actions.

## What the live tests established

GW2’s camera can orbit a long distance while the player remains in place. During this test its maximum displacement from its starting point was 29.67 m. The player moved 0 m. The VR observer uses the avatar position and a locked heading. Each eye is transformed back into the camera recorded with that particular geometry capture. Updating the game camera changes which surfaces GW2 submits. Updating the headset changes how those surfaces are drawn.

The stationary simulator used the game's Turn Left action through a temporary Nexus mapping and tracked measured yaw. It requested 720° across two passes. At the final logged sample GW2 had turned 710.26° and the character 715.20°. This simulator-only action is absent from the Lab DLL. Earlier game-only mouse messages with either button produced 0° movement over 45 fresh feedback updates each. The physical headset mapping is a separate path. The temporary add-ons and binding were removed and the original files checked after shutdown.

| Rear sample | Heading difference | Primary depth pixels | Estimated field overlap at 5 m | At 100 m |
|---|---:|---:|---:|---:|
| Game facing forward, pose 28 | 180° | 67.5% | 27% | 0% |
| Faster turn, pose 106 | 18.1° | 97.1% | 100% | 90% |
| Slower turn, pose 126 | 3.0° | 97.4% | 100% | 98% |

**Depth** counts pixels with a primary depth sample before supplemental shadow geometry. Sky can legitimately have no depth. The fixed camera reached 85.1% with shadow surfaces included. These percentages cannot measure the fraction of a whole map that was drawn.

**Landmark check.** In each 1120 × 1000 eye, the cliff rectangle at x 380–729, y 6–75 and gable at x 810–856, y 65–109 went from zero primary and final depth hits to 24,500 and 2,115 primary hits respectively in both turned views. After correcting for the slight yaw difference between turns, at least 99.05% of those depth samples agreed within 2% or 0.8 m, whichever was greater. The older whole-scene registration check failed on a separate right-gate region. This is local evidence. The camera-facing-forward scene frozen after the turns lost those two landmarks again.

**Field estimates** use the 102.46° × 70.02° game field and simulated 83.97° × 77.57° lenses. The trace omitted the full per-frame camera transforms. The offline estimate assumes a centered orbit at fixed downward pitch and zero roll. It infers an orbit diameter of 29.64 m. The new Lab meter uses actual captured transforms. At distance the horizontal margin was about 9.24° per side, while the game had less vertical coverage. At faster turns the source view can fall behind. The estimate describes overlap at a given distance, independently of the recorded depth.

### Motion and timing

| Live sample, 5 seconds | Stereo pairs/s | Distinct source scenes/s | Median scene age |
|---|---:|---:|---:|
| Stationary, faster yaw | 89.8 | 15.6 | 106.8 ms |
| Stationary, slower yaw | 89.9 | 17.2 | 92.7 ms |
| Separate walk, game facing forward | 89.6 | 14.4 | 100.0 ms |

The slower stationary window had 44 intervals above 16.67 ms. Its 95th percentile interval was 19.46 ms. The simulated display can refresh its view of older geometry between new world captures. These timings do not establish hardware headset latency or smoothness.

The 37.73 m walk tested GPU transfers while the game camera remained forward. In its first five seconds, 56,483 accepted vertex draws stayed on the GPU. Other input data still used CPU staging. The larger transfer pool reserves about 80 MiB more across both D3D devices. In this walk, gaps remained behind the player. No live run combined independent free look with walking.

### Verification

All 56 Windows Release tests passed. These include D3D11 replay, eye transforms during a moving orbit, cone clipping against an independent ray grid, simulated OpenXR sampling, response loss on each axis, calibration settling, and Lab startup and shutdown. None of the automated tests establishes that the game accepts physical headset mouse motion. A practical next check is to walk straight while looking left, behind and right, comparing the character heading, cone overlap and primary depth of the previously missing wall.

The GIFs alternate eyes every 400 ms for inspection. The rear comparison is from stationary poses 28 and 126. The turning GIF uses 13 samples from the slower stationary sweep. The walking GIF is the separate fixed-camera control. All retain the actual captured scenery, including the close pet.
