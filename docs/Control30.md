# Controls and everyday play · 0.9.51.30

## Controls in the player

Open **Ctrl+Alt+V → Start**. Pick **Depth** for the stationary theater or
**True VR** to stand in the world. The **Orbit** setting follows you when
you change modes from Start, quick controls or Next mode. Toggling it
while VR is stopped saves the preference. Pressing a main button starts VR.

| Orbit | Depth | True VR |
| --- | --- | --- |
| Off | Use the mouse to turn within the seated screen. | Fixed keeps your seat behind the character. Turn your head to look around. |
| On | Turn your head to move GW2's camera inside the screen. Close settings to steer. | Move around the character along the game's camera arm as you look. |
| Sensitivity | Changes the amount of camera rotation inside the screen. | Changes the path around the character. The headset still tracks one to one. |

Turn Orbit on to adjust its sensitivity from 25 to 200%. The two sliders
are independent. Both start at 100%. A saved 0, 1, 2 or 3 opens respectively
as Depth, True VR with Orbit, True VR Fixed or Depth with Orbit.

In **Picture → Player camera**, after Resolution, try +0.50 m to sit
higher or −5° to look slightly down. Height moves the seat vertically by
up to 5 m either way. Angle pitches the view up or down by up to 30°.
**Center camera offsets** returns both sliders to zero. The camera still
respects collision constraints. These are True VR settings. Depth has
one game camera and one depth image. Moving its theater under Interface
can change where the screen sits, but cannot reveal a hidden surface.

Under **Mouse**, **Aim with VR controllers** starts enabled. Move either
tracked hand deliberately toward a menu or world target. The trigger or
Select button sends a primary click. Release a trigger held during
connection before trying to click. Moving the mouse takes control back.
While aiming, the gold beam starts at the controller. Keep using the mouse
for steering, right-click and external desktop windows. Buttons are
delivered only to the active game or its add-on controls. The physical
mouse and keyboard still work without a connected controller.

## What to leave on

Use **Advanced → Use recommended settings** if a previous experiment
is still selected. The button appears when at least one value differs.
It changes only this tab, including the flat fallback screen. It leaves
your HUD layout, headset resolution, world scale, camera and bindings
alone. Existing profiles retain saved choices across an ordinary upgrade.
New player profiles and Restore defaults start with the values below.

| Choice | Recommended | Reason and tradeoff |
| --- | --- | --- |
| Scenery timing | Everyday | Full speed scenery with Automatic lighting. In a [stationary trial](SceneryTiming.md) Favor character animation delivered 54 distinct poses per second against 36, at the cost of fewer fresh scenes. During wide turns both delivered about 34. The slower scenery option can miss brief effects. |
| Custom scenery collection | Full speed | Collect each eligible view. Balanced and Favor animation leave extra time for poses when still. |
| Custom lighting | Automatic | Reuse compatible lighting when budget and timing allow. Try Every frame if highlights flicker. Per scene forces the experiment even when costly. |
| Smooth head motion | On | Turn between new world frames using updated poses. Fast turns can expose uncovered edges. Stop and start VR to change this worker. [Limits](HeadsetPressure27.md) |
| Smooth character motion | On | Fill gaps between captured body poses. A [saved pose comparison](Playtest5126.md) reduced unchanged times from 274 to 139 on identical inputs. Turn off if joints or equipment split. This does not double the game's frame rate. |
| Prepare the next scene early | Off | A second capture in flight consumes more memory and can add latency. Enable only for a comparison if scenery falls behind in motion. |
| Keep scenery outside the view | On | Reduces holes on turns. Recently changed static scenery may linger. |
| Scenery limit | 768 MiB | All 704 measured extra views in a [saved scene](Release517.md) fit. 1,024 MiB added none in that sample. Try 512 MiB on a constrained system. |
| Texture detail | Adaptive | Request extra detail on selected colour maps and reduce it under transfer pressure. High can include more secondary maps. This changes material copies independently of headset resolution. |
| Effects and Smooth edges | On | Preserve magic, water and glass and reduce jagged edges. Both need rendering time. |
| Flat game screen | 2.80 m wide, 2.00 m away, −0.10 m high, mark mouse on | Neutral starting point for the separate whole-screen fallback. Depth and True VR have their own Interface layouts. |
| GPU sharing | On | Avoid a CPU copy on supported devices. Off is a compatibility fallback. |

## Boundaries and repeatable checks

