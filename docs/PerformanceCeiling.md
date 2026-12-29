# Can True VR double or triple its update rate?

## Decision

The [performance candidate](Performance5126.md) keeps reusable geometry and storage, but still captures and builds each scene. The [GPU residency trials](ResidentWorld.md) now test exact texture deltas, index pages, parallel preparation and scene scheduling in a separate motion host. The complete architecture proposed below is absent from the player DLL.

The first proposal included sharing shading between eyes. The independent review found two obstacles. It saves too little by itself, and a surface shared by both eyes usually falls on different sample positions. The follow-up stereo check below tests the second concern. Preserve two projections, depth buffers and independently shaded eyes. Start with exact reuse of work upstream of those pixels.

## Three rates that have to change

On the three event-enabled takes in the Wizard’s Tower, seconds 4–30, the worker averaged 26.50 distinct scenes and 38.57 separately rendered stereo pairs per second. The display kept submitting at approximately 80 or 90 Hz by using recent pairs with newer poses. A smoother head turn and a new character animation are different outcomes.

| Quantity | Observed per second | Twice | Three times |
| --- | ---: | ---: | ---: |
| Distinct scenes first shown | 26.50 | 53.00 | 79.50 |
| Game posts needed at 90% conversion | 34.76 observed at 76% conversion | 58.89 | 88.33 |
| Newly rendered stereo pairs | 38.57 | 77.14 | 115.71 |

