# True Depth

True Depth uses the latest GW2 scene in the middle of an immersive stereo view.
Its left and right views keep the True VR surround. There is no theater frame.
In **Start → True Depth**, check **Orbit** to move around the character
with the game camera. Clear it to look around from behind the character.
The quick menu has the same checkbox. Switching cameras keeps True Depth
running. It remembers its own checkbox and sensitivity across restarts.
True VR and Depth still share their previous Orbit choice.

The original 0.9.51.37 camera remains the default, with Orbit on at 100%.
An orbit gain farther from 100% or a fixed seat can reveal areas absent
from the camera image. The surround supplies them. The two regular True
VR camera offsets stay saved for True VR. ID 4 means the original True
Depth camera. ID 5 means True Depth Fixed. Neither is a theater mode.

## Steady orbit

The correction uses the shortest angular distance from the current
absolute headset direction to the preceding filtered direction. Tiny
errors decay on the predicted display clock. Even a movement entirely
made of small steps reaches the same angle when the head comes to rest.
Each axis separately releases the filter as speed or travel increases.
At 36 degrees per second or a 0.60 degree gap the sample passes directly.

The controller uses the corrected direction with its own angular rates.
The camera boom receives the same adjustment in both stereo paths. A
finished pair keeps its original adjustment for reconstructing its old
origin. Only the new pivot uses the new adjustment. Physical OpenXR eyes,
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
  inject old world color. Full peripheral coverage remains available even
  when the center packet disappears. No permanent hole in either eye.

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
