# Depth theater surroundings

## G37 · Visible color for the floor and ceiling

The G32 ray test below is historical. In ordinary Depth gameplay, G37 reads
the same pre-interface world image shown inside the screen. The old ceiling
test could miss everything when the game camera pointed down. A missing
sample held the old room color. With enough misses the room could stay at
its initial gray-blue even in a vivid scene.

Each band has six patches across two rows. Four bilinear lookups per patch
give 48 taps per band, at most five times a second, shared by both eyes.
The lower rows sit at 79.2% and 89.6% of screen height with a gap over the
character. Wider upper rows sit at 7.4% and 18.6%. Their color can come
from a roof or forest as well as the sky. Hue and brightness give a bounded
vote. Uniform snow and dark scenes still participate. No ray, near-plane
test, player position or depth readback is needed to light the room.

The component median across three observations, slow blend, pause handling
and seat-relative geometry stay in place. A single sampled white flash
has no sustained influence. A long cast can still color the room because
it is part of the visible game world. Map art, loading images, the HUD and
the already composited desktop are excluded. This setting applies to the
two Depth theater choices. The world surrounds the player in True Depth.

For regression testing, the shader fixture paints the screen outside the
intended bands and the entire interface magenta. It removes depth, tilts
the camera straight down and checks the same upper and lower colors. It
also exercises a repeated source, interrupted fades, seams and both eyes.

## Q-031 · Can the room borrow scene light without inheriting motion?

The player control is G31 at ba2eb22, installed after the 1.3 reference
cutoff. See DEP-01, DEP-02, DEP-09, IF-033 and IF-035. The game supplies a
pre-HUD world, one positive linear depth image and the matching camera.
The old Depth sheet clears everything outside the mesh. The portrait
backdrop in CurvedScreen uses painting layers and is not a source of live
ground or overhead colour. Q-026 covers turning inside a fixed theater.
None of those tests measure the colour outside the live game.

### Decision before testing

Keep the original clear as the control. Compare the same stereo sheet
with a seat-anchored circular floor, distant wraparound gradient and a
soft shadow behind the rim. Sample four downward and four upward points
from the same game picture. Compare against known coloured ground and sky,
including obstruction, an absent player, a missing sky, a full-screen
flash, repeated packets, a camera turn, and a transition. Change the
final UI independently of the pre-HUD source. Inspect both eyes, panel
curvature, scale and a shifted seat. Require full agreement inside the
opaque panel and unchanged input. Reject stereo disagreement in colour,
drift with virtual heading, a jump after a long gap, or a single bright
sample driving the room. Do not treat unavailable off-camera sky as data.

Use software stereo first. Keep the hot path free of CPU texture reads,
game redraws, extra full-size GPU surfaces and per-frame allocations.
Measure the incremental pass on hardware if idle, separately from any
end-to-end claim. Use the existing guarded storage only for small local
test evidence. Stop at the first repeatable failure and use it as the
next control. If the GPU path is unavailable, retain the original clear.
Keep G31 and user settings available for rollback. No need to alter the
actual game camera, inputs, player resolution or True VR world.

### Implementation in G32

Interface → Depth Mode theater → **Match room to the scene**. On by
default in Depth with or without Orbit. Turning it off restores the
original dark clear. The screen and the contact use their existing
placements and lens. True VR, the demo and a temporary projection while
waiting for geometry do not start observations.

1. At the end of the world draw, keep the same packet's physical feet
   relative to its camera. The supplemental point has its own validity
   flag and never enables a walking or targeting sample.
2. On the headset device, project a horizontal square around the feet
   and a second square above the character. The half-width of the first
   is 14.5% of the forward distance bounded to 0.9–2.8 m. The second
   rises 85% of that forward distance bounded to 4.5–24 m. Its half-width
   is 48% of the rise. An offscreen corner can use a fallback ray from
   the corresponding image quadrant. There is no new world render.
3. Each candidate is checked against the existing opaque linear depth
   and its height. Floor hits must agree in distance and elevation.
   The ceiling prefers open sky and accepts higher geometry such as
   a canopy or roof. Invalid hits contribute nothing. Reduce the weight
   of intense highlights. An invisible sky cannot be sampled.
4. Update from a new world packet at most five times per second. Two
   compute lanes take up to eight depth reads and eight bilinear colour
   samples. The two 2×4 RGBA32F history images contain 256 bytes of
   texels in total, excluding driver alignment. No readback or allocation
   per observation. Both eyes share the same swatches and display clock.
5. For each band take a three-reading component median and approach it
   by 8.3% per tick, limiting the largest display-space step to 0.028.
   Blend continuously over the next 200 ms. Bad or missing samples
   cannot seed the median. A rewind, changed generation or a gap over
   one second restarts from the last displayed colour. A reused packet
   cannot start a new measurement. A stationary loading card can retain
   light. Character-select paintings keep their existing surroundings.
6. Intersect physical rays with a disk 1.28 m below the seated origin
   and a cylinder at 12 m. Fade the pool into the wall and softly into
   the overhead colour. The screen shadow follows the same curved or
   flat mesh, with a longer lower penumbra. This costs a background
   triangle and a rim draw per eye, in addition to the occasional compute
   dispatch. A target failure leaves the original fallback available.

### Checks and counterexample

The software D3D11 fixture put false magenta in the HUD and everywhere
except the sampled regions. The steady green floor and blue sky measured
(33, 82, 38) and (43, 63, 114) in the sRGB target. Reversing the scene
gave a maximum one-code step in the 36-sample 30 Hz test. A white flash,
a nearby occluder and a downward camera did not recolour the wrong band.

The first pause test failed. Interrupting an unfinished blend made the
room jump to its pending destination on return. Reconstructing the last
displayed mixture in the GPU history fixed the generation-change, repeated
packet and clock-rewind tests. Keep these three cases. The final comparison
also checked 219,535 opaque panel pixels for equality and 30 projected edge
samples. Two sides lay outside the test optics and were explicitly counted
as cropped. A software eye is not a headset comfort or GPU cost measurement.
