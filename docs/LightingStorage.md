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

## Parallel measurement of neutral lighting

The `columns` comparison assigns eight lanes to one 8 × 8 lighting cell.
Each lane samples one column. A repeated source row can reuse the previous
hit in the same column, with the same depth, surface and source inputs.
One lane then accumulates the eight results in their original order.
Preserving the order of the 64 contributions and computing the dot products
during accumulation matter for half-float rounding. The three shared arrays
occupy 10 KiB per 256-thread group. Even empty and partial cells reach both
barriers on every row before leaving the group.

This changes only the neutral measurement. The off-axis 16-sample fallback
and the independent two eye projections are unchanged. No lighting comes
from an earlier scene. If a writable view or shader is unavailable the
existing pixel shader can still draw to the same three attachments.

Run `GainCost --gpu --columns --focus 48 0 7` in a saved series, selecting
available pose numbers and adding `--plain` if it lacks incident lighting.
On one driver, timestamps around an isolated compute dispatch gave fractions
of a microsecond while the following pixel draw slowed down. For this
comparison each variant runs five jobs, copies a texel from each output
and waits on an event query before switching. The reported wall time per
job includes amortized submission and completion. These waits are confined
to the offline harness. Do not compare the absolute numbers to the earlier
timestamp tables.

| RX 7900 XT, 48 rounds | Existing median µs | Parallel median µs | Median paired saving µs |
|---|---:|---:|---:|
| 1,821 square, eight incident-lit views, general pixel shader | 472.1 | 221.2 | 250.1 |
| 3,036 square, two views without incident lighting, row reuse | 552.3 | 276.6 | 275.6 |

These are medians across views for a single stage. All 8,456,064 half-float
words matched each backend's own reference on the Radeon and on WARP.
A further 26 resampled views across 13 sizes from 256 to 4,095 matched
all 22,488,120 words on the Radeon. Tiny 256 and 257 grids were slower.
The original captures and the resampled checks answer different questions.
Resampling tests dispatch bounds and arithmetic at additional sizes.
It cannot show how much time a complete new scene will take.

### Live lighting comparison

Six 30-second Fixed Mode takes in Hunter's Hearth used 1,821-square
eyes, an 80 Hz simulated turn, a native 2,560 × 1,440 game source and
the order ABBAAB. Only B added `columns`. During seconds 10–26, all 48
trial seconds found controls under the usual draw and coverage checks.
The three trial takes recorded 2,305 dispatches on 2,305 requests.

| Scored turn metric | Pixel shader | Parallel |
|---|---:|---:|
| Fresh pairs/s in matched seconds | 48.75 | 49.19 |
| Distinct scenes/s in matched seconds | 47.43 | 47.77 |
| Mean of matched one-second median scene ages, ms | 64.81 | 62.25 |
| Mean of matched one-second 95th percentile scene ages, ms | 86.38 | 86.52 |
| Time between first and last GPU stamps, ms | 10.96 | 9.30 |
| Completion to next start, ms | 3.16 | 4.75 |
| Full cycle, ms | 20.43 | 20.21 |
| Tagged pose advances/s | 44.06 | 45.01 |
| Skipped scene IDs across the three takes | 7 | 13 |

The final five rows use whole turns with equal weight for each take
or totals for skipped IDs. GPU intervals include other work scheduled
between the stamps. The first result supports a lower GPU cost but
little change in throughput. Display checks saw no missed refreshes,
long gaps, interior ray misses, backwards scenes or split actor pairs.
They cannot show whether a skipped scene carried a brief effect.
The regular display and game settings were restored after the run.

The [follow-up pacing comparison](PairOverlap.md#when-the-worker-catches-up-to-the-game)
tests how much of the recovered GPU time can become fresh scenes.

## Player candidate and reversed confirmation

Repeating the test with the order reversed (BAABBA) compared the prior
player lighting and guard with parallel lighting **and** the sustained
guard. Hunter's Hearth, 60%, 80 Hz, 2,560 × 1,440 native source, same turn.
46 of 48 seconds matched across three pairs of takes. All 2,538 eligible
measurements in the test used the new path.

| Matched turn | Prior | Combined |
|---|---:|---:|
| Fresh stereo pairs/s | 50.59 | 53.86 |
| Distinct scenes/s | 49.18 | 52.80 |
| Mean of median scene ages, ms | 62.73 | 55.14 |
| Mean of 95th percentile scene ages, ms | 84.27 | 74.81 |
| Mean of 95th percentile new scene gaps, ms | 30.60 | 28.40 |

Using entire scored turns instead of the matched seconds gave 49.25
and 52.16 distinct scenes/s. Tagged pose advances rose from 45.41 to
46.49/s. The average GPU span fell from 11.09 to 9.50 ms. Across the
three turns, skipped scene IDs rose from 17 to 36. No missed refreshes,
long display gaps, interior ray misses, split actor groups or scene
rewinds were recorded. This is a stationary simulator result in a light
scene. A high player count and physical headset refresh timing can
change both the available headroom and the tradeoff.

The player candidate selects the parallel shader for a neutral receiver
between 1,024 and 4,096 inclusive on **both axes**. It retains the
previous pixel draw outside that range or when shader creation, writable
views or resources are missing. The cost fixture first compares individual
programs, overwrites every field with a sentinel, lets the renderer take
its own path, then compares every half-float word in all three outputs
with the general pixel shader. Ten saved views on the Radeon and on WARP
matched exactly after this final draw.

The resize fixture uses one renderer across 1,024, 1,023, 1,025 and
1,024 pixels per side. It drops the ambient writable view at 1,025 in
one run and retains it in another. Both runs on the Radeon match all
three reference outputs through fallback and re-entry. The software
test also covers the dropped view. The comparison uses a separate
reference draw on each adapter.

## Output binding check for the playtest

The compute pass now unbinds output targets before writing through
unordered access views. That leaves the same output state as the pixel
pass. The fixture calls the compute pass with the pixel targets bound,
checks the handoff and compares all three outputs after rendering. The
extra check runs outside the timing loop. This guards a possible binding
conflict. We did not observe a specific in-game artifact caused by it.

The final code ran on ten saved views with both receiver sizes on a
Radeon and the D3D11 software renderer. Each test compared with the
general pixel shader **on the same adapter**. These are lighting cells,
not complete eye images. The ten views are the same in both rows.

| Receiver | Lighting grid | Half-float words per adapter | Changed |
|---|---:|---:|---:|
| 1,821 square | 228 × 228 | 6,238,080 | 0 |
| 3,036 square | 380 × 380 | 17,328,000 | 0 |

Both adapters together checked 47,132,160 words. This test includes the
last binding change, which came after the in-game timing recordings.
