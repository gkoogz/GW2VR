# Level pans and intentional mouse tilt

## Decision before testing

Q-050 follows IF-013, Q-048, Q-049 and CTL-26/27. Installed control G46
(0.9.51.46, 1b9f3e4) lets any vertical component of an unlocked native
drag change pitch. The headset can also move independently. The decision
for G47 is whether the existing drag paths can distinguish a deliberate
tilt from a slightly uneven pan without changing who steers or requiring
a modifier. The ordinary game log does not contain raw drag trajectories.
Use the actual input filters with simulated hardware records.

Check that pure and slightly diagonal pans, reversals and click wobble
produce zero vertical counts. A clear vertical stroke must start promptly,
including after a long pan without releasing. Compare slow and fast motion,
both directions, lift and re-grip, both buttons, mouse chords, delayed or
coalesced messages, host focus changes, a map and a change of Orbit. Keep X,
wheel and tagged headset motion intact. Stop if horizontal travel is delayed,
tilt catches up after release, game camera recovery regresses or a pointer
action becomes a pan. Preserve the strict lock and existing Depth controls.

Use the normal G46 installer and unmodified preferences for recovery.
Do not replace the running add-on, use the desktop or generate game input.
Save a separate release build and exercise the offline upgrade and rollback.
Software tests cannot settle the preferred physical resistance or prove
the cause of all visible jitter in a headset.

## Player behavior

In True VR or True Depth, leave **Picture → Player camera → Lock to
horizontal axis** off. Start a normal left or right drag. Sideways travel
turns immediately. Change to a predominantly vertical stroke to tilt.
Turn sideways again or pause and the next stroke starts level. Enabling
the lock retains the G46 behavior, including recovery after a camera event
in True Depth with Orbit off. Ordinary Depth, wheel zoom, head tracking
and saved sensitivities keep their existing behavior.

## Direction and ownership

* [MouseTilt.h](../src/MouseTilt.h) consumes signed relative counts. In the
  level state, add vertical travel, then move that evidence toward zero
  by twice the absolute horizontal travel. Evidence cannot exceed 12
  counts without opening the gesture. There is no accumulated horizontal
  penalty after a long turn. On entry, use only the fraction of the packet
  beyond the threshold. Keep three quarters of subsequent pitch travel
  with integer carry. Ignore the first three counts of a direction reversal.
* When the sideways component gains the lead, suppress pitch immediately.
  Six counts of accumulated sideways evidence return to level. A pause
  longer than 150 ms restarts qualification. No per-frame motion generator,
  cursor reposition or extra input thread is involved.
* [DragAxis.h](../src/DragAxis.h) keeps the native drag and split right
  grip separate. A single gameplay button and world input must own the
  stroke. On the native route only approved relative motion may survive
  into the recentered client message. Consume it once, within 48 ms,
  limited to the observed direction and distance. On a head-steered route
  deliver the admitted delta through the existing pitch mailbox and
  keep the native packet level. Tagged headset commands have their own path.
* [Addon.cpp](../src/Addon.cpp) keeps the horizontal filter armed during
  brief gaps in eligibility. A late pair or a temporary cursor action
  cannot switch to unrestricted pitch. Changes of map, camera route,
  grip, focus, foreground window or explicit recenter discard gesture state.
* [PanTiltInput.inl](../tests/PanTiltInput.inl) runs in the simulated
  game. [MouseHandoffTests.cpp](../tests/MouseHandoffTests.cpp) checks
  the window queue separately. The previous direct transfer of every
  mouse Y count was the behavior being changed. Keep testing the immediate
  X path, real key ownership and untouched headset Y alongside it.

## Acceptance limits

The threshold is in device counts. A high-DPI mouse reaches it with less
physical travel. Verify the actual feel by starting a broad right turn,
tilting during the same hold, then returning to the horizontal. Repeat
with the left button. If a frame jumps without admitted mouse pitch, check
observed game camera motion, collision and event ownership separately
before increasing resistance. This test does not measure scroll zoom,
headset tremor, frame timing or camera animation in a live scene.
