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
* The shader tests a round trip and the local depth footprint. Unobserved
  pixels, invalid samples and disocclusions use True VR. At the edges the
  two pictures can mix only at comparable depths. Conflicting surfaces have
  one owner. The winning depth feeds HUD visibility. Draw the HUD once.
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
