# True Depth

True Depth uses the latest GW2 scene in the middle of an immersive stereo view.
Its left and right views keep the True VR surround. There is no theater frame.
In **Start → True Depth**, check **Orbit** to move around the character
with the game camera. Clear it to look around from behind the character.
The quick menu has the same checkbox. Switching cameras keeps True Depth
running. It remembers its own checkbox and sensitivity across restarts.
True VR and Depth still share their previous Orbit choice.

## One camera for both pictures

From 0.9.51.40, the camera position belongs to GW2's current image.
Both eyes have individual positions and projections. Turning your head
rotates your view immediately. The horizon stays level. The surround
uses the same position, including wheel zoom and camera collisions,
within the travel limits of its older picture.

From 0.9.51.41, a continuous turn can keep the current game view even
when the surround is several metres behind. Only the outer scenery
may lag in position on a very fast drag. It still follows the full
angle. A cut or room tracking jump retains the previous protections.

* **Orbit off** keeps GW2 facing forward as you turn your head. Drag the
  mouse to turn the game camera. Outside its view, you can see whatever
  geometry the game has supplied or the scenery cache has retained.
  Looking back cannot recover a place the game has never shown.
* **Orbit on** lets your head turn GW2 too. Sensitivity changes how far
  the game camera turns. It never scales the headset's optical rotation.
  The original default is on at 100%. Saved choices are preserved.

The native frame needs its own lens and its own camera. A second boom,
a predicted mouse turn or a separate wall correction would pull the two
pictures apart. **Match GW2 zoom** and player camera offsets are saved
for True VR. True Depth always uses the game's zoom. ID 4 is True Depth
with Orbit, ID 5 is True Depth Fixed. Neither is a theater mode.

## Steady orbit

The correction uses the shortest angular distance from the current
absolute headset direction to the preceding filtered direction. Tiny
errors decay on the predicted display clock. Even a movement entirely
made of small steps reaches the same angle when the head comes to rest.
Each axis separately releases the filter as speed or travel increases.
At 36 degrees per second or a 0.60 degree gap the sample passes directly.

The controller uses the corrected direction with its own angular rates.
In True VR the camera boom receives the same adjustment in both stereo
paths. A finished pair keeps its original adjustment for reconstructing
its old origin. Only the new pivot uses the new adjustment. In True Depth
the resulting game camera is already part of the packet. Applying that
orbit again would move the origin a second time. Physical OpenXR eyes,
controller rays and panels keep the measured pose. Fixed modes bypass this
filter. Depth Orbit retains its existing response curve, neutral area and
limits inside the stationary theater. This filter introduces no additional
dead zone. Recenter, lost tracking, an interrupted clock or a changed
generation discard the old orbit history.

## What the two clocks mean

* Each successful game handoff publishes one matched world color, linear
  depth, lens and camera. The UI and the cursor remain separate. Neither a
  hidden pointer nor a newly sampled camera can replace the packet's pose.
* At display time, both eyes are first placed in the replay camera basis.
  A rigid transform into that exact packet's camera then gives the origin
  and ray for each eye. The shader solves for a source texel at its own
  distance. The source is a perspective image, never a rectangular HUD.
* From 0.9.51.39 a valid native stereo pair owns the whole original GW2
  camera rectangle. Each eye projects its ray into that lens, independently
  of chat, HUD scale and curvature. There is no overlap fade. A hidden
  sliver takes another sample from the same current frame. Missing Z
  contributes color at infinity. Approaching a lens boundary gradually
  limits parallax travel to avoid smearing its last pixel.
* Only rays outside the lens use the older True VR scene. Glass can
  consult the replay depth behind a registered surface for label visibility.
  Neither its color nor its moving outline can blend into the center.
  Draw HUD and pointer once. The perspective center shares the game's
  source with Depth Mode. It still requires rendering the surround, so
  matching Depth Mode's frame rate is a separate performance question.
* Menus, map transitions, a stale source and a changed generation cannot
  inject old world color. If either eye cannot safely reach the new
  camera, show the available stereo surround until both eyes can follow.
  The area the game actually drew and the age of cached geometry still
  limit peripheral coverage.

## Decision record TD-01

The existing forward projection review (SourceProjection.md) saw missing
coverage near edges and water. It did not measure display-time reconstruction
from newer game packets over an independently refreshed pair. Determine how
often a newer middle is actually available, and what this costs on turns.

