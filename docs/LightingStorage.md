# Lighting texture lifetime

Two independent changes were measured with the [versioned texture transport](ResidentUpdates.md) held constant. Neither uses an earlier frame’s color in lieu of a new lighting result.

## One less copy

Game material shaders supply already-encoded display values. An sRGB render target would encode them again. The headset path already uses a plain UNORM render target alias of a typeless resource for this reason. The same trick works for the neutral camera and both storage banks that swap with it. Its normal read and write views retain their original sRGB formats. Typed allocation and the original scratch-and-copy path remain available when the alias cannot be created.

`InstanceTests --reference-hardware` runs the actual reference draw and checks every RGBA and depth value with typed, typeless and forced-copy targets, covering both RGBA and BGRA channel orders. The WARP instance test covers a nonsquare target. The hardware fixture has one draw, so the savings isolate the copy.

| Side in pixels | Copy path (GPU ms) | Direct view (GPU ms) | Logical bytes saved per reference |
| --- | ---: | ---: | ---: |
| 1,821 | 0.063 | 0.016 | 13,264,164 |
| 3,036 | 0.137 | 0.025 | 36,869,184 |

The motion host identifies this trial with `witnessplain`. In two 16-second moving segments, 769 reference renders used the direct view, avoiding 10,200,142,116 bytes of logical copies. No remaining reference copy was reported in those segments. Compression, caches and driver implementation can change actual memory traffic.

## Reuse allocations with a separate lifetime for every issued view

The `shade` trial leases matching storage for the newly separated world, surface color and depth, plus an adjusted world if present. Only the immediate world context is eligible. The renderer must completely overwrite every returned surface. A new reference-counted ticket stays with each of the views, including any secondary decoded view. A retained history or another observer can therefore prevent reuse for as long as it needs the data. Changes in device, context or dimensions discard the table. Predication, unsupported formats, an allocation failure or a full pool use the existing path.

Eight world slots and two per auxiliary format share a 192 MiB payload ceiling. Allocations are lazy. Intel, NVIDIA and other Radeon models still need direct testing. The driver may delay releasing resources.

## Live sequence

Six 30-second takes were made in one stationary session at the Wizard’s Tower with simulated head turns at 80 Hz, Fixed Mode and 1,821 square pixels per eye. Trial order was control, pool, direct view, direct view, pool, control. The `shadeclock` control records the same allocation intervals without reuse. Interval 10–26 seconds in all six runs was used to compare the moving region. No timed display step exceeded 1.5 refresh periods across the six takes.

The pool reused 3,158 of 3,239 requests. Four slots were added and 77 requests used the ordinary fallback in those two timed regions. Average CPU time in the allocation sections fell from 0.53 ms per captured scene in controls to 0.17 ms. The per-scene numbers include creating views. The full renderer did not improve by that proportion.

| Control → trial | Matched seconds | Game posts/s | New pairs/s | Fresh scenes/s | Scene age p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Pool | 25/32 | 33.64 → 33.84 | 34.79 → 35.54 | 27.27 → 27.19 | 146.39 → 145.52 ms |
| Direct view | 8/32 | 37.07 → 35.88 | 36.28 → 36.61 | 26.75 → 25.99 | 150.38 → 146.71 ms |

Matching uses the moving-window criteria in [CommandReuse](CommandReuse.md). Especially for the direct view, the small matched sample cannot resolve a frame-rate effect. A second scene and a combined trial are needed before extrapolating. Headset presentation and simultaneous player control remain separate checks.

## Grouping the lighting samples

A neutral reference measurement uses a fixed 8 × 8 grid per lighting cell. The experimental `gain4` shader fetches depth and exclusion data for four neighboring samples together. It accumulates them in their original order, then evaluates the same four lamp observations separately. This shortens the time for which the GPU must keep lamp data in registers. Only the neutral reference qualifies. Off-axis work, unsupported shader creation and the test control use the general shader. Even at a neutral pose, converting rays to coordinates cannot be skipped without risking different destination pixels.

[GainCost](../tests/GainCost.cpp) compares the actual precompiled programs on saved inputs. Run `GainCost --focus --gpu 96 0 7` in a compatible recorded scene, supplying the available pose numbers. Use `--plain` on captures without incident light data. Omit `--focus` to include newly compiled source versions. A separate local build of the harness also included the unmodified shader from before this refactor. No private shaders or capture data need to be published.

Two hardware runs compared ten views each. The figures are medians of the pose medians in microseconds. Each pose used 96 rounds in rotating order. All gain, ambient and surface words matched the reference in both runs. A WARP comparison of both precompiled versions on two 1,821-pixel views also matched. WARP was used for correctness only.

