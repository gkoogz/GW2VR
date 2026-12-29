# Keeping a world on the GPU

These experiments use the storage-guarded motion host. They have no settings in the player menu. The reference is the event-enabled 0.9.51.26 candidate on the performance branch. See [the earlier tests](Performance5126.md) and [the initial feasibility study](PerformanceCeiling.md).

## What survives a frame

* The current game frame owns visibility, draw order, material choices, transforms, skinning, effects and the camera. An absent object cannot draw just because its data is in a buffer. Existing scenery retention is unchanged.
* The producer sends ordered references to textures and geometry. A resource can outlive a particular draw. The renderer uses its private copy while it is still referenced. A new version can coexist with the old one until the older pair finishes.
* Each eye still projects, shades, depth-tests and composites independently. Comparing compressed blocks before sampling preserves the exact bytes, including mip tails. No color samples are shared across eyes.
* A world update, a new eye pair using that world, and a headset submission using the latest pose are different clocks. Repeating a pair cannot improve how often the character moves. A faster copy does not imply faster delivery.

## What authorizes reuse

1. The producer records the source subresource, format, size, current packed position and all mip positions. The previous source address is only a lookup hint. It can be reused by the game or modified. In the first series three matching candidates actually had different data.
2. On the GPU, one workgroup checks every block in a current and previous mip rectangle. An exact result requires the current submission stamp on every matching mip. A missed read, unknown source, wrong owner, invalid layout or failed comparison gets a new version and the ordinary copy. A version is assigned per tile, so a change to even the last mip refreshes the whole tile.
3. The headset renderer only skips its copy if it still owns the corresponding private texture. A lost or filtered publication cannot resurrect a missing or changed resource. It acquires and releases the original shared ticket even for a complete hit. The reader keeps at most one prior version set per lane.
4. In the alternating variant, the producer reacquires its previous shared texture under the keyed mutex. It compares the new page to the previous one in place. Each physical page retains its own immutable copy evidence. Logical packing, mip budgets, and detail forecasts stay with the lane.
5. Immutable producer skips require a retained immutable source object and all positions on the same physical page, including every mip. Producer evidence is bounded at 512 entries and 16 MiB of source mip data per generation per page. Any changed packing or intervening overwrite requires a copy. Mutable resources are outside this shortcut.

The alternate atlas costs up to 76 MiB per active lane instead of the comparator's private full-page snapshot. Allocation and driver overhead are additional. The single-generation reader can hold private tiles beyond normal free-list eligibility. No frame dump is needed for timings.

## Reproduction

Use the guarded recorder with its storage preflight. Each take uses a new run claim. The same worker, pan pattern, 80 Hz display, Fixed Mode and 60% resolution apply to every trial below. Analyze seconds 4–30. Use `python -B tools/ResidenceTiming.py <take-folder>` for transfer counts, `python -B tools/SceneTiming.py <pace-file>` for scene/pose timing, and the local log for source-only periods after shutdown of stereo. File suffix NN selects a numbered take. Never leave these test builds installed for play.

| Marker | Test |
| --- | --- |
| delta-NN | Check changed BC tiles, omit redundant copies on the reader |
| pair-NN with delta-NN | Alternate shared pages instead of copying a snapshot |
| keep-NN | Test immutable producer reuse and scope predicates around private copies |
| resident-NN | Pack verified index buffers independently of per-draw uniforms |
| ready-NN | Let an already built scene start sooner with a recent measured GPU cost |
| prebuild-NN | Prepare one exact vertex buffer on the private device during the import queue |
| clock-NN | Measure 60 Hz capture eligibility with a high-resolution monotonic clock |
| intake-NN | Start import before submission when a packet is already available |
| supply-NN | Try adjacent captures at 28 source frames/s and sustain to 24, keeping display, stall and resource checks |

A raw byte count is divided by first displays of distinct scenes in the same interval. Asynchronous counters can include work that never reached the display. The adjacent percentage measures sampling opportunities, including the warm-up of the opportunity check. It matters because a slower game can itself cause a second drop in update rate.

## First two series in the Wizard's Tower

The original delta experiment skipped only 1.15 MiB per displayed scene in isolation. Empty capture candidates called cancel even with no texture page being written. Losing the previous comparison on these empty attempts defeats reuse. The revised path retains proof for an untouched page, invalidates an interrupted write, and fully resets on release. It also treats predication per tile. Both changes went into the next series together.

| Second series | Game/s | Fresh scenes/s | New pairs/s | p95 age ms | Import ms | Of which BC and fields ms | Avoided MiB/scene |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Opening control | 40.17 | 26.47 | 33.09 | 146 | 3.74 | 2.00 | 0 |
| Snapshot | 36.33 | 25.74 | 34.59 | 153 | 2.83 | 1.05 | 40.34 |
| Alternate pages | 35.86 | 26.24 | 35.06 | 148 | 2.83 | 1.13 | 39.01 |
| Closing control | 37.52 | 27.13 | 36.67 | 143 | 3.96 | 2.14 | 0 |

The snapshot trial confirmed 323,745 equal tiles and actually reused 319,255. The rest still needed a usable private copy or did not make it to import. No late comparison reads or failed tiles were reported in either delta trial. Exclude the last seconds of the alternate-page sample and the next two takes from speed comparisons because a shader compilation overlapped. Alternate pages reduced median GPU comparison cost from 0.462 to 0.292 ms in a separate synthetic trial. That timing isolates the comparison only.