Run a stationary timer in a single map with the selected character, the
same scale and unmodified camera boom in both arms. Choose truedepth with
--strict --glance --repeat and the 60% simulated Frame. Include --orbit to
test the same orbit in both arms. Omit it to compare fixed seats. A is True
VR, B is True Depth, order ABBA. Record seconds [4,29) of each 30 s
interval. Observe unique center packets supplied to both eyes, packet age,
scene changes, game supply, XR submissions, misses, GPU budget and focus.
Do not count repeated submissions as new motion. A packet in both shaders
is evidence of delivery only. Inspect stereo output separately for actual
surface ownership, alignment, thin silhouettes, seam and fallback on turns.
No improvement claim from changing mode names or counting window frames.

Stop on a wrong map, lost device, resource limit or bad capture. Reject
one-eye evidence. Hold performance conclusions on lost focus, a mismatched
workload, missing timestamps, pauses or a material regression in supply.
The current renderer still builds a complete surround. Revisit its cost
only with measurements and retain a fallback if center coverage shrinks.
The simulator must retire before the normal player DLL is restored and
verified along with graphics and add-on settings. No headset runtime change.

The optional tdinspect plan adds an explicitly separate V take after the
timed takes. Only this diagnostic host can write up to eight private pairs
of 640 px pre-HUD rerenders with the live source, a control and black/white
replacements. The latter difference in linear light measures actual center
ownership. Do not use the V take for performance or as a measurement of
physical headset latency. Reserve an additional 108 MiB before running it.

## Decision record TD-02

G37 did not complete V. Check actual binocular ownership once per camera
type before making a speed claim. For this inspection an A, B, V sequence
is sufficient. Keep the same stationary location at 60%. Use
`python -B tools/BenchCenterProof.py <completed-trial>` on local evidence.
Stop for missing paired pictures, lost focus or a device error. Compare
the direct and worker paths on a translated plane and recheck the side
where the far ray exits before the finite contact. Keep both validity
boundaries soft when surfaces agree. A newly visible surface without
source pixels still requires geometry. Even 100% of frames offering a
new center does not establish full pixel coverage.

## TD-03 · One image inside the game lens

Q-039 follows Q-037, IF-033, CENTER37, SESSION37 and FIXED38. G38 draws a
complete older view underneath the current one. Its tests explicitly require
that an uncovered strip in the middle reveal that earlier view. G38 camera
translation and depth checks can also put a fading boundary across the
interior, even though neither mask corresponds to the actual screen boundary.
The previous simulated run stopped without the ownership take. Counters
establish different source clocks, never the number of affected pixels.

Test the G38 shader first. Independently color the new view and the
surround, then alternate a nearer actor and a far wall in the source.
Measure the fraction and location of older color on core rays, and repeat
across shifts, source age, bad depth, a translated pair and a no-source
control. If it leaks, give the whole original perspective cone one color
owner, borrowing a farther sample from that same packet across an occlusion
edge. Test that a moving, colored silhouette stays single in both eyes. One
test must be able to fail even when the rest of the current view is valid.

Reject old color at any interior sample, a stale visit, a missed peripheral
view, color spilling behind the user, repeated silhouettes or a stereo
disparity regression. Check occlusion and the production shader on both
the worker and direct paths. Keep the 500 ms whole-pair expiry and the
existing panel and generation rules. Compare the same stationary eyes in
the separately authorized 60 percent untimed take if available. Record
unavailable conditions. Stop for missing pairs, foreground loss, map change,
device error or storage failure. Limit the visual evidence to eight pairs
(108 MiB extra) and the whole trial to its guarded estimate under the
workstation budget. Restore the clean, hash-checked G38 player and
preferences before any player upgrade. Do not draw timing conclusions
from visual readbacks.

### Verification and remaining limits

The G38 control showed older color at 76,357 of 144,000 inside samples per
path across the five dyed stereo pairs. G39 removed the age fade and the
per-pixel handoff to the older view. The first revision still flattened
a colored strip against missing Z in 36 of 108 cases. Seeding even across
missing Z and treating its color as infinitely far restored separation.
Tests cover the worker and direct shaders separately. This does not recover
surfaces invisible to GW2. Large camera offsets can still stretch a thin
feature or create a seam at the boundary. A whole-pair loss still falls
back to the available surround, including at 500 ms or a changed scene.

