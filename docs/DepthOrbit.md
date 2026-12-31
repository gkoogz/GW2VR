# Depth Orbit

**From 0.9.51.30** choose **Start → Depth** and turn on **Orbit**. Adjust the sensitivity here to change how far head turns rotate the camera inside the theater. True VR keeps a separate sensitivity. The [current control guide](Control30.md) supersedes the .29 button layout and cycling order described below.

## Q-026 · Can head turns orbit the camera inside a fixed theater?

This is a fourth mode alongside Depth, True VR Orbit and True VR Fixed.
The screen, HUD and desktop windows stay anchored to the seat. Looking
around moves the game camera inside that screen. Recenter still sets the
seat direction. The two Depth modes use one set of theater, stereo and
interface settings. No new scene renderer, second cache or Action Camera.

### Decision record before testing

The player baseline is 0.9.51.27 at 195967c. The development baseline is
dc787c6. The separate 0.9.51.28 Hero study is neither player nor baseline.
For evidence and limitations see USER-03, DEP-01, IF-013, CTL-01, Q-008
and Q-023 in the [reference](../reference/README.md).

* Compare the same simulated head movement and delayed native camera
  in ordinary Depth and Depth Orbit. Test at rest, on the return, with
  pitch and yaw together, and through a physical click or drag.
* Count accepted camera starts and ordered releases, interrupted starts,
  changes in reported camera direction, desk drift, body movement,
  physical pixel and messages delivered. Require a stable view on a held
  turn and a return near the original heading. Never infer input latency
  from periodic log lines.
* Check the menu, keyboard cycle, saved settings, mode changes,
  no-project periods, map, tracking loss, focus and cursor ownership.
  A hidden cursor from another application or a stale source cannot
  authorize capture. Manual input must preempt a borrowed drag.
* Reject a change that repositions the theater, creates a second click,
  moves the body from head motion, leaves an input held, arms in plain
  Depth, or routes a theater pick through a True VR observer.
* Exercise production code in the input harness, UI tests and software
  stereo renderer first. These cannot establish feel or prove an actual
  game accepted a drag. The separate player gate needs the headset.
  Preserve the prior player, settings and installation receipts. Choose
  Depth to turn off the new input behavior.

## Player behavior

**Start → Depth → Orbit** (called **Depth Orbit** in .29). Face the screen and choose **Recenter** if needed. Close the settings window. Look a little to the left or right, or up or down. The camera turns around the character inside the same seated screen. Look forward to bring it back. Your physical mouse wins a drag, changing the direction you come back to. This mode borrows the game's free look over clear world pixels. An open panel, an unsafe press site or a lost game or headset view can legitimately suspend head steering.

* **Depth** keeps the screen and depth settings and gives the camera entirely back to the player.
* **True VR Orbit** puts the viewer in the world. **Depth Orbit** stays in the theater. It still has the view limits and single-game-view occlusion of Depth.
* The screen's size, curvature, stereo depth and label settings belong to the two Depth modes together. Mouse wheel zoom and physical buttons remain native. A keyboard turn or a real drag changes the center. When the game also turns the body under free look, the controller stops issuing turns. Recenter or demonstrate independent free look with a real left drag.
* A first run never chooses the new mode on your behalf. If reverting to a build older than .29, select **Depth** first. Older builds do not recognize saved mode 3 and can choose Fixed on automatic start.

## Projection and ownership

1. `PlayMode.h` preserves the saved IDs 0, 1 and 2. ID 3 is Depth Orbit. The Start buttons and cycle action use Depth → Depth Orbit → True VR Orbit → True VR Fixed. A failed True VR start always falls back to ordinary Depth.
2. `Session::run` presents the existing theater. Only a successful fixed-screen projection can issue a `TheaterPicture`. A quad, a map, a loading card, a character screen, a failed fit, and a pending geometry scene never count. After XR focus has been acquired, losing it yields to the dashboard. A runtime starting in VISIBLE can still present both eyes.
3. `DepthOrbitRoute::match` requires the same world generation, depth, game input, a fresh world callback and a recently submitted fixed pair. A repeated image retains its original capture time. The limits are 150 ms for submission and the game callback, 250 ms for the source, and 85 ms for the pose. `TheaterHand` bridges a short late frame for physical input only, up to 300 ms. A screen, focus or source transition retires the route.
4. `DepthOrbitLook` reads a copy of the seat-relative VIEW sample. The center belongs to the measured game camera. A tracking epoch invalidates timing and queued motion, never the seat. On first placement or a new map, subtract the current offset from native camera angles. Outside the borrowed drag, add observed native rotation. Keep up to 150 ms of camera feedback out of this sum. A deliberate physical drag takes priority.
5. Each axis ignores the first 1.5° of head rotation and eases into the response over the next 3°. Yaw gain is 0.55 up to 36° and pitch gain is 0.5 up to 24°. These are initial control choices. A 33° horizontal head turn asks for 16.5° of in-game rotation. The controller releases its borrowed free look after settling for 360 ms, also while walking. The geometry renderer's visibility prediction and split right-grip steering stay off.
6. The theater hand addresses the same game client pixel for the HUD and the scene. Its point bypasses the True VR observer transform. When a panel tap falls within 62 ms of our free-look release, its hover precedes the click. Drag travel ends that wait. Unconfirmed UI coverage waits at most 700 ms for a popup in this mode. A confirmed list retains the normal guard. Disabling world-depth labels leaves the menu guard's HUD observation active while avoiding extra label presentation.
7. Retiring a parked geometry session cancels its camera activity. It cannot erase the active theater's center. Stopping the mode and deliberate recentering do reset that center.

