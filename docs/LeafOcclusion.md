# Foliage and lettering in True VR Mode

## Reproduction

In Lion's Arch a palm stood between the game camera and the player. The
character stayed in place for a small circular head turn, with 10° of yaw
and 7° of pitch. The standalone recorder drove two simulated eyes at 60%
scale, 1,821 × 1,821 per eye. The game was running on the actual map.

One Fixed Mode observation put the centre of the eyes about 6 m from the
source camera. In Orbit mode the separation in the comparison was about
14 cm. Both can see the palm. They see different patches of ground and
different letters through it. Steering the camera to point the right way
alone cannot resolve that difference.

## Where the extra outline came from

1. **Lettering.** A name already clipped to the leaves in the game image
   was clipped again by the eye. [HudDraw](../src/HudDraw.hlsl) now uses
   the game's own complete glyph where an eye can test the line of sight.
   Each of the four depth samples makes its own choice. Missing depth or
   missing artwork keeps the original print. Real foreground depth can
   still cut a word. The normal build continues to reject wholly unprinted
   names. The choice is shared by the stereo pair.
2. **Surface direction.** The game's earlier lighting draw can read a
   different vertex declaration and normal map from the colour draw.
   [NormalMatch](../tests/NormalMatch.h) verifies the mesh, light input,
   programs and shared bindings. The earlier pass supplies its own layout
   and any additional compressed material maps. [EyeNormals](../tests/EyeNormals.h)
   runs the original programs on the current colour instances at equal
   depth, without writing depth. Ambiguous matches, insufficient storage,
   incompatible lenses and invalid inputs fall back to geometric normals.
   The shader reader also distinguishes hexadecimal literals containing
   `cb` from constant-buffer operands.
3. **Background lighting.** A softened edge often has the depth of the
   floor but part of the colour of a leaf. [The lighting pass](../tests/LitStereo.h)
   checks for [a nearer neighbour](../tests/MixedPixels.hlsli) beyond what
   the local slope explains. The same evidence now governs the gain field,
   direct sampling and the light carried into hidden areas. A footprint
   with no usable measurement can use the eye's surface lighting.
   Historical samples must also pass that check against their own depth.
   The search for a nearby real shadow reaches past the rejected fringe.

A full capture considers at most 512 early candidates and replays at most
384 matches. Extra maps share the existing compressed GPU pages, with an
8 MiB ceiling per capture. An earlier draw never supplies another
placement or changes which surface won depth. The per-eye pass keeps draw
order, skips redundant D3D11 bindings and starts with fresh state.

## Regressions and measurements

- Moving just the flat camera's mask changed 9,752 stereo samples in the
  failing label test. The corrected test reports zero. It also exercises
  a real blocker, missing artwork and gaps in measured depth.
- A separate diagnostic build drew the same visible labels with each
  policy into a private scratch target. D3D11 queries counted passing
  samples. Across 434 individual eye checks in Fixed Mode the count rose
  from 10,666,883 to 11,222,469. Across 467 in Orbit mode it rose from
  9,199,633 to 9,503,720. No check lost samples in aggregate. These
  include all visible labels in each view. They do not count unique
  letters or establish that every pixel is in the right place.
- In one original tilted view, zero of 160,203 depth-confirmed palm
  samples had a valid authored direction. In a repeat with the revised
  capture path, 160,130 of 160,130 did. The player did not move. The two
  captures were taken at different times.
- The synthetic wall uses one-, two- and three-pixel gaps between leaves,
  with a half-pixel lens change. Both filters must keep mean error and
  movement below two channel levels on a 0–255 scale. Switching only the
  discarded fringe colour of the previous observation used to move the
  current wall by up to 72 levels. The new test allows two. Separate checks
  keep a narrow real shadow beside the foreground object.

### Checks on the same camera inputs

[StudyWorld](../tools/StudyWorld.py) replayed six views using identical
colour, depth, materials, camera transforms and lighting history for each
comparison. [CompareAngles](../tools/CompareAngles.py) finds adjacent
samples with continuous eye depth and material where only the desktop
camera crosses an occluder. It subtracts the material change before
measuring the largest colour-channel change on a scale of 0 to 255.

| Input set | Comparable pairs | Missing in each | At least 20 before → after | At least 45 before → after |
| --- | ---: | ---: | ---: | ---: |
| Earlier capture without the extra palm maps | 63,505 | 635 | 12,009 → 4,947 | 2,077 → 884 |
| Capture with the recovered maps | 74,206 | 602 | 12,741 → 5,173 | 2,058 → 764 |

These are indicators of excess contrast. A true change in lighting can
also create contrast. The two rows use different recordings. Each row
changes the lighting code alone. Neither row counts changes in the UI.

On the recording with recovered maps, the average movement error for
106,178 newly exposed samples went from 9.75 to 9.29. The number of large
changes (45 or more) fell from 1,988 to 1,833. Where both views were
blocked, 94,639 samples went from 12.50 to 12.13, with large changes
falling from 3,765 to 3,632. Where two or more game cameras agreed, mean
error remained 2.52 across 5.24 million visible samples.