For a single authorized scene check, choose `tdcheck --strict --glance`
on the 60 percent Frame, adding `--orbit` only for that seat. One 30 s
untimed worker take saves eight paired marks. The tool checks black and
white substitutions with the real world, pose and lens held fixed. Every
interior color channel must change by 255 and every exterior channel by
zero. Real exterior RGB must match the plain surround within one code.
Floating point ties at the edge are counted separately. Missing or
unpaired eyes fail. Report the test independently of speed, controls,
and the question of whether motion looks right to a person in a headset.
The older `tdinspect` receipts can still be read without this stricter
gate. See `tools/BenchCenterProof.py --help` and reference Q-039.

## TD-04 · Does the handoff leave a visible line?

Q-041 and IF-033. In the G39 Fixed take both eyes passed TD-03, yet the
recorded sky and paving show straight cuts near the edge of the native
view. A dye result alone cannot distinguish a new seam from a door frame
already at that location. First reuse the sixteen existing pre-HUD images.
Do not launch the game, store extra imagery, or let this comparison change
player behavior. Use the matching all-replay rendering as the control.

At each horizontal or vertical adjacent pixel pair that crosses the actual
lens, compare the maximum absolute RGB step in the composite and control.
Report both and their signed difference in 8-bit display codes. Count
increases of at least 16 codes and decreases of at least 16 separately.
These are inspection thresholds, not a human visibility standard. Keep
both eyes and every mark, without choosing the best camera angle. Include
a control where both images are identical at a high contrast edge and a
failure case with a small uniform step. Reject mismatched pose, image
identity, missing coverage, ambiguous pixels and failed ownership proof.

If added contrast is substantial even near coincident origins, investigate
sky and surface material differences separately from camera translation.
If concentrated at displaced poses, first check geometric correspondence
and the contracted border. A threshold crossing can be an ordinary object
visible in only one image. Never optimize the statistic by blurring the
whole scene, blending older color inside or silently changing the viewing
origin. Do not score cadence, latency, temporal stability or wearer comfort
from these samples. Keep the earlier player and G39 independently restorable.

Run `python -B tools/BenchDepthSeam.py DIRECTORY` against a local tdcheck
receipt. It revalidates pairing, hashes and ownership before producing
anonymous counts. Each edge is a distinct four-connected crossing.

Fixed, map 350, simulated Frame at 60%, G39. Across 23,184 crossings the
control averaged 10.709 codes and the composite 29.430. Increases of 16
or more numbered 9,297 and decreases numbered 715. Marks 2 and 3 put
the eye 10.64 to 11.18 m from the native camera and had a composite mean
of 32.66 to 54.25 per eye. Marks 0 and 7 put it within 0.10 m and still
had a mean of 17.68 to 22.81. This is a spatial comparison in one scene.
The wearer separately reported severe distortion. Prioritize anchoring
both views to the native camera. Test residual lighting, missing content
and temporal differences independently. Keep the measured ownership rule.

## TD-05 · A single measured camera

Q-041, IF-033, TD-03 and TD-04. The G39 source rule passed but its
independent observer moved more than 11 m away from the native camera.
The wearer reported severe distortion. A game color sample cannot reveal
the hidden surfaces needed for that translation. Align the two eyes and
the surrounding geometry to the position belonging to the *same* Depth
packet. Keep binocular separation, lean, roll and optical orientation.
The headset turns the native camera only in True Depth Orbit. In Fixed,
native mouse drags own the camera and turning the head looks beyond it.
Use the native camera for zoom and wall contact. Preserve independent
True VR, both theater modes, window interaction and the stored choices.

First replay the old counterexample in a controlled transform test.
Check both production paths, a moved camera between worker and display,
an asymmetric eye pair, a lean and a large heading change. The measured
camera-to-binocular-midpoint error after intentional lean is removed must
be below 1 mm. The angular and disparity checks from TD-03 still apply.
Reject a stale or incompatible source, missing eye, detached pointer,
automatic drag in Fixed, failed mode transition or relaxed warp bounds.
Do not move just the image by zeroing one shader constant. If the new
camera is too far to warp both old eyes safely, use a coherent stereo pair
until a usable update arrives. No extra world passes or readbacks.

If authorized, repeat the stationary 60 percent simulated Frame tdcheck
with a camera audit at the same location. Compare the measured eye
midpoints and both halves of TD-04, recording scene differences. Inspect
the sky, floor, actor and join across turns. No motion or speed claim.
One take at a time, existing storage guard and 108 MiB image ceiling.
Stop on map change, lost focus, partial stereo proof or device trouble.
Restore the hash-checked G39 player and preferences before any upgrade.

### Measuring that camera