| Recorded inputs | Eye side | Earlier general | Refactored general | Four samples |
| --- | ---: | ---: | ---: | ---: |
| Eight views with incident light, run 1 | 1,821 | 1,013 | 932 | 855 |
| Same, run 2 | 1,821 | 974 | 880 | 824 |
| Two views without incident light, run 1 | 3,036 | 2,845 | 2,754 | 2,136 |
| Same, run 2 | 3,036 | 2,626 | 2,479 | 2,043 |

## Repeated source rows at larger eye sizes

An 8 by 8 neutral lighting cell makes 64 observations in the coordinates
of GW2's source image. For a 3,036-square receiver and 2,560 by 1,440
desktop source the step down that image is only 0.474 pixels. Consecutive
rows often refer to the same source pixels. Inside one cell only, keep
the success bit, linear color and corrected raw material for each of the
eight columns until the integer row changes. Revisit the observations in
order and make the four distinct lamp checks as before. This adds no
texture, frame history or cross-eye dependency.

The candidate uses the new shader with a neutral receiver height at least
15/8 of the game's source height. At 1,440 lines that means 2,700 pixels
or higher. The measured crossover varied by scene. Keep smaller sizes on
the general path. The off-axis eye fallback has no eligible source height.
If shader creation fails the ordinary measurement is still available.

| Saved inputs, 48 timing rounds | Ordinary median µs | Row reuse median µs |
|---|---:|---:|
| 1,821 square, eight views with incident lighting | 946 | 882 |
| 3,036 square, two views without incident lighting | 2,196 | 1,504 |

These are medians of individual view medians, for the measurement pass
alone on an RX 7900 XT. All 8,456,064 output words of the row shader
matched the general shader, including ambient and surface outputs.
A separate 40-round synthetic test enlarged eight incident-lit receivers
to 3,036 square. The earlier prototype gave 2,156 vs 1,580 µs. That test
kept the original camera, source lighting and source resolution. It did
not capture new high-resolution geometry.

For a dimension check, add `--receiver 2700` to GainCost. This resamples
only the saved receiving material, depth and directions together in memory.
Use one round for correctness, more for timings. The harness checks the
shader selected by the real renderer, then compares all three lighting
attachments. A 28-size hardware sweep on two incident-lit views covered
911–3,840 pixels, including 2,699, 2,700 and 2,701. WARP covered four
sizes on both views. Every one of the 46,766,088 hardware and 10,196,928
WARP half-float words matched. WARP timings are not used.

`ctest -R NeutralRowsSoftware` repeats the row boundary checks without
any recordings. It uses generated textures and the software renderer to
cover the switch at 269, 270 and 271 rows for a 144-row source, plus
a larger nonintegral ratio. It checks the selected shader and all three
outputs at each size.

Two rejected variants show why the shader stops at this point. Storing
the dot products and logarithms changed ambient values after rounding.
Checking the previous column as well as the previous row increased
register use from 51 to 56 and slowed all six measured 3,036-square
views in the comparison. Neither variant is in the player.

## Reducing unnecessary layout checks

The `layout` trial checks the first one or two letters of a vertex attribute before trying the five skinning prefixes. It still verifies possible matches with the original comparison routine, including non-ASCII prefixes. It has no cache or lifetime requirements. [LayoutClassificationTests](../tests/LayoutClassificationTests.cpp) exercises mixed case, short strings, mutating layouts and every one-byte mutation of seven prefixes. Four scans of 512 synthetic layouts averaged 215 µs before and 28 µs with the guard on one run.

## Combined live comparison

Six 30-second Fixed Mode simulated headset runs in the Wizard’s Tower used 1,821 × 1,821 per eye at 80 Hz. The tests used the ordinary texture transport. Runs 1 and 6 measured the control with allocation timing enabled. Runs 2 and 5 added `gain4`, `layout`, `witnessplain` and `shade`. Runs 3 and 4 added the [constant traffic probe](ConstantTraffic.md) and are excluded from this comparison.

During seconds 10–26, 19 of 32 trial seconds met the matching criteria in [CommandReuse](CommandReuse.md). Fresh stereo pairs rose from 38.78 to 39.39 per second and distinct scenes from 24.29 to 24.39. Game posts changed from 32.11 to 33.06 per second. The mean of one-second 95th-percentile scene ages increased from 133.28 to 138.21 ms. These differences do not establish a general speedup. Keep measuring full-scene throughput and tail latency independently of the isolated benchmark.
