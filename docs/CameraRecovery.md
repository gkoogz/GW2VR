# Returning the camera after a forced pitch change

## Decision and evidence plan

Q-049 follows Q-048, Q-008, IF-013, CTL-26 and DEP-16. Player baseline G45
(0.9.51.45, e3409a6). Subject is a clean 0.9.51.46 candidate. Keep the
installed player and its settings intact during development.

The game can turn its camera while it owns the view. Should a horizontal
mouse lock also keep the new angle forever? The test for recovery is
whether the original pitch can be reacquired without a trip through
Depth Mode or a change to the saved lock. Preserve horizontal steering,
independent headset direction and the common camera of the two images.

* Start from existing drag telemetry. Separate forced motion from deliberate
  pitch, an orbit request, a different map and a suspended display.
  Never infer a death, event type or camera owner from an angle alone.
* Replay steep and gradual changes in both directions, a normal drift and
  a game that returns to its starting angle on its own. Check low and high
  rates, long stalls, inverted motion, lost focus, menus, releases and
  re-grips. Check both mouse buttons, both Orbit states and all three modes.
* Stop on a false recovery during ordinary input, a new synthetic press,
  a stale correction, disagreement between the eyes or a feedback loop
  fighting a scripted camera. Bound motion and time. Never manufacture
  gameplay actions for a test. A passing simulation alone cannot establish
  headset comfort or actual acceptance of camera input by the game.
* A later player check should cover a forced angle, return to movement,
  a flat drag and a normal unlock/relock. No need to deliberately die.
  Roll back with the verified .45 package while GW2 is closed. Retain
  preferences and compare the installed files with that package.

## What went wrong

In a G45 session, native camera pitch held at −13°. Later it sat at
−45° through several left and right drags. One right drag filtered 42
raw vertical movements and centered 18 client moves over 26 frames.
The camera drifted just 0.02°. An unfiltered drag then moved it from
−45° to +7.97°. These are samples from the game camera. They cannot
identify a death or tell us what happened between the two angles.

True Depth with Orbit off deliberately lets GW2 turn the camera. The
horizontal lock removes physical pitch input. The game can still move
its own camera. That combination removed the player's usual way to undo
a takeover. Tilting just the view in the headset would leave the game
camera and the player's position relative to it unchanged.

## Player behavior in G46

Use a normal left or right pan after GW2 gives back control. Continue
dragging while the angle eases back. If the event still owns the camera,
release and try a fresh pan once it ends. To choose a different angle,
turn off **Picture → Player camera → Lock to horizontal axis**, adjust
with either mouse button and turn the lock back on. Switching modes is
unnecessary. If the first view after a restart is already steep, choose
the angle this way. There is no saved camera position from a previous run.

* Only locked True Depth without Orbit uses this return. Other immersive
  cameras have their own headset steering. Ordinary Depth keeps native
  pitch. No changes to saved settings, zoom, physical poses or stereo
  projection.
* Keep the first steady angle of the current lock. A change of at least
  6° must settle within a 0.25° band for 160 ms. Pause on invalid or
  stale world data, UI capture, input handoff, a loading card or focus
  loss. Same-world map overlays retain the anchor. A changed map,
  shard, instance, mount, camera mode, lock, recenter or VR stop clears it.
* Use only a hidden, single-button camera turn with relative hardware
  motion beyond the existing click tolerance. Preserve horizontal input.
  A correction replaces a filtered Y count, with a corresponding client
  move only after a real relative packet. No generated key or mouse event.
* Start with at most three counts. Use the first two responses to estimate
  rotation including the remaining glide. Reserve motion still in flight
  before allowing another step. Retire on a 0.55° residual. Stop for a
  wrong-way response or two unanswered attempts. A hold without travel
  cannot finish recovery. Release and resume with a real drag.

## Reproduction without a live client

Build HeadHoldTests and StrafeTests. Run CTest with
`-R "^(HeadHold|LockedCameraReturn)$" -V`. Both executables use a
private input sink. Check final pitch after the last delivered movement
has finished coasting. Keep raw and client results separate from the
test where a receiver applies both.

Early implementations failed at different boundaries. Reusing a settling
timer from inside the normal range mistook a slow sweep for a stopped
camera. A fixed gain missed 27 of 162 delayed or mismatched responses.
Estimating gain from only one frame left 118 of 144 coasting cases
outside tolerance. Estimating the tail alone missed 4 of 96 short-drag
and pause cases with measurement noise. Keep all four sets of checks.

## Live evidence still needed

The usual add-on log prints `Horizontal lock` only at state transitions.
Look for waiting, restored, or paused until the next drag and compare the
camera and anchor angles. Confirm the character settles at the original
height after the event and the next ordinary horizontal pan stays level.
If the angle returns but the viewpoint is still high, investigate
distance, collision and pivot position separately. Do not increase the
pitch correction to compensate for positional movement.
