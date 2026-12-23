# Visibility and rendering cost in True VR Mode 0.9.50.13

The release build passed 91 selected CTest cases, including all 46 `offline-vr` cases, and 121 Python tests. The hardware comparisons below ran separately. There was no live headset run for this revision.

## What the data measures

The character update path from [0.9.50.12](Release5012.md) is unchanged. This pass targets redundant work in rendering the world. It keeps the per-eye size, field of view, distances, textures, LODs, cache lifetime, scene and animation cadence, shadows and reflection quality. There is no new user setting. The simulated poses and offscreen GPU tests below do not measure Steam Frame delivery, GW2 frame rate or perceived smoothness.

[MeasureRetained](../tools/MeasureRetained.py) counted 39,761 primary draws and 5,397 retained draws across 79 archived GW2 poses. 58 poses used at least one retained draw. The retained share was 26,439,348 of 266,550,351 submitted indices (9.92%, including instances). The quantities cover the recorded geometry pass only. An index count is a measure of vertex work and says little about the cost of lighting or overlays.

20 poses also had a complete left-eye draw-ID image. 1,017 of 1,103 retained draws left zero final pixels in that diagnostic image. They accounted for 2,926,194 of 3,143,085 retained indices. Primary geometry also had 5,383 empty draws out of 10,440, accounting for 18,671,850 of 68,175,291 indices. A diagnostic shader paints the draw ID. It can differ from a real material at cutouts. A later draw, an offscreen view or depth rejection can all explain a zero. The right eye may see a different surface. **No visibility decisions use these results.** Captures with no image contribute to draw counts only.

GPU timestamps from 58 older captures also pointed to lighting. For example, during reuse of an existing world view, two of the heavier runs recorded medians of 5.49 and 5.33 ms for lighting against 1.34 and 2.68 ms for geometry across both eyes. These are historical examples with different graphics work and clock speeds. GPU scheduling gaps are included. They explain why the optimization trials covered more than scenery.

Of the recorded retained indices, 18,802,182 came from draws in the 2,048–98,304 index range tested for whole-mesh rejection. Summed by pose, 23 of the 79 views passed 262,144 such indices. A pose may combine different packets or omit hidden calls. The renderer applies the threshold separately to each packet, checks the vertex range and also checks its age and orientation. These historical counts cannot establish how often the optimization will activate in the headset.

## What the new renderer does

### Reuse bindings across passes

The renderer walks the same source packet for opaque geometry, refraction and late effects. It already cached the differences between adjacent draws. Skipping an intervening pass used to force the next draw to send all bindings to the driver. [NativeStereo](../tests/NativeStereo.h) now compares the next draw with the last one actually sent to the device. This includes resources that must become unbound, constant ranges, textures, viewport substitutions, light sources and transforms. Animated streams and refreshed camera samples still force their required updates. The first draw, private depth, reflection, interval changes and changes to the sampled background keep the conservative resets. Draw order and blend order are unchanged.

### Test retained scenery twice

1. **Whole mesh, before submission.** Only large, reused packets from other directions warrant measuring. The first two visits skip setup. The packet must have at least 262,144 eligible indices, with the forward-axis dot product at most 0.42 relative to the source camera. These conditions select where to spend work. Only an eye-plane test can remove the draw.
2. **Individual triangles, before expensive history checks.** The [position link](../src/ShaderLink.cpp) uses each eye’s actual projected vertices. If all three lie beyond the same left, right, top or bottom clip plane, it can skip the older depth and avatar tests. A separate test can skip a back or front face only if the game requested that winding and the entire triangle lies safely inside the clip volume. Back-face culling depends on winding, while occlusion depends on other geometry hiding the surface.

[HistoryBounds](../tests/HistoryBounds.h) measures the original vertex shader with its original constants, stream offsets and instance records. It runs only on the private stereo device. It visits the vertex range from zero through the greatest referenced index. The validated range covers every possible index. An unused vertex can only enlarge the box. The prefix must have at most half as many vertices as the index stream. Skinned, refractive, surface and vertex-texture calls are excluded. Draws outside 2,048–98,304 indices including instances stay on the ordinary submission path.

