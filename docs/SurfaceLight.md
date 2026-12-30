# Specializing the second lighting pass

The leading program attempts to shade every eye pixel and leaves a
binary D16 completion mark. The second draw runs behind the equality
test. Its unmarked pixels include both requests for a lighting estimate
and final discards. Never assume that every unmarked pixel has material.

In the separated, dense recovery path the eye can only request a second
lighting calculation when it has geometry at a **positive native depth**.
The source scene can reconstruct a clear ray, but that does not change
the sampled depth. A reconstructed clear either completed on the first
draw or was deliberately discarded. All positive depths in this path
bypassed reconstruction on the first draw. Thus the residual shader
can discard a clear or invalid depth at once. Other discards, including
a failed match at positive depth, retain the ordinary ownership checks.
The leading shader still processes the sky.

Both programs specialize the known scene options. They use the original
surface, lighting search, half-resolution estimate, materials, camera,
eye, blend state and D16 completion target. The only added GPU objects
are the optional shader programs. No extra image, readback, geometry
cache, delay, resolution change or colour sharing between eyes is
required. [SurfaceLight](../tests/SurfaceLight.h) checks the actual
options, including whether the refraction program is available.
A missing program disqualifies its entire pair. Other scene paths,
the lighting history, visibility masks and the one-pass fallback
continue to use ordinary lighting.

## Reproduction

* `ctest -R DenseLight` runs synthetic disocclusion, clear and
  foreground cases against both branches with a software adapter
  and any available hardware. It exercises the sparse fallback,
  wrong flags and both directions of eye offset.
* In a compatible recording run `SparseLightCost --gpu --surface 10 0 7`
  with the actual pose numbers. Use `GW2VR_COST_INCIDENT=1` only
  if matching incident light inputs are present. Run again with
  `GW2VR_COST_COMBINED=1` to check combined lighting. Omit `--gpu`
  for software comparisons. The offline probe requires the actual
  compiled shader family on the trial side. It reads all attachments
  after timing. Missing metadata and missing images are errors.
* The diagnostic host records ordinary and specialized eye counts
  separately before refraction and on the combined path. Use the
  `surfacelight` marker for trials. Repeat with no marker. Verify
  that both branches execute in the declared runs before attributing
  end-to-end changes to the new code.

## Replay results

The Radeon returned identical RGBA, D32, completion marks and recovery
owners at all 89,925,840 checked pixels. These are ten views checked
twice. The software renderer matched 13,264,164 pixels from two of
those views in both paths. Three other older sets lacked either eye
metadata or the clean input. They provided no measurements.

GPU timings below are medians of the per-view averages across ten
interleaved rounds, in milliseconds per eye for this lighting stage.
The last column uses differences on the same view. Other stages can
overlap or absorb these savings.

| Eye size | Illumination | Path | Views | Ordinary | Specialized | Saved |
| --- | --- | --- | ---: | ---: | ---: | ---: |
| 1821 | Incident | Combined | 8 | 2.134 | 1.862 | 0.268 |
| 1821 | Incident | Before refraction | 8 | 1.969 | 1.891 | 0.078 |
| 3036 | Recorded surface | Combined | 2 | 1.951 | 1.807 | 0.144 |
| 3036 | Recorded surface | Before refraction | 2 | 1.838 | 1.754 | 0.084 |

This comparison says nothing about the relative cost of changing eye
size. The large captures came from a different scene and had no incident
light recording. The timing host is the next check for a delivery gain.