## Regression evidence

Measurements below are from local offline software tests on the development branch. They are controls for the algorithms. They cannot establish that a particular headset, sensitivity, environment or GW2 camera preference will behave identically.

| Reproduction | First observed failure | Revised behavior |
|---|---|---|
| 60 game Hz, 90 XR Hz, gain 0.29° per count, three ticks of delay | 32.68° peak and nine starts for a 16.5° request | First improvement to 18.46°. Final rehearsal 17.94° peak, two starts, 0.29° return error |
| Look beyond the edge, then back | 22.10° center error | 12 interruptions including dropped pose, modifier keys, map, loss of focus and geometry retirement within 1.6° |
| 20 right taps during a turn | 17.02° return error | Held error 0.19°, return below 0.01° |
| Native 90° turn with head at 0° or 20° | Controller took back 89.95° | Both centers retained the full turn |
| Measured 54° turn while walking, holding Shift or using a panel | 5.83° survived walking, about 54° was undone on other resumes | 54° retained in each rehearsal |
| Same scene and pose in both theater modes | Risk of steering by turning the screen | Software OpenXR session compared each eye byte for byte in both head-thread configurations. It also checked the screen's change in eye coordinates on a real change of simulated pose. |
| Physical right click during release | Same-tick UI tap, four-second wait on uncertain coverage | Ordered tap, immediate drag, separate relative and absolute input checks |
| Press E immediately after a left press or click during borrowed look | All 16 overlapping cases let E overtake the target selection | All 16 ordered plus four single casts. Delays of 0, 10, 50 and 70 ms, with and without queue processing |
| Resting native camera at −72° or +65° | Moved back to −60.07° or +55.05° | Neither angle acquired a drag. Both returned after a turn |
| Camera physically limited to ±14°, held request for 5.5 s | Seven starts and 49 moves at each limit | Two starts and 19 moves at each limit. Yaw and return still work |
| Slow 2°/s sweep over 12 s | 1.80° largest 100 ms step, six starts | 0.65°, one start, no pitch drift |
| Arrow turn at 165°/s with a five-tick camera tail | 13.70° error on the first return | Arrow and A, both with immediate and delayed camera, five repetitions per case, all within 0.3° |

### Input details for future changes

* The pitch reference comes from the midpoint of the surface actually submitted for that pair, including screen height and distance. The camera keeps a steep native elevation. The −60° to +55° interval only limits added travel. At a hard stop two matching failed responses suppress further pushes in that direction. Backing off clears the stop. This does not change True VR's range.
* A turn key or native drag takes control. For A and D the controller also requires a measured change of body direction. Strafing without a turn continues to work. Count avatar rotation only once over a keyboard turn. Switching to delayed camera deltas in the middle of the turn counts part of the turn twice.
* A temporary whole-screen pause preserves the center and releases input. Stop, Recenter, a different map and an explicit switch to another main mode establish a new center. Closing the menu while already facing a side preserves the current game view on entry. To set a different forward direction use Recenter.
* In a continuously visible session, losing XR focus yields control. A fully hidden session retires both the pose and the picture. When the runtime starts presenting again, the controller waits for a current pair and pose and for GW2 to own the foreground. An old frame or dashboard alone cannot grant control.
* In the map transition software fixture, two runs failed before this change to the test harness. The old .27 player sources passed in 63.89 s and the unchanged .29 candidate then passed in 67.34 s. The simulator now retires each submitted pair even for a held pose. It passed in 67.6 s under the original 90 s timeout. The precise cause of the earlier stalls remains unproven. No waiting or readback was added to the player.

Source and test revision [1ad6bc6](https://github.com/gkoogz/GW2VR/commit/1ad6bc6d5c1c85f6056f60a1d2aafca1de7a8f63). The controls exercise the same code with fake inputs, feedback and two software eyes. A test of message order cannot establish in-game spell placement.

### Player package and installation

The 0.9.51.29 standalone Release candidate passed all 68 selected offline
checks. The [DO29V record](../reference/events/theater-playtests.jsonl)
identifies the verified installer, all five managed files, the tested
rollback and the prior setup digest. It excludes the simulator and Hero
recorder. The equipment preview study remains separate.

After that rehearsal, the same setup upgraded a local 0.9.51.27
installation with GW2 closed. All five installed files matched the
rehearsal. Eight preference and runtime checks matched the pre-install
values. The earlier log boundary and rollback setup were retained locally.
This verifies deployment. The first real .29 camera turn still needs a
headset check.

### How to reproduce and what remains unknown

Use the CTest cases `DepthOrbit`, `DepthOrbitStereo`, `RightClick`, `WorldTransitionSoftware`, `HeadSampleSoftware`, `TheaterRaySoftware`, `EyeResolution`, `Ux` and `LabRetry`. The first exercises the production queue, a simulated camera with delayed Mumble feedback and a virtual clock. The second runs the actual projection, two software D3D devices and a fake OpenXR runtime, with a simulated desktop. It also checks the dashboard, repeated frame expiry and recovery. No remote input or paired headset is involved.

The next discriminating check is a real headset session in a quiet spot. Test a gentle look to either side and back, hold it while walking, then make a native turn. Confirm whether GW2's camera preferences pull the camera back when the borrowed left drag ends. Try a short real left and right drag. Open and dismiss a popup. Check that the camera yields, both eyes stay in the same screen, and the screen and hand survive a return from the map. Stop on body coupling, unexpected movement, missed input or screen drift. Switch to **Depth** to return immediately to an unsteered theater. Preserve the normal player settings on rollback. A physical playtest remains open.
