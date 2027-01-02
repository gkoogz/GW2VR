# Panel coverage and motion work log

## UI-43 · Q-043 · Pinned control G41

A player on a split Depth HUD sees the Hero window without its left tab
strip. It remains on the monitor and returns when names are flat. This is
different evidence from Q-025 (the volume of the equipment model). HUD-16,
HUD-21, FAST-09, DEP-06 and IF-017 describe the existing sources. The
previous menu studies address item popups and the primary dimmer. Neither
shows the missing strip. Keep the work independent of character appearance.

Measure the same ordinary client with H closed, open, and then inventory.
Compare a present-time game image change against the pre-HUD world,
the end of game UI, both extracted pages and the label phase. Use only
coarse 16 by 16 counts of changed pixels and numeric control bounds.
No color, captured desktop, text, per-glyph data, player identity, raw
constant buffers, input recording, or user settings in the results.
With a late difference, isolate the producer before changing any mask.
With correct atlas coverage, trace window bounds, sparse emission, relief
and both eyes. If the label phase consumes ordinary ink, retain its
unassigned remainder at the desk. If evidence is ambiguous leave it alone.

Use one expressly armed, local-only study DLL and restore the pinned
player. Maximum 90 records at most two per second, 256 by 144 reduced
cells each, 16 bytes per cell plus at most 4096 nontext rectangles at 24
bytes each. Ceiling 64,000,000 bytes under a guarded lease. Stop on
errors, capacity, generation mismatch or the end of the run. No synchronous
GPU fence. Stay in the game UI. Validate software output before the live
study. No new mode, permanent recording path, player binding or input.
The controls must remain legible with menus over them. Check click depth
against the same surface, at several aspect ratios. A grid must distinguish
regular slots from arbitrary images and dark holes. Never guess a selected
tab or detach an icon from an occluding higher window.

## TD-08 · Q-044 · G41, distinct from UI-43

PLAY41 and FEEL41 show remaining interruptions in native turns, dominated
by placement. The fixed replay in TURN41 omitted changing camera arms,
irregular source cadence and delayed workers. The age of the scene is
not a native camera timestamp. Vary those three factors independently on
CPU first. Compare retained centers, backward steps and failures per
guard against G41. Stop the trial if valid origins, separate eyes, cuts,
teleports, room jumps, the ray or correct heading fail. No input emulation
or desktop changes. A replay loss justifies improving that case, not a
claim about the exact failing guard on the physical device. Retain
aggregate-only counters for new and old placement choices. Revert to the
verified G41 package on visual regression. Reserve 500 MB per guarded
build, rechecking the whole working root and drive margins each time.

## UI-43 · Evidence and outcome in 0.9.51.42

The in-headset A/B in Depth Mode restored the Hero strip with 3D names
disabled. The subsequent controlled recording was in True Depth Fixed,
which shared the early end-of-UI boundary. Keep those observations
distinct. The instrument was removed immediately after the run.

The local record had 49 samples over 24.469 s at 2560 by 1440. On ten
samples a 48 by 416 strip through the controls still gained 4,355 to
4,964 changed pixel votes between the end marker and the last game image.
The two reconstructed pages agreed with the early source in that strip
on those samples but missed 3,818 to 4,282 pixel votes against the later
one. All ten stopped at 14 recorded window transforms, with zero or one
bright pixel vote. On the complete frames in the same view the strip
contained over 1,700 bright votes and the mismatch vanished. These are
coarse saturated block counts. Some samples show no window. This is
evidence for the order of drawing in this case, not a population rate.

* Keep the pre-window page. A window that has actually started drawing
  can complete at the last game-only back buffer before host menus.
  An ordinary desk still completes immediately. Retain no back buffer.
  Match device, width, height, format, generation, pending world and
  time. Reject a missing or expired page and close it at most once.
* Extend the same owner's sprite collection through that boundary. An
  exhausted list suppresses the optional lift rather than the window ink.
  The final game picture remains authoritative. Do not patch a hole
  with an icon copied from the previous character or a different tab.
