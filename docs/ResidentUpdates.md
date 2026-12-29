# Sending changes to a persistent renderer

The first experiment deals with repeated material transfers. An unchanged texture and an unchanged object are different things. Every scene still determines draw order, visibility, transforms, animation and camera. Pixel and vertex shaders still run separately for each eye. See [earlier results](ResidentWorld.md) for geometry, the first comparison on the receiving GPU and scheduling.

## What can be trusted

1. The timing host can observe writes on the game's immediate Direct3D context. It requires the entire supported set of callbacks at startup. [TextureWrites](../tests/TextureWrites.cpp) takes a reference to the COM identity and allocates a lifetime number. It records the session, lifetime and last write at the time of binding. A recycled address cannot identify a newer resource as an older one.
2. Only ordinary BC1–BC5 shader-only default textures with one slice, no special flags, no CPU access and one sample qualify. A partial write, copy, map, unmap or discard invalidates the resource. Executing an unknown command list invalidates earlier proofs. A foreign thread on the observed context disables new predictions. The table retains at most 4,096 identities and 384 MiB of estimated texture data. Expiry and pressure lose opportunities to reuse data.
3. The private device returns a bounded list of actual textures it imported. The reply belongs to the physical page and becomes available after ownership returns. [ResidentFeed](../tests/ResidentFeed.h) matches the revision, format, dimensions and selected mip chain. A hit pins the private texture through the transfer. A reordered draw can still use it. Missing or uncertain versions take the ordinary copy path. The atlas keeps its logical layout and quality limits.
4. The receiving device checks ownership. It acknowledges only a valid import. The producer never waits for a speculative cache lookup. The 8- and 16-byte block pages cap the returned lists at 20 and 56 MiB respectively. Held references in scenes that are still in use can extend lifetimes. These limits by themselves are not a bound on total VRAM usage.

## Three different tests

All modes below are confined to the storage-guarded motion test host. The `writes` marker enables the observer. A suffix such as `-01` selects an individual take. Keep the control modes separate, as the verification copies themselves are expensive.

* **Prediction.** Check whether an observed revision agrees with the full block comparison against the previous view. In the initial three-take run, the last recorded counters showed 837,963 correct reuse predictions, no mismatches and 67,933,847,424 confirmed bytes. There were 24 observed changes and 1,715 uncertain but equal comparisons. This only tests the cases where both paths can make a comparison.
* **Receipt.** With `receipt`, render a normal full transfer. [ReceiptCheck](../tests/ReceiptCheck.h) compares each proposed private texture to the actual incoming compressed data on the receiving GPU, down to the smallest mip. This checks the identity of the chosen texture after lookup and reordering. Report issued, completed, wrong, late, failed and pending separately. Only completed comparisons count as evidence. The hardware fixture deliberately changes a small mip without changing the declared revision to check the detector.
* **Delivery.** With `revision`, use acknowledged private textures in place of sending and importing the same data again. Measure lost textures, failed imports, skipped bytes, fresh scenes, new eye pairs and game posts separately. The `uniform` option additionally interns exact pixel constants after readback. Its saved bytes measure CPU copies only.

## First live delivery comparison

Stationary character, moving simulated view, Fixed Mode, 1,821 × 1,821 per eye, 80 Hz simulator. The control and delivery arms were interleaved in one session. The comparison retained 45 of 52 seconds after warmup, matching elapsed second, draw counts within 10%, logical texture volume within 15% and pose coverage within 10 percentage points. Crowd and material changes still limit the precision of the comparison.

| Metric | Full transfers | Revision references |
| --- | ---: | ---: |
| Game posts/s | 33.98 | 34.07 |
| Fresh scenes/s | 24.46 | 25.53 |
| New stereo pairs/s | 35.40 | 35.96 |
| Scene age, mean of window medians (ms) | 111.74 | 104.69 |
| Scene age, mean of window p95s (ms) | 151.35 | 143.02 |
| Pair age, mean of window p95s (ms) | 58.34 | 57.12 |
| Import (ms) | 4.17 | 3.04 |
| Queue (ms) | 9.23 | 7.61 |
| Build (ms) | 9.83 | 8.92 |

The two delivery takes avoided 89.6% and 89.7% of eligible compressed bytes. A further pair with alternative scheduling reached 91.6% and 91.9%, with no corresponding tail-latency benefit. The data reduction is substantial. End-to-end gains are modest. The experiment does not justify making the observer part of the player build yet.

## Independent receipt check and small constants

At the same spot, one verification take ran first and another last. Across the session the last recorded counters showed 692,729 issued comparisons. Of these, **690,383 completed, 0 mismatched, 0 were replaced while late and 0 failed**. This accounts for 60,984,314,280 checked bytes, counting repeated data. The other 2,346 were outstanding or unaccounted for at the observation boundaries. This check establishes the bytes of the proposed textures in those samples. It cannot establish that all possible game writes are observed, that all rendered pixels are identical or that every zone transition is safe.

Two interleaved pairs compared delivery alone against delivery with the pixel-constant cache. Of 52 seconds, 46 matched the earlier thresholds. The cache found 611–666 identical bindings out of 707–763 per scene, avoiding only 76–83 KiB of CPU copies. Game posts/s fell from 35.61 to 34.77. New scenes/s rose from 24.97 to 27.66, but new pairs/s fell from 38.28 to 36.59 and pair age p95 rose from 51.88 to 55.26 ms. Scene complexity still varied. Leave the cache disabled.

[UpdateTiming](../tools/UpdateTiming.py) differences cumulative counters over the selected interval. It uses the number of scans, builds, eye passes or new pairs relevant to each quantity. In this trial the successful draw collection spans alone used about 5 ms per scan. Issuing native draws used about 1.4–1.6 ms of CPU time per new pair. Several clocks overlap and some are nested. Adding the columns does not give frame time.

### Check motion separately

Quiet scenery settings deliberately space updates when the camera settles. The adjacent capture path can also turn off during a take. To keep that change from creating a false win, repeat the comparison with `--start 10 --end 26 --adjacent-points 5 --pose-points 10 --tile-tolerance 0.15`. The start and end select the moving portion of this particular pan. Each retained second has similar coverage of adjacent capture in both arms.

| Comparison, control → trial | Seconds retained | Posts/s | Fresh scenes/s | Pairs/s | Scene age p95 (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Full → revision | 27/32 | 33.27 → 32.88 | 27.26 → 28.22 | 34.87 → 35.88 | 153.92 → 141.43 |
| Revision → revision + constant cache | 20/32 | 34.47 → 33.68 | 30.50 → 30.54 | 36.53 → 35.92 | 119.17 → 120.28 |

The apparent gain from the constant cache almost vanishes under this control. These two comparisons ran in different sessions. Compare within each row only.
