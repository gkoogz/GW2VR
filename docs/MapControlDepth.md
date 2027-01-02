# Map and control relief · UI-45

## Decision before sampling, 2027-01-02

The player confirms that G43 fixed the missing HUD and Hero strip. They
report flat full-map pins and want the minimap, inventory and health globe
to read as slightly raised. The G43 session presented 109 advancing HUD
intervals, zero stalls or lost late transfers. The source and presentation
formats differed on all 2494 late candidates at the most recent checkpoint.
The old single-surface success test and mere counts of accepted items
cannot distinguish a missing map layer from weak binocular separation.

Read IF-012 and IF-053, HUD-26 through HUD-28, Q-043, Q-045, Q-046,
MapTravel and the baseline StageTests. Keep the G43 release and setup
receipt for restoration. No user controls or exposure of test features.

* At a stationary location use one bounded 60% Frame profile. Open M and
  close it, H and inventory separately. No travel, purchases, movement,
  chat or item action. Record counts, draw strides, dimensions, color
  formats and which draw reads from the painting. Keep no shader inputs,
  texture content, strings from the game, handles, pointer values or images.
  Cap local count telemetry at 4 MB under the common storage guard.
* Distinguish a missing producer stack from a dropped bridge, or a valid
  stack with small projected separation. Use one-frame identity and
  shape predicates. Reject unsupported chains, stale pictures and
  cross-device evidence. If the chain is good, test the visible disparity
  at the measured lens, desktop and eye sizes before changing gain.
* Test one change at a time in the software renderer. Measure both eyes,
  placement, dimmers, occlusion, ray contact, and near/far HUD sizes.
  Require a stationary neutral sightline. Retain the G43 controls
  handoff and original HUD fallback. Keep map pins below their menus.
* Stop on an unsupported host, missing lease, data-drive reserve failure,
  human interruption or unstable gameplay. Close normally, restore all
  pre-test files and check their hashes. No simulator in the player build.

## Result on the 2560 × 1440 client

G43 could enter the map state with **no usable layers**. In the baseline
sample, 1,116 posts identified a world map and zero completed the stack.
The headset drew 1,064 single-plane pictures per eye. The captured draw
sequence was tiles on a 2,880 × 1,620 BGRA image, then ink, then a
six-index transfer reading the same surface into the 2,560 × 1,440
client. That 9/8 ratio is independent of headset resolution. A check that
required the painting to be client sized lost the entire first step.
The 512 × 512 compass is a separate transfer.

G44 keeps the old same-size route. For a scaled painting it saves tiles
before the first label, observes the ink and requires a matching slot-zero
resource at the client transfer. It repeats the one native transfer with
the same UVs, sampler, blending, background and color format into a private
row. The next row comes from the unmodified game image with labels. The
last image includes menus. A failed match keeps the current flat image.
No earlier labels or item locations are reused. No changes to camera,
game resolution, map zoom, UI scale, waypoint activation or input.

The additional scaled scratch image at 2,880 × 1,620 is 17.80 MiB of
logical color storage. Together with two 1440p rows the footprint is
45.92 MiB before driver overhead. The allocation is bounded at 48 Mi
texels for these three images and the scratch is reset on leaving the
map, a device change or a client resize. The private transfer rejects
unsafe depth or stencil, multiple render targets, UAV writes, stream
output, predication, mismatched viewport or texture, unsupported mip
views and unsupported formats. The game draw itself is untouched.

## Measurements and limits

Stationary in Heart of the Mists, simulated Frame at 60%, 1,821 pixels
square per eye. Local counters only. The three checks use different
durations. Never compare their totals as rates.

| Run | Source complete / map | Receiver stored / offered | Layered left / right | Single-plane left / right |
| --- | ---: | ---: | ---: | ---: |
| B, prior map behavior | 0 / 1,116 | 0 / 0 | 0 / 0 | 1,064 / 1,064 |
| C, Hero and inventory only | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| D, G44 scale-aware transfer | 680 / 844 | 460 / 460 | 462 / 462 | 153 / 153 |

D had two openings. During the longest continuous sequence of complete
half-second intervals, all 420 source posts produced both rows. The
receiver stored 280 stacks and the headset drew 280 layered frames per
eye over those 3.5 seconds. The single-plane counts occurred in bins
around the two transitions where the full stack was unavailable. These
are independent producer, receiver and eye clocks. A stack can be drawn
more than once. A count is evidence of submission, never a claim of a
particular visible pixel or physical comfort. C had no map opening and
is retained as a negative result for that question. Its two eyes each
reported 2,477 frames with tab details, 2,644 with slot details and
21,937 with globe and compass details. D showed both globe and compass
on 13,485 submissions per eye. The normal player build contains no study.

The D3D11 software transfer fixture compared private rows byte for byte
with separate native draws at half, 9/8, double, square, and odd extents.
The independent compositor used a marked 2,880 × 1,620 image over a
2,560 × 1,440 client. At 1,821 and 3,036 eye pixels the added pin
disparity was 0.464 and 0.947 px. Menu disparity was 1.627 and 2.824 px.
Tile error was at most 0.001 px. Existing map distances stay at 4.8 cm
and 15.6 cm on the standard test surface.

Small HUD accents use maximum approach fractions of 2.8% for the globe,
2% for compass symbols, 2.5% for the active tab and 2.2% for slots.
A narrow HUD or small icon reduces the effect. Both the ray and stereo
draw use the same two-channel field. A window covering only a corner of
the compass excludes whole overlapping symbols, leaving the others in
place. This does not identify every marker or square on every UI skin.

A preliminary hardware test caught a neutral-eye texture difference
that the software rasterizer missed. Skipping the redundant resample
at zero translation restored byte identity without widening the test
tolerance. The Radeon and software optics fixtures both check the
theater and world placements at 1,821 and 3,036 eye pixels. Worst
absolute centroid-to-contact error on the Radeon was 0.115 px in those
fixtures. Physical viewing and clicking are still separate acceptance
checks.

## Reproduction without a live session

Run the Stage, ScaledMapStereo, HudControlSurfaces, HudControlOptics,
HudControlOpticsHardware, HudHardware, HudSoftware and HudHandoffSoftware
tests in a test-enabled build. On a machine without a hardware adapter
the explicit hardware tests can skip. Count those separately. To inspect
a retained local count trace, run `python -B tools/ReadMapStudy.py PATH`.
Its continuous interval requires every map post to be complete, all
offered stacks stored, both eyes advancing, no single-plane increments,
no missing layers and no sampling gap longer than 800 ms.

Do not repeat B to prove the scale mismatch again. If an icon is still
flat, distinguish the world map from the compass, confirm the screen has
settled, and inspect layer availability before changing gain. For a
supported complete stack, test actual ink coverage, disparity and ray
contact. Keep G43 as the known working HUD fallback. Never use G42.