* Depth Mode also uses the HUD pass when lettering stays flat. Skip 3D
  caption extraction there. Reject a page prepared for the opposite
  policy. Check the common path in True VR and True Depth, both settings
  for lettering in Depth Mode and the ordinary fallback after travel.
* A rail segment ending at the selected tab meets a wide plate and a
  column of regularly spaced glyphs. Scope the accent to that plate's
  glyph. Repeated squares must have grid neighbors or belong to a
  layered row. Reject clipped cores, covered slots and isolated buttons.
  The health disk requires two independently repeated, concentric sprite
  sizes near the bottom center. Its location comes from this frame.
* The compass has one flattened surface, so a marker is an estimate.
  Use its confirmed rectangle and the existing 4 by 4 tile summary.
  Require a compact island of bright or saturated ink with a surrounding
  dark edge. Leave roads, text-like lines, whole-map fills, uncertain
  regions and a compass behind a window at the parent depth. No new
  frame readback for markers. Check real icon recall and false positives.
* The two-channel height field belongs to the matching HUD snapshot.
  Lift at most 1.8% of placement distance for health, 1.65% for the
  active tab, 1.2% for a slot and 0.85% for a symbol. Small items and
  narrow desks get less lift. Bevel back to the original sheet, keep
  higher menus in front and use the same field for contact. The desktop
  click address never changes. No control or world-scale setting added.

The synthetic Hero case paints seven white icons after the ordinary
marker and a conflicting overlay after the game. Check their actual
samples, duplicate closure, stale generations, missing source, expiry,
no-window behavior, compact slots and minimap negatives. The older
inventory replays are a position test, not evidence about colors, object
identity or final visibility in a headset. Keep the nameplate switch on
for the first live check. Check H, a tab change, inventory scroll, hover,
the health disk and compass in turn. A late completion count alone
cannot certify readable icons.

## TD-08 · Outcome in 0.9.51.42

Compare the identical input sequences in HeadThreadTests --camera-turns
on the reproducer and the new player. Preserve both the original and
the expanded series. Every expanded row contains 7,668 synthetic views.

| Input | G41 lost center | G41 reversals | G42 lost center | G42 reversals |
| --- | ---: | ---: | ---: | ---: |
| Regular | 0 | 0 | 0 | 0 |
| Changing arm | 2,907 | 401 | 0 | 0 |
| Uneven camera posts | 1,793 | 112 | 0 | 0 |
| Delayed surround | 2,711 | 783 | 0 | 0 |
| Combined | 6,625 | 81 | 0 | 0 |

The prior 81,216 regular views remained clean on both versions.
Retain the earlier endpoint decision. If it rejects a clock, interval
or arm change, accept only a path measured in intermediate native camera
observations matching both endpoints. The two game clocks must agree
within 20 ms. Each step is at most 100 ms, total age below 500 ms.
Room motion, generation, map, source, camera, feet and both eye checks
still apply. Keep the older surround inside its own travel limit rather
than displacing the native center. No new mouse prediction. Log failures
separately from extensions. A finite replay does not show headset
smoothness, throughput or latency in other locations.

## UI-44 · Q-043 and Q-045 · Live G42 rejection and recovery gate

Two True Depth Fixed sessions on the player (G42) saw 0 completed
deferred HUDs out of 2,867 and 505 attempts by the last comparable
reports. Immediate submissions were 7 of 2,874 and 21 of 526 total
intervals respectively. Both ready counts were low, 6 and 13. The user
saw the entire HUD missing. The same machine after a verified return to
G41 submitted 402 of 402, then 7,825 of 7,825, with 7,071 ready at the
latter point. This isolates the loss before successful late dispatch.
G42 did not distinguish its rejection guards. Do not attribute this to
device speed, an observed format pair or a headset compositor without
further evidence. G42 must not be used for play or rollback.