Each job handles at most 48 draws and 98,304 points. A 1.5 MiB stream buffer is reused. The GPU reduces groups of 384 points to min/max extents. One job at a time can copy at most 9,728 bytes to a staging buffer. A later pair polls the stream count without flushing and uses a nonblocking map. A failed allocation, invalid box, mismatched point count or late result leaves the affected calls available. Every extent belongs to the immutable draw list that produced it. Transferring an unchanged list preserves its measurement. Filtering or discarding the list also discards the association.

The box includes clip X, Y and W and the reconstructed homogeneous coordinate, including the rounding interval used by the position link. Four asymmetric support-plane tests use the same camera transform as the renderer. There is no size threshold for visibility, no reuse of a previous frame’s visibility and no shared verdict between eyes. A rapid turn or a change in eye offset is evaluated immediately.

The winding test respects both front-face conventions and keeps two-sided materials. Edges, nearly degenerate triangles, eye widths or heights below 32, and uncertain winding stay with the hardware rasterizer. The shader uses unused elements in the history matrix. If different winding modes share one transform, the first conflict disables manual winding checks until a natural transform change. At forward-axis dot products above 0.8 the conflict also defers clip rejection to hardware. Side and rear packets retain the extra plane test. This avoids repeatedly uploading an otherwise identical matrix. The usual fixed-function rasterizer remains active. Current character and primary draws bypass this early history rejection.

### Skip fully hidden reflection work

For an eye with a planar reflection, a small coverage test replays the surface’s geometry against the eye’s current opaque depth with no color or depth writes. The test admits depth ties, uses the original vertex and raster states and requires known fixed coverage for every consumer. A [D3D11 predicate](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-setpredication) conditions the mirror dispatches on at least one passing sample. It is cleared before subsequent passes. When every refractive draw uses the mirror, the same predicate also protects the background copy and the linear depth conversion. With mixed glass and water, the shared resources are prepared unconditionally. The reference guide, lighting and actual refractive draws retain their original paths.

Each eye gets its own query. If even a sliver passes, the full mirror is available to that eye. Unknown coverage, an incomplete replay, a missing query, more than 48 draws or more than 65,536 indices bypasses the test. Eye and frame audit builds also bypass it so they can still inspect the intermediate reflection image. On a later visit, the CPU checks for an older result [without flushing the command buffer](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ne-d3d11-d3d11_async_getdata_flag). An unfinished test keeps the full path. A visible result or a query error buys three visits at full quality with no probe, including the current visit. Only a fresh GPU result for the same eye can skip work. This keeps frequently visible surfaces from paying for a probe on every pair.

### Remove unreachable lighting work

The [lighting shader](../tests/LitStereo.h) has a variant for the opaque pass immediately before separate refraction. In this mode flag 4096 already makes the inline water estimate false. The variant lets the compiler eliminate just that branch. The separate refraction pass still runs. Combined rendering and failure to create the optional variant use the ordinary shader. The [shader baker](../tools/BakeStereo.cpp) embeds the two variants in the release build.

## Comparing costs and pixels

Tests used the RX 7900 XT offscreen with delays between submissions, alongside separate D3D11 WARP software tests. The larger device fixtures use 1,821 × 1,821 pixels per eye, the 60% test size from a 3,036-pixel reference. Synthetic fixtures render with the real replay code. The lighting test uses recorded intermediate inputs from GW2. Comparisons use the same source, pose and resolution in each arm and include exact reversed-depth bits as well as full color. They cover the sampled outputs. They cannot guarantee equivalence for every material, driver and pose.

The tables show milliseconds for individual operations. They have different scopes and must not be added together or converted into headset FPS. Device timestamps can vary with clock changes, scheduling, copies and other applications. CPU times describe submission, excluding the test’s wait for the GPU.

### Submission

The [binding test](../tests/HistoryCost.inl) uses one eye and two passes with textures, different vertex constants and green/blue markers. The order of the two variants alternates. It runs 32 pairs per pattern and reports the last 28. The first pair, fifth pair and final pair in every pattern must produce identical color and depth with both colors present. The short WARP regression covers both eyes and packed and unpacked buffers. [Full results](Submission5013.csv) include slots, uploads and GPU timings.