Run `python -B tools/BenchDepthCamera.py <folder> --scale 2 --stereo 1`
only for the stationary Fixed Frame glance. Supply the actual World size
and True Depth stereo gain during the take. The example uses 2x and
100%. Add `--require-aligned` for a new candidate. This repeats the
receipt and dye checks. The proof timestamp is the last completed
display row, so use the **following** recorded yaw, requiring both eye
bits. Reconstruct the 86 mm neck pivot, the measured Frame baseline
and ground-level rotation against GW2's pitched axes. Measure both eyes,
the midpoint and the signed baseline. A rear-facing swap or a common
11 m offset fails even on a perfectly opaque center. The angle check
limits each axis component to an absolute error below 0.0001. This
oracle does not cover Orbit or physical headsets. The wider synthetic
test covers both drivers, asymmetric eyes and the stale packet rules.

## TD-05 result

G40 True Depth Fixed, one stationary visual check in map 350 on a
simulated Frame at 60%. World size was 2 and stereo gain 100%. In all
eight pairs the neutral camera agreed to less than 1 mm. The intentional
midpoint travel at 36 degrees was 26.575 mm. The baseline remained
32.020 mm. Neither eye showed another source in the native footprint.
At 23,374 edge crossings the surround averaged 17.725 codes, the hybrid
27.417, and the mean extra step was 9.691. The two sessions saw different
views of the map, so the contrast change from G39 cannot establish an
improvement for an identical scene. The visible arch stays continuous
through the broad turn. Differences in brightness and missing scenery
are still visible at the periphery. No headset, PvP or performance verdict.

## TD-06 · Do the two sets of rendered details agree?

Q-041, IF-033, NAT-06, EYE-11. A match of the camera matrices can coexist
with a displaced world image. Before any further renderer edits, compare
the existing replay-only and native pixels in each eye of the G40 take.
Use the G39 counterexample with its different scene as a negative check,
not a paired speed test. No game launch, image export or new readbacks.

Measure integer displacements of textured interior patches using normalized
cross-correlation over a plus or minus four pixel search. Exclude all
windows that could borrow the identical exterior. Demand a unique peak,
reverse consistency and sufficient texture. Report excluded patches and
keep both eyes. Check known shift, independent gain, occlusion, source
ownership, a skipped pose, damaged trace and a motionless flat control.
Do not infer alignment in the unmatched or textureless area. Also separate
the signed brightness step in flat, nearby pairs from texture changes.
A consistent signed displacement in reliable pairs on both sides calls for
an audit of the lens or eye transform. If the dominant translation is zero
but brightness differs, investigate surface shading and sky separately.
Reject any quick fix that translates the whole picture without supporting
evidence, blends older scene color into the game footprint, smears the
surround or reduces resolution. Reuse the stereo receipt and pose file.
Stop on a failed hash, invalid pose, an unpaired eye or a missing control.

## TD-06 result

In G40, 17,914 of 18,961 patches were textured. Of those, 15,438 passed
both matching directions. 15,431 matched the same pixel and the remaining
seven were within one pixel on each axis. Both eyes had median (0,0).
The 2,476 unresolved textured patches cannot establish alignment. On
1,949 low-texture edge pairs the median absolute step was 1.51 codes.
Two crossed the 16-code threshold to brighter and none to darker.

The G39 negative check had 14,736 textured patches out of 18,162, only
7,062 reciprocal matches and 13 matches beyond one pixel. On 2,571 flat
edges the median absolute step was 5.28 codes with 590 darker and 102
brighter. The two scenes differ. There is no support here for moving
the entire G40 view. Neither run turned the native camera by mouse.
The measurements do not address image continuity during a native turn.

## TD-07 · Can a normal native drag eject the center?

Q-042, IF-033, EYE-11, CTL-14. G40 installed and used in True Depth
Fixed. Users report alignment and smoothness at rest with brief hitches
during a right drag. The counters sum offers that reached both shaders.
They do not identify what blocked the other offers, the pixel coverage,
actual runtime delivery or the duration of an individual pause.

Hold the game source valid and advance its native camera over the
lifetime of an older pair. Vary the boom, signed yaw rate, pitch,
lateral walking, display frequency, pair age, physical lean and IPD.
Count lost offers and orientation reversals using the actual two-eye
placement and projection. Include a release and a reversal. Compare
with the unchanged G40 decision on identical inputs. Separate a missing
packet, mode mismatch, rejected placement and actual binding failure in
normal aggregate counters. Maintain a zero-loss straight control.