**Decision.** Keep G41's ordinary submission intact and ensure the
extra opportunity to finish a panel cannot be a prerequisite for
standard HUD pixels. Distinguish a real control transform from generic
post-window drawing. In TAB42, 25 of 49 retained records had no late
sprite transforms. All ten frames with the missing strip had 14
full-scissor transforms before the early end marker. Avoid changing
the game's resolution, cursor behavior or stereo mode.

**Tests before a replacement.** Compare a same-device, same-size
presentation with separate RGBA and BGRA targets. Then withhold it or
substitute a wrong size, unusable format, dead interval or foreign
device. Check the actual HUD in both eyes, ordinary progress,
window contact, protected host separation, transitions and no
duplicate submissions. Compare against the unmodified G42 extractor
on the new reproducer first. Require normal HUD progress without
any successful late buffer and observe the safe fallback separately.
Use local aggregate counters only in player sessions. No desktop
capture, simulator launch or replacement while the user is playing.
Stop on regression. Keep the verified G41 installer and settings.

**Content counterexample.** Even if shape and device agree, replace
the late candidate with a cleared surface or an unrelated pattern.
Check for the original seven icon rows over both stereo routes.
If either breaks, qualify similarity against the actual same-frame
fallback before using the new pixels. Base the gate on the retained
change masks. Avoid CPU readback or additional work on an ordinary
HUD. A conservative rejection gets this frame's original, never the
previous window.

### What changed and how to check it

The unmodified G42 extractor passed the same-surface and separate
same-format controls. A separate BGRA8 presentation over an RGBA8 game
surface alone produced zero submissions on all 36 attempts. Null,
size mismatch, unsupported format and foreign device did the same.
This is a reproducer for the class of failure, not proof of the
particular guard on the physical machine. A plain draw without a
single window transform was also waiting for presentation.

G43 reserves the source, camera, slot and masks on the game callback.
A regular draw without a recorded control transform follows the G41
route immediately. Windows get one saved same-frame source and an
optional presentation sample taken before host UI. The original
native control owner stays pinned, even if the presentation resolve
is a triangle on a different target. No mixed-format CopyResource.
Use two independently typed SRVs with the original name-pass test.
An invalid second surface or an omitted pre-render callback submits
the saved source. Discard any cross-generation or expired work.

Size, ownership and sample type alone were insufficient. A cleared
same-format picture and an unrelated one each reached dispatch 36
times with zero ready frames before the content check. The isolated
panel kernel compares a fixed global grid of 64 locations. The 49
retained maps had at most 11 potentially changed sample cells, the
ten affected controls at most six. Those are conservative bounds.
An affected cell need not contain a changed sample at its midpoint.
Reject more than 16 differences over 3/255, or an entirely dark probe.
All tiles make the same decision. The fallback is the whole earlier
image of this interval. This sampled gate cannot reject every local
change or recover an icon absent from both images. The ordinary kernel
remains byte-identical. The extra full-size color copy is only made
for qualifying panels and takes four bytes per pixel of retained GPU
storage, about 14.1 MiB at 2560 by 1440. No CPU image readback.

Run the following before relying on a late window change.

* HudTests --hud-handoff checks a 36-frame sequence per alternate
  source plus a same-buffer control. Include both eyes, original-only
  recovery, owner changes, channel order, stale and missing surfaces,
  shape counts, a foreign device and preservation of compute slot 11.
* HudTests --late-controls checks both text policies and the seven rows.
* python -B tools/TestHudDelivery.py checks the counter reader.
* python -B tools/HudDelivery.py <add-on directory> identifies gaps
  using only the latest launch. Exit 2 means too little evidence.
  Exit 1 flags a stalled interval, a lost late route or inconsistent
  counters. Check evidence of a world transition before interpreting
  any gap. Exit 0 is a progress check only. The compared count means
  that the GPU evaluated a candidate. It cannot distinguish which
  source the GPU chose. Test visibility independently of those counts.

Keep the full UI on screen when a window opens and closes. Verify
the selected tab and slot contact, resolve a tooltip, and see the
compass and red health globe with both text policies. Check a zone
change with 3D names active. A working test fixture is insufficient
evidence for releasing this to players.
