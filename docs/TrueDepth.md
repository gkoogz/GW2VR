# True Depth

True Depth uses the latest GW2 scene in the middle of an immersive stereo view.
Its left and right views keep the True VR surround. There is no theater frame.
It uses the game camera's orbit at neutral sensitivity and offsets so the two
cameras can agree. Switching back restores the user's previous camera choices.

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
--orbit --strict --glance --repeat and the 60% simulated Frame. A is True
VR Orbit, B is True Depth, order ABBA. Record seconds [4,29) of each 30 s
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