* **Supply.** All 2,710 observed source advances and 2,066 scene advances were single steps. Per-second source advances ranged from 27 to 44, median 35, over 78 seconds. Converting every observed source frame would yield 1.31× the current scene rate. Source IDs measure available game posts with True VR running. Removing work might raise that rate. Earlier [Depth tests](SmoothHeadMotion.md#evidence) reached around 50. They were different runs.
* **Latency.** The mean of the per-take medians was 84.67 ms from capture to the first display submission using each new scene. Across all submissions, including repeats, it was 99.67 ms. Optimizing repeated presentation alone leaves most of this time intact. Mean draw collection took 11.32 ms, fence 8.54, decode 6.29, queue 6.76 and receive to adoption 23.19. Upload and build are inside the last interval. Stage windows overlap and must not be added into a predicted frame rate.
* **Scheduling.** With zero extra load shedding, [WorldPace](../src/WorldPace.h) normally leaves at least two refresh periods minus 1.5 ms between starts. [WorldThread](../src/WorldThread.h) can shorten this to 1.25 periods with a ready packet when a measured result arrives. In steady fast runs [the meter](../src/StereoGpuTime.h) samples every fourth pair. Even assuming every early start works, the estimated maximum is 46.44 pairs/s at 80 Hz and 52.59 at 90 Hz. The overdue, startup and recovery paths differ. A new scheduler must protect the display thread, avoid queuing old frames and respond to sustained contention. Simply removing the limiter risks starving the game.

The panel can show at most one new pair per refresh. Tripling 38.57 pairs/s would exceed both test refresh rates. Tripling 26.50 fresh scenes/s is a different target and would approach the entire 80 Hz display budget.

## Why sharing the finished image fails the first check

In event takes 02, 03 and 06, GPU timing windows 2–5 covered 192 measured pairs. The mean GPU span was 19.526 ms, including interleaved work. Solid draws took 2.776 ms and lighting 4.485 ms across both eyes. Even granting **free reuse of half of both stages**, leaving every other interval fixed, the span ratio is only 19.526 / (19.526 − 3.6305) = **1.23×**. The optimistic estimate using the cheapest weighted stage runs is 7.976 / (7.976 − 2.50) = **1.46×**. These are cost models, not measurements of a new renderer. The latter estimate would have to fall to 6.48 ms to deliver 77.14 pairs/s under the existing half-GPU allowance, before considering the other limits.

[StudyEyeSharing.py](../tools/StudyEyeSharing.py) read 36 earlier world-only stereo pairs at 1821 × 1821 per eye. Those images came from separate quality trials and carry no timing evidence. Both directions were tested on a four-pixel grid with the recorded render poses, asymmetric frusta and reversed depth. This compares final world colors before the HUD. It has no access to underlying per-pixel material IDs.

| Stereo test | Result |
| --- | ---: |
| Grid locations | 14,905,800 |
| Positive depth | 13,120,217 |
| Projected inside opposite eye with four taps available | 83.68% of depth hits |
| Within 0.00001 pixels of another sample center | 0 hits |
| Within 0.1 pixels | 2.43% of depth hits |
| Within 0.25 pixels | 15.85% of depth hits |
| Passed depth-neighborhood checks | 8,385,898, or 63.92% of depth hits |
| Largest channel error above 8/255 | 548,427, or 6.54% of those passing |
| Largest channel error above 20/255 | 86,246, or 1.03% of those passing |

The check accepts the source point and its four axial neighbors plus the opposite eye’s four bilinear taps within 2 cm or 1% axial depth, whichever is larger. Separate solid depth, where present, must agree with the visible depth. Filtering is linear-light, followed by rounding to 8-bit sRGB. In the self-eye control all depth hits aligned and all 10,208,572 supported samples had zero channel error. The same-eye check and synthetic tests cover grid math. They cannot prove that the eyes see the same triangle or that an error is noticeable.

This rejects a blanket copy of the first eye as a faithful second eye. It leaves open sharing genuinely view-independent material calculations. A color mismatch can come from texture sampling, occlusion, lighting or another effect. It does not identify the cause. A 64-bit ID surface written and read once per eye alone adds about 106 MB of logical traffic per pair at 1821 square, before any extra samples, material table, compaction or shading. A draw ID is insufficient to prove surface or filter-footprint identity.

Run on ordinary binocular MotionSight pairs only. Keep numbered reference markers beside the recordings so the reader can reject deliberately displaced reference views. Use the existing [storage guard](RecordingStorage.md) for any new capture.

```powershell
python -B tools/StudyEyeSharing.py --stride 4 $files
python -B tools/StudyEyeSharing.py --stride 4 --self $files
python -B -m unittest discover -s tools -p TestEyeSharing.py
```

## Next prototype and rejection tests

1. **Measure the game alone and under partial load.** Alternate normal, capture parked with identical head tracking and HUD, draw-list only, then normal again. Count game posts directly and compare all observed IDs. Keep mode, pan, resolution and scene comparable. If the unburdened game cannot provide 53 posts/s, restoring every post on this route cannot double fresh scenes. Record any generated in-between animation separately.
2. **Record changed data before trusting it.** Build an ordered list of draws and their bindings as the game submits them. Retain immutable geometry, verified shader links and immutable resource versions across posts. Track subresource writes, copies, mip generation, aliasing, updates and deferred command lists. If any mutation is uncertain, refresh the resource. In parallel, compare against the original path. A reused allocation never implies unchanged texture data. The current run still transferred 42–71 MiB per sampled scene by take, including changing materials.
3. **Prepare while the game draws.** Prebuild compatible binding sequences and view-independent transforms as data arrives. At frame close, seal transforms, visibility, poses, effects and light references to the same camera and resource generations. Drop superseded intermediate packets without invalidating data the newest packet references. Retire versions only after their last GPU consumer. Reset on device, zone, resource or mode changes. Enforce bounded residency and track worst memory pressure.
4. **Try one submission with two independent views.** For opaque draws already routed through the geometry shader, test two separately clipped outputs into array slices. Preserve original ordering and per-eye depth. Retain the direct vertex path and separate submissions for incompatible signatures and per-eye shading. Compare total cost including output expansion, transitions and fallback. Do not make alpha, water, particles or newly exposed surfaces depend on the other eye.
5. **Schedule by measured cost.** Test earlier starts only when a newer complete scene is ready and the display has headroom. Keep one pair in flight, GPU budget accounting, and immediate backoff for missed refreshes. Compare delivered intervals, first-display age, p95 age, actor pose advances and worst-case stalls. Reject a speedup purchased by starving the source or lowering resolution.
6. **Check visual equivalence.** Run identical saved inputs through both paths and compare color and depth per eye, including worst errors, thin foliage, transparent layers, ground effects, moving characters, map changes and rapid turns. A low mean error can hide a conspicuous outline. Then compare under motion on an actual headset. Keep every shortcut disabled until correctness and end-to-end throughput are both demonstrated.

## A paired draw and resident vertex trial

[VertexResidenceTests](../tests/VertexResidenceTests.cpp) measures rigid geometry with one draw per object for both eyes. The vertex shader selects an array slice from the instance number. A second variant saves intermediate vertices in a stream-output buffer and applies the view-dependent projection in a later shader. This system must keep both eyes independent through clipping and depth. It also needs a compatible split in the source shader. A screen-space effect, skinning change or unknown output cannot silently reuse old vertices.

The fixture tested a head turn, a transform and tint change, a mesh update and a full discard. Hardware and WARP passed. At 1,821 × 1,821 per eye the dense hardware case checked 12,960,000 vertex words and 6,632,082 color and depth pixels exactly. These are synthetic inputs with a known projection, simple shaders and a favorable workload for merging. No user character or GW2 driver timing is represented here.

One hardware run used 864 draws per eye and 540,000 source vertices. Times are medians of 21 samples in milliseconds.

| Path | CPU | GPU |
| --- | ---: | ---: |
| Original two submissions | 0.110 | 0.176 |
| One paired submission | 0.061 | 0.174 |
| Paired, vertices already resident | 0.031 | 0.175 |
| Same, with copies for single-view lighting inputs | 0.031 | 0.249 |
| Same copies, refresh 5% | 0.035 | 0.355 |
| Same copies, refresh all | 0.096 | 2.077 |

Paired submission saved CPU work in this fixture. Even the best case barely changed GPU time. Copying into the lighting inputs lost the gain. A viable successor needs array-aware downstream stages and timing on real material programs before the added memory or shader work is justified. The live renderer continues to use independent eye draws. See [resident updates](ResidentUpdates.md) for the complementary experiment with real scene traffic.

## Skipping hidden pixels during the final warp

**Test only.** `EyeWarpTests --cover-warp` and `--cover` compare the full
screen against a 64-band cover of two synthetic, asymmetric lens outlines.
The fixture retains the complete source and spread passes. It clears the
output to black and the optional name depth to invalid before drawing the
bands. With ordinary turns, broad translations, glass, a size change and
the depth attachment toggled, all 762,344 software and 21,874,436 hardware
visible samples matched. It checked another 138,476 and 4,140,928 hidden
samples for stale output.

`EyeWarpTests --cover-cost` times the final warp for a pair of 1821-square
eyes, including the clears and bindings. Each run interleaves 32 samples
per arm in ABBA BAAB order. These are the medians of three run medians on
the RX 7900 XT, in milliseconds per displayed pair.

| View | Full | Covered |
|---|---:|---:|
| Stationary | 0.245 | 0.243 |
| Small turn and translation | 0.455 | 0.470 |
| Large turn and translation | 0.856 | 0.814 |

The roughly 16% reduction in pixels does not pay consistently. Keep this
out of the player. A real runtime might have different or absent masks.
Even a successful display test would not justify the same cut in the scene
worker. The warp searches along a depth-dependent line in the older view.
Near surfaces can bring a hidden corner back into view, and even a sky
pixel can supply colour after the ray passes behind a near edge. For a
future display experiment, mask only after resolving the actual submitted
view, retain the full orientation-only retry and check the runtime's late
reprojection at long display intervals.