G30 is the clean player at `ea4a0002617b8d9e347d93778669dc019044078a`.
The installer passed verification and the game-shaped upgrade, rollback,
reinstall and removal rehearsal. All five shipped files matched their
recorded hashes. Nine focused tests passed before installation, covering
controls, saved settings, desktop handoff, camera placement, stereo and a
simulated OpenXR action set. The controller test generated 2,160 panel
contacts, with little curvature or bulge in that first sample. The wider
suite covered 69 distinct cases. Four startup cases initially failed while
searching for the removed Depth Orbit button. Running the new checkbox
sequence against the same .30 binaries passed all four and both generic
host cases. All 69 passed with that test correction. These tests cannot establish physical
trigger feel, where a live skill lands or a speed increase.

The OpenXR action set is shared with keyboard calibration. The player
suggests bindings before attaching once per session, and treats loss of
focus as a release. [Khronos OpenXR input and haptics](https://github.com/KhronosGroup/OpenXR-Docs/blob/release-1.1.65/specification/sources/chapters/input.adoc)
The Frame profile is optional. Touch emulation is also supported.
[Valve OpenXR utilities](https://github.com/ValveSoftware/Unity/blob/main/com.valvesoftware.openxr.utils/Documentation~/index.md)

## Follow-up decision · Q-029

In G30 a controller gets the correct crossing of the HUD. For a terrain
pick the second stage starts at the eye midpoint. In the analytic case of
a centred flat HUD 2.2 m ahead and a hand at (+0.24, −0.18, +0.40) m,
these two rays meet at the HUD but have different directions. At 10 m
forward the transverse difference is 1.30 m. This is a geometric example
at unit world scale, independent of GW2's depth accuracy.

Compare the actual click projection and eye-pair projection against a
line from the physical hand through the same HUD hit. Include flat and
curved panels, both hands, different world scales, head lean, tilted seats,
world yaw, nearby and far surfaces, ownership changes and a stale or
untracked hand. Require agreement within a client pixel for a known
interior depth and a reachable target. Reject changed mouse coordinates,
movement of a native UI target, stale origins after takeover, a click
through another window and a left/right divergence. Keep Depth's native
pixel, native frustum bounds and existing depth constraints. Run offline
first and keep the installed .30 as the fallback. Live controller
acceptance remains a separate question.

## Trial record before building

The installed comparison is the ordinary .29 player G29 at 1ad6bc6. The
source checkout with reference 1.2 starts at d162ab5. DO29V identifies
the prior setup. Q-008, Q-009 and Q-026 distinguish a presented pair,
native control, mouse ownership and a resolved game action. IF-030,
IF-037, IF-045 and OXR-13 separate OpenXR focus, keyboard location and
input. Continuous play into the headset remains a separate observation.

* **Q-027 · Preferences.** Can two main buttons preserve four old saved
  selections and two independent Orbit gains? Check each old ID, existing
  settings, invalid keys, switching while off and running, startup,
  shuttered world, quick menu and hotkey. Check that applying the
  recommendation changes exactly the documented Advanced subset. Record
  the reasons and the evidence limits for each recommendation. Reject
  loss of profile values, unintended starts, offscreen actions, or mixed
  settings after a restart.
* **Q-028 · Camera.** Do height and pitch reach the same world pose for
  both eyes, late motion and pointer? Compare neutral against G29's
  existing checks. Test signs, endpoints, simultaneous offsets, full yaw,
  turning while zoomed, recenter and a constrained camera. Compare the
  predicted direction, location and pixel. Reject differences at neutral,
  a non-finite pose, altered physical tracking gain, a shifted HUD, or
  visible versus targetable camera disagreement.
* **Q-029 · Controller ray.** Does an intended aim win from an idle mouse
  without activating from jitter? A desk grip is insufficient evidence
  of an aimed hand. Synchronize the available actions once. Observe both
  and either hand, threshold crossings, loss of tracking or focus, already
  pressed on reconnect, hand changes, mouse takeover and a held click.
  Replay matching curved and flat contacts. Reject duplicate input,
  spontaneous capture, off-surface clicks, stuck buttons, pose-only clicks
  and input to an unintended window. Include a runtime with no actions.
  Preserve the independent keyboard placement request.

Start with arithmetic and Windows input fixtures, then the simulated XR
runtime and software stereo. Use the existing guarded lab with less than
2 GB new working data and no new game images for these checks. Do not
benchmark frame rates under unrelated load. Rehearse packaging in an
isolated directory before a closed-game update. Keep the prior complete
setup and the user's original preferences. A real headset check needs the
owner's active controllers and is the acceptance gate for physical aiming.
Keep any unverified path labeled, reversible and independently switchable.