There is a limit to what this corrects. On the older inputs without those
surface maps the average movement error fell slightly, but some severe
changes increased (2,760 to 2,839 on newly exposed surfaces, 4,758 to
4,778 behind both views). Keep both comparisons when changing the filter.
A single measure of static edges can conceal a regression in motion.

### Texture pressure

The first replay fix could still drop a complete normal map on a busy
frame. [SharedBlocksTests](../tests/SharedBlocksTests.cpp) reproduced the
failure with a full colour page on a real pair of Direct3D devices. In
[SharedBlocks](../tests/SharedBlocks.h) each of the two compressed formats
now has a reserved 256-row area outside the colour packer, using the same
keyed handoff. This preserves the original 16 and 48 MiB colour limits
and adds at most 4 and 8 MiB of allocated storage per capture lane. The
extra map data actually copied is still bounded at 8 MiB total per scene.
No CPU texture readback was added.

In a night-time repeat, the diagnostic build recorded 299 Fixed, 253 Orbit,
then 256 Fixed scenes. Across all scenes the renderer met all 37,920
requests for extra maps by reuse or transfer. Repeated requests for the
same view in a scene count once. Peak transfer was
3.48 MiB. In 180 captures the ordinary packer reported over 20 fallbacks.
None lost the extra inputs. At the second tilted Fixed angle, the earlier
attempt had 0 valid directions on 173,465 depth-confirmed palm samples.
The repeat had 173,564 of 173,564. These counts cover this scene only.

For local diagnosis, the lab frame recorder writes `direction-maps.tsv`
beside `mips.tsv`. Columns are capture sequence, distinct views, ready
views, bytes staged for extra inputs, budget declines, block transfer
declines and total block fallbacks. Sequence numbers restart between runs.
The regular add-on does not write this file.

### Timing and scope

In the three end-to-end runs, after the first 1.4 seconds, the simulator
produced 67.6, 61.8 and 62.8 stereo pairs per second. Earlier daytime runs
at the same spot produced 70.7, 71.0 and 68.1. Lighting, crowds, how much
geometry GW2 submitted and recording overhead varied. The recordings do
not isolate the cause of that difference. These timings include the
simulator and exclude the real headset, streaming and compositor.

The recordings contain both eye outputs before the HUD. The UI evidence
comes from the separate label visibility queries and shader tests. The
regular release build repeated all six recovered-map inputs with the
same output image and depth hashes as the candidate.

### Alternatives tested offline

Weighting every partly covered measurement removed another 148 strong
edges in the daylight replay, but the lighting time rose from 3.06 to
4.24 ms for two eyes. Extending the check to the four adjacent samples
only at suspect edges reduced that penalty. Lighting took 3.26 ms
against 3.04 ms for the version retained. These are medians from
`LightingCost --gpu 14 7 0` on two recorded eye inputs. The runs alternated
in ABBA order. They exclude the first two readings per pose, shared
reference work, geometry, streaming and display.

That second alternative removed 139 more strong adjacent contrasts in
daylight. It removed 16 of 1,833 large changes on 106,178 newly exposed
samples. On the independent night recording it removed 14 of 63 strong
contrasts, but the same seven of 7,297 newly exposed samples still
changed by 45 or more. Night motion was sampled at 401 columns. Both
alternatives remain outside the installed version. Revisit a wider check
if the partial coverage can be computed once during scene preparation.

### Repeating the check

1. In the local stereo recorder, capture a stationary view, a small
   diagonal tilt and a different angle from the same spot. Use matched
   pairs of clean scene, eye material, original and eye depth, incident
   lighting and previous lighting. Keep the time of day similar within a
   set. Do not combine recordings from different maps in the same study.
2. Use different output tags and the same raw files. The example assumes
   separate working builds and three recording directories. Provide
   local paths in place of the capitalized placeholders. Use `--incident` for software replay in place of `--gpu-incident` if appropriate.
3. Check common and absent counts, camera motion, visible surfaces and
   edges. Keep the results, inputs and local paths outside the repository.

```powershell
python tools/StudyWorld.py TAKE1 TAKE2 TAKE3 --exe OLD/LitStereoTests.exe --tag before --gpu-incident --out STUDY
python tools/StudyWorld.py TAKE1 TAKE2 TAKE3 --exe NEW/LitStereoTests.exe --tag after --gpu-incident --out STUDY
python tools/CompareAngles.py --out STUDY --report comparison.json --tag before --tag after --edges --full
ctest --test-dir BUILD -C Release --output-on-failure -R "^(HudSoftware|NearLightSoftware|MixedOutlineSoftware|SharedBlocks|DrawBatch|Instance|ProjectionRows)$"
```

In a physical headset, check the same gap next to a frond in Fixed and
Orbit. When the head moves in a circle, the plant itself should occlude
the surroundings. Look for a second set of dots or an inverted leaf on
an uninterrupted surface, or for a word disappearing while the leaf
is visibly to one side. A feature that moves exactly with the real
frond may be legitimate occlusion. The fixed-camera replay cannot
evaluate wireless delivery or what the headset compositor displays.