| Effect order | Draws | Tracked binding calls | Transform uploads | CPU median A | CPU median B |
| --- | ---: | ---: | ---: | ---: | ---: |
| Contiguous tail | 760 | 996 → 996 | 2 → 2 | 0.104 → 0.098 | 0.089 → 0.095 |
| One in five | 760 | 3,628 → 996 | 304 → 2 | 0.383 → 0.180 | 0.282 → 0.145 |
| One in 29 | 760 | 1,457 → 996 | 55 → 2 | 0.127 → 0.107 | 0.125 → 0.100 |
| Alternating | 1,200 | 12,000 → 1,561 | 1,200 → 2 | 0.789 → 0.241 | 0.782 → 0.229 |

The alternating case deliberately maximizes state changes. Normal packets can be close to the contiguous case, which had identical binding counts and a small timing change in either direction. The two runs were taken before and after the final changes to history clipping. Neither fixture uses retained meshes. The renderer counts selected API calls, excluding raster and blend changes. GPU medians for these patterns changed by less than 0.003 ms.

### Retained scenery and face orientation

[All 20 scenarios](Visibility5013.csv) include 32 alternating stereo pairs per variant. Each pair renders a moving view in both eyes. The control disables mesh rejection, the early history triangle test and binding reuse across skipped draws while keeping the same shader build. The warm medians use the last 22 pairs. The file also includes means over all 32, including cost to measure the geometry. These means are sensitive to outliers. The fixture compares full color and depth after the timing sweep at −8°, 2°, 93° and 175° for both eyes, totaling 160 image comparisons.

| Stereo scenario | Retained indices skipped before submission | Median GPU time |
| --- | ---: | ---: |
| 80 meshes, 108° from the source view | 96.36% | 0.127 → 0.067 |
| 105 meshes, 99° | 88.51% | 0.183 → 0.082 |
| 71 meshes, 158°, below survey threshold | 0% | 0.086 → 0.071 |
| Reverse winding | 0% | 0.093 → 0.073 |
| Two-sided surfaces | 0% | 0.143 → 0.131 |
| All in front | 0% | 0.096 → 0.093 |
| Wall in front | 0% | 0.131 → 0.131 |
| Alternating winding | 0% | 0.252 → 0.253 |
| Alternating winding at 98° | 88.12% | 0.195 → 0.073 |
| Only the second mesh flips | 0% | 0.169 → 0.178 |

Zero in the middle column still permits GPU triangle rejection. Median GPU time fell in 16 of 20 scenarios. When just the second mesh flipped, the result went the other way. That case was slightly faster in a previous trial (0.171 → 0.169 ms). [An extra nine scenarios](PreviousLink5013.csv) used the previous shader generator in the control arm. This earlier prototype was slower for alternating winding, 0.252 → 0.274 ms. That result motivated the final forward-view fallback above. In the final sweep the small 26-mesh case cost 0.063 → 0.067 ms and a visible 96-mesh case cost 0.101 → 0.103 ms. Small improvements or regressions of a few microseconds should be treated as inconclusive. In a direct cost comparison over 48 pairs on the denser 105-mesh scene, the GPU alone took about 6.05 ms in aggregate after the first pair. Measuring the expanded index stream as well took 5.32 ms. Switching to complete vertex prefixes lowered this to 4.06 ms. With the final limits, the 105 meshes take three measurement batches, down from eleven. Camera changes can still retire a packet before the cost of measuring it is recovered.

The [geometry regression](../tests/HistoryBoundsTests.cpp) also covers the following.