Only change the worker route if normal turns can drop an otherwise
valid center. Require a registered center in both eyes with the actual
position, angular direction, spacing and pointer, including the first
and last affected frames. Keep the current travel bounds on reading
an older surround. No new input sampling, smoothing, waiting, shader
color blending or reduction in resolution. Reject nonfinite data, cuts,
teleports, maps, expired or unrelated offers, and test rejected motion
in one eye. Preserve separate True VR, Depth and the direct path. Stop
for an eye mismatch, unsafe older-image translation, source leak or
reversal. Retain the verified G40 player for rollback. Do not infer
physical smoothness from a software runner or average FPS.

## TD-07 result and reproduction

Run `HeadThreadTests --camera-turns` for the CPU path without a headset.
The same cases run before the two-device HeadThreadSoftware test.
The G40 placement code lost 12,852 of 81,216 offers. In 2,849 views the
displayed yaw stepped against the sign of the current native yaw change.
This explains how a game image available to both eyes can drop without
a missed headset submission. The earlier player's first 6,717 True Depth
views had 494 gaps, unclassified at the time. Those observations are
consistent with the mechanism. They cannot identify the cause of each
gap.

G41 records the existing camera continuity clock and current avatar
position on the same transfer as the game picture. The stereo worker
attaches the starting measurement only if it actually drew from that
view. On an excessive turn, require the same clock, map, generation,
newer sequence, and a pair of images no more than 250 ms apart. Check
both eyes for room travel below 28 cm. Check the avatar and orbit arm
after draw-camera registration to reject cuts. No dependency on mouse
polling or the precise drag button. In Follow, DeskTurn does not produce
a separate mouse preview, so that preview cannot be the evidence.

A verified turn can use the existing 3 m orbit envelope on the older
image. Keep the direction. Subtract half the magnitude of the change
in the stereo baseline vector from 2.99 m. Within 22 cm of this budget
ease only the midpoint travel toward the budget. Apply one common
translation to both surround reads and check both against EyeWarp again.
The center, pointer and label projections still use the actual eyes.
For glass, undo the translation in the old depth lookup behind a current
center pixel. Do not undo it in the bounded surrounding image.

| Absolute native yaw rate | Views | G40 lost | G40 reversed | G41 bounded surround |
| --- | --- | --- | --- | --- |
| 0 | 13,536 | 0 | 0 | 0 |
| 30 | 13,536 | 295 | 86 | 13 |
| 60 | 13,536 | 837 | 255 | 62 |
| 120 | 13,536 | 2,425 | 702 | 695 |
| 200 | 13,536 | 3,791 | 1,089 | 1,588 |
| 320 | 13,536 | 5,504 | 717 | 2,845 |

G41 lost and reversed zero in this matrix. Synthetic native images at
60 Hz, displays at 72, 90 and 120 Hz, camera arms of 6, 14 and 22 m,
both signs, wraps, releases, walking and head motion, worker steps
of 2, 4 and 6 game frames. Compare a separate controlled 5.8 m lateral
translation with the same image at the origin in TrueDepthSoftware
and TrueDepthHardware. Require both eyes to preserve the patterned
center and reject a false glass lookup.

For player assessment, difference successive matched totals and turns
lines with the same session. Kept counts successful pairs beyond the old
placement limit. Bounded counts successful pairs that shifted the outer
lookup. They overlap. Missing source includes expired or unavailable
inputs. Seat means different mode or generation. Placement means the
origin or basis was rejected. Binding includes a partially submitted
center. These four counts plus both eyes supplied must sum to views.
Only a physical turn can establish comfort. Check the edge and center
separately. The outer image can still lack newly exposed surfaces.

### Reading a player session

Run `python -B tools/BenchDepthTurns.py <add-on-folder>` with the normal
logs. It reads the latest launch and returns adjacent 8–12 second
intervals. It discards pairs spanning a mode change, source restart,
focus transition, count reset or disagreement with the world total.
The first report after a boundary supplies the baseline. A partial
last report is flagged separately. G40 reports have no reason fields.

In the G40 launch above, the 24 retained intervals with at least one
right-drag completion missed 1,865 of 20,491 center offers (9.10%).
The nine intervals without any reported completion missed 59 of 7,589
(0.78%). These are associations. A long drag can span intervals, and
moving through the game can change the workload. Preserve reported
view and source counts, compare the new reason buckets, and do not
turn these window-level counts into a per-gesture failure rate.
