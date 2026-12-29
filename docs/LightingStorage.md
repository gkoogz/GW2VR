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