* 12,000 asymmetric box cases, with all 8,936 rejections verified against all 16 corners of their four-dimensional boxes.
* 64 irregular triangle images including near-plane crossings, mirrored windings, thin geometry and extreme eye frusta. The hardware and software counters showed 296,960 → 118,514 emitted primitives, a 60.1% reduction for this synthetic workload. The count includes geometry hardware clipping could also have removed later.
* 88 moving views per buffer layout using a lower test threshold for small fixtures. The test omitted 639 of 1,408 retained submissions and matched 5,660,160 color and depth locations per layout. Software tests exercised both layouts, the hardware sweep used packed ranges. A separate comparison used the shader generator from [0.9.50.12](https://github.com/gkoogz/GW2VR/commit/f9cd1cc68fa08d5727af49a18b1808975714f1d6) for the control, with the same results.
* 144 winding controls, both eyes, no-cull mode, a sliver visible to one eye, sudden reversals, sparse index ranges, an in-flight result moving into a new scene and the automatic thresholds used in the installed add-on.

### Reflections

The [reflection fixture](../tests/ReflectionVisibility.inl) measures coverage, background preparation, mirror generation, linear depth and refraction for one eye. [Full results](Reflection5013.csv) give the per-case counts. The small visible and hidden cases each have ten measured pairs. The edge case has five per eye.

| Surface | Median GPU time |
| --- | ---: |
| Fully visible quad | 0.334 → 0.359 |
| Fully hidden quad | 0.259 → 0.022 |
| Sliver, left eye hidden | 0.331 → 0.020 |
| Sliver, right eye visible | 0.332 → 0.329 |
| 55,296 indices visible | 0.341 → 0.333 |
| 55,296 indices hidden | 0.245 → 0.031 |

All 42 color and depth comparisons matched. On the Radeon all 16 occluded checks ran zero mirror compute invocations. All nine visible checks kept the reflection. The comparisons include 14 views moving across a silhouette, two with a shared glass pane in front of hidden water, unknown coverage, large meshes and the gap between probes. The software device also matched all 24 comparisons, but its pipeline statistics reported compute work on hidden cases. Savings depend on the driver and scene. The small visible quad cost 0.025 ms more at the median in this run. An earlier 194,400-index surface took 0.335 → 0.371 ms when visible and is now over budget.

### Lighting on game captures

[LightingCost](../tools/LightingCost.cpp) used 12 archived left-eye views across six different GW2 capture folders. Each replay samples the recorded world inputs at pixel centers. This isolates shading and preserves the same input to both variants. It cannot recreate the visibility of a newly rasterized scene. The comparison covers lighting and its scatter work, excluding the reference measurement, geometry, refraction, HUD, display transport and presentation.

An initial harness alternated two shaders on a single history, preparing the reference only before the first draw. This introduced a strong order effect. Recomputing the reference before each draw on a shared history advanced the second arm by a frame and changed its colors. Neither timing is used here. The final benchmark gives each variant its own history, the same sequence number, its own reference update and the same delay before every draw. It alternates which shader goes first, discards two warmups and times 12 renders per variant per view. The second run reverses the order of the six capture folders.

| Run | Views faster | Base median | New median | Median per-view saving |
| --- | ---: | ---: | ---: | ---: |
| A | 11 / 12 | 3.309 ms | 3.115 ms | 5.18% |
| B | 12 / 12 | 3.238 ms | 3.148 ms | 4.54% |
| Both | 23 / 24 | 3.294 ms | 3.147 ms | 4.89% |

The two time columns are medians of the per-view median times. The last column takes the median of each view’s relative saving. [All timings](Lighting5013.csv) include the 1.27% slower result. Across both runs, comparing draws that went first separately from draws that went second gave 4.92% and 4.71% median savings respectively. The first and last outputs of each comparison matched in all 48 image pairs, including alpha and depth. This corresponds to 159,169,968 pixel locations checked across repeats and 39,792,492 across the distinct views. Four additional software views tested a 343-pixel world upscaled to 511 pixels. Two of these forced combined rendering as a negative control. Both world and display images matched.

## Experiments left out

| Approach | Decision and evidence |
| --- | --- |
| Depth-based rejection of whole cached meshes behind walls | GPU tests built indirect draw arguments against the current primary depth. The closed wall reduced 373,312 emitted triangles to 64. With a 28 mm gap it kept the sliver, with 9,784 emitted triangles. Color and depth matched. Yet at 294,912 and 983,040 stereo indices the pass cost rose from 0.133 to 0.249 ms and 0.208 to 0.239 ms. At 2.76 million indices steady cost fell from 0.324 to 0.243 ms, but including measurement the mean went from 0.343 to 0.406 ms. Keep hardware depth testing for these draws. The reflection predicate targets a larger cost per successful skip. |
| Reject a whole mesh using a cone of normals | The conservatively bounded version could prove only 24 of 144 winding controls safe to skip. In an all-back-facing workload it removed 22.7% of indices, while CPU time rose from 0.045 to 0.059 ms for a GPU saving of 0.004 ms. Keep per-triangle checks. |
| Apply early rejection to every current draw | A 340-object current scene took 0.114 → 0.118 ms GPU and 0.059 → 0.072 ms CPU. A denser case improved, but the common small draws did extra work. Limit it to historical geometry. |
| Measure every angle or every indexed vertex | A front-oriented case with limited clipping went from 0.156 to 0.172 ms mean GPU time. Restrict measurement to large side and rear packets and dense vertex ranges. Never discard geometry on a budget alone. |
| Force a matrix upload on each winding change | A mixed case increased GPU time from 0.250 to 0.286 ms and CPU time from 0.041 to 0.078 ms. Hand mixed winding back to the rasterizer until another upload is required. |
| Cache three buffers for different winding modes | On the alternating workload, GPU cost changed from 0.252 to 0.263 ms and CPU cost from 0.041 to 0.051 ms. The extra state switches outweighed the benefit of rejecting more triangles. |
| Swap triangle indices to normalize winding | The irregular-triangle software test found a color or depth difference. The renderer keeps the original indices and vertex order. |
| Precompute pass start and end positions | A separate test of this technique left the binding count unchanged. CPU effects were small and inconsistent, including 0.123 → 0.125 ms in the sparse case. Comparing state across gaps accounts for the repeatable savings. |
| More aggressive lighting specialization | A wider shader changed 11 of 19,896,246 pixel locations by one color step. Full loop unrolling changed two pixels and slowed the pass. Shorter loops and branch hints had no repeatable extra benefit. See [earlier trials](Release5012.md) for the rejected split sky pass and other quality tradeoffs. |
| Reduce resolution, LOD, cache duration or character cadence to buy time | These change the requested quality or interaction. No new reduction is enabled. The existing optional adaptive world resolution continues to work as before. |

## Reproduce and interpret the checks

Build the Windows x64 Release configuration with testing enabled. The timing executable is excluded from the ordinary build. From the source checkout, adjust the build path to match your build directory.

```powershell
cmake --build build --config Release --target HistoryBoundsTests LitStereoTests LightingCost
ctest --test-dir build -C Release -R '^(HistoryBounds|ReflectionVisibilitySoftware)$' --output-on-failure
$bin = (Resolve-Path "build/Release").Path
& "$bin/HistoryBoundsTests.exe" --passes
& "$bin/HistoryBoundsTests.exe" --measure heavy
```

The optional, paced hardware trials run offscreen. Use one command at a time. Omitting the last scenario name in the geometry timing command runs every fixture. A negative GPU time means no usable timestamp.

```powershell
& "$bin/HistoryBoundsTests.exe" --hardware
& "$bin/HistoryBoundsTests.exe" --measure-device bulk
& "$bin/HistoryBoundsTests.exe" --passes-device
& "$bin/LitStereoTests.exe" --gpu-visibility
```

For lighting, use a local compatible GW2VR audit folder with `eyes.tsv`, `camera.tsv`, left-eye color and depth, native and reference targets, and the refracted-depth marker for each selected pose. Substitute pose numbers that exist there. Adding `--combined` immediately after `--compare` checks that both arms use the ordinary shader. The compare mode also checks the resolved display image when scaling to a larger display target. Raw game captures are excluded from the repository and distribution.

```powershell
& "$bin/LightingCost.exe" --gpu-spaced --compare --scale 1821 1821 12 5 10
```

For archived draw evidence, run the following from the source checkout. The tool reads `owners.tsv` files and verifies the ordinal sequence, image dimensions and draw-ID markers before counting. The optional image analysis requires NumPy.

```powershell
python tools/MeasureRetained.py "path/to/local/audits"
python tools/MeasurePlayer.py "path/to/addons/Nexus/Nexus.log" --stalls
```

The new `Retained scenery` line in the normal log reports candidate, measured and skipped draws, followed by skipped and candidate indices for each eye. [MeasurePlayer](../tools/MeasurePlayer.py) collects those windows under `inputs.scenery`. A missing entry means no such data was reported. Fractions refer to indices in eligible retained draw submissions before GPU processing. They exclude the primary world, GPU triangle rejection and mirror work. A difference between eyes is expected at occluding edges.

For a live evaluation, compare the same location, eye target, actual world target and graphics settings. Include still views, fast head turns, right-drag while strafing, a turn back to the start, looking across water and looking away behind a wall. Compare stereo pairs, full scenes, observed player changes, holds over 100 or 200 ms and GPU samples separately. Watch the near edges of buildings, foliage, sky, water and the outline of the player. A camera may reveal a new view while the game still holds the same animation. The tests above cannot verify the frequency or cause of a live movement stall.