With the stereo worker stopped, the same foreground game reported 50.2, 50.8, 52.0, 52.8 and 54.4 world callbacks/s over five consecutive five-second windows. This is a stationary supply check with the add-on loaded. It gives no guarantee of that rate during pans. Doubling 26.5 scenes/s through genuine game updates here requires nearly every one of those posts, even before budgeting a single eye draw.

## Handoff and scheduling

The two captures can be occupied at the same time. Each is tied to its shared resources until the renderer has copied them. To sustain 53 world updates/s with two slots, a slot has 37.74 ms on average. Use the elapsed intervals on each packet from first draw through upload. The fence already includes pickup. Adoption includes upload and scene construction. Adding the nested times again would overstate the delay.

Of 3,300 complete samples from the first five control takes, 1,809 were over 37.74 ms. Subtracting the entire upload span would bring 513 within budget. Subtracting all time spent in the import queue would bring 1,244 within budget. These are separate optimistic estimates on the same samples. The counts overlap. Every long sample matters because a slot might be unavailable for a whole further game post. The original control mean occupancy ranged from 39.8 to 42.2 ms by series.

The third series tested changes separately. Running early buffer allocation in parallel covered 532 of 679 requests, reducing synchronous creation from 114 to 42 microseconds per request. That does not justify maintaining another thread and up to 64 MiB of unused buffer space in the player. The immutable texture test counted zero eligible tiles. Treat a mutable input as mutable even when its contents rarely change.

## Same-scene comparison

Four launches produced 24 stationary takes. All 63,114 display submissions retired. This includes warm-up, simulated timing and repeated poses. It says nothing about physical headset presentation. Each launch has a six-take limit.

| Series | 01 | 02 | 03 | 04 | 05 | 06 |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | Control | Initial delta | Indices | Both | Both and ready | Control |
| 2 | Control | Snapshot | Alternate | Exclude | Exclude | Control |
| 3 | Control | Supply | Clock | Intake | Prebuild | Keep |
| 4 | Control | Schedule | Schedule and alternate with keep | Supply and clock | Schedule | Control |

Schedule means supply, clock and intake together. All six of the final takes had zero reported texture failures. The raw fourth series at 80 Hz and 1821 × 1821 per eye was as follows.

| Take | Game/s | Fresh/s | New pairs/s | p95 scene age ms | Draws | Queue ms | Upload ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 01 | 33.98 | 23.36 | 34.48 | 172 | 999 | 8.80 | 3.90 |
| 02 | 33.02 | 26.13 | 32.28 | 157 | 943 | 8.71 | 4.49 |
| 03 | 33.05 | 27.44 | 34.02 | 145 | 868 | 5.74 | 2.94 |
| 04 | 33.48 | 25.70 | 35.71 | 157 | 898 | 9.54 | 3.67 |
| 05 | 33.94 | 27.32 | 33.94 | 147 | 883 | 8.00 | 4.18 |
| 06 | 35.98 | 25.63 | 38.63 | 151 | 801 | 8.41 | 3.59 |

For the joint test in series 4 take 03, use `tools/CompareSceneTiming.py --tile-tolerance 0.15 --pair` with the candidate file followed by the seven control files in the table. For each second, average controls at that same second with draw counts within 10% and logical texture volume within 15% of the candidate. Volumes include unchanged textures. The default draw-only test covers 26 seconds. The stricter comparison covers 20. The live crowd, material mix and resource churn can still differ, and one-second p95 values below are averaged, not pooled.

| Mean of matched seconds | Controls | Joint test |
| --- | ---: | ---: |
| Draws | 839.3 | 838.3 |
| Logical MiB | 43.8 | 42.7 |
| Game/s | 35.5 | 33.3 |
| Fresh scenes/s | 24.7 | 27.8 |
| New pairs/s | 37.1 | 34.0 |
| p95 scene age, ms | 146.4 | 136.4 |
| Median scene age, ms | 103.4 | 105.8 |
| Median pair age, ms | 38.1 | 43.2 |
| p95 pair age, ms | 54.5 | 60.6 |
| Queue, ms | 7.5 | 5.5 |
| Upload, ms | 3.6 | 2.9 |

Over the full settled interval the joint trial reused 372,013 private tiles, skipping an estimated 1,090 copies and 40.11 MiB per fresh scene. No readback was late. The counter that identifies nearby animated characters had only 31.84% coverage in this take, so no player animation gain can be inferred.

**Decision.** Keep the new options in test builds. Freshness improved in this example at a cost to stereo redraws and game throughput. No test established double performance or live visual equivalence. The changes keep the ordinary draw path and both eye projections, but label and particle behavior under motion still need verification.

**Verification.** Both the player DLL and the timing host compiled. All 29 targeted CTest checks and 19 timing analysis tests passed. The checks included hardware and software replay, compressed texture differences, shared texture and mesh transport, scene changes and stereo handoff. These checks do not cover every game material or a physical headset.

**Next architecture.** The running renderer already acknowledges the current capture at builder launch, after its shared copies. While that builder is pending, the next import waits. Test a single additional set of private textures, mesh ranges and light inputs for the following scene. Only acknowledge a lane after its last successful keyed copy. Retain private resources until the last draw retires and keep the animation journal in order across rejected packets. Before adopting this change, compare both eyes on repeated private captures including animated materials, new occluders, fast turns and map changes. Measure both fresh-scene and pair delivery, especially p95 gaps. Revert if one improves at the expense of the other.
