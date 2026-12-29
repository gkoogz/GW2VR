# What changes between two world updates?

The motion host can audit the contents of a scene without saving its pixels, game identifiers or uniform values. Each comparison uses the most recent packet on the same decoder lane. Results below are from live GW2, a stationary character in the Wizard’s Tower, simulated head turns at 80 Hz, Fixed Mode and 1821 × 1821 per eye. Seconds 10 through 26 isolate moving views. The repeated trials include changes in the surrounding crowd.

## Mesh and material commands

[RecipeAudit](../tests/RecipeAudit.h) follows immutable generations of mesh ranges and programs through weak references. A matching draw shape is useful even if bindings or uniforms change. Skipping the entire draw preparation would additionally require the same resource revisions, non-camera constants and projection, with no intervening state change. Use [RecipeTiming](../tools/RecipeTiming.py) with the `recipe` and `revision` markers on the [guarded motion host](RecordingStorage.md). The audit caps its table. Exclude overflows when estimating coverage.

| Quantity | Moving view A | Moving view B |
| --- | ---: | ---: |
| Audited posts | 474 | 504 |
| Resident draws | 245,633 | 216,880 |
| Draws eligible for comparison | 228,204 | 199,504 |
| Matching shape | 72.88% | 71.04% |
| Matching shape and known revisions | 35.72% | 27.52% |
| Same shape and non-projection constants | 0% | 0% |
| Input constants per post | 952.0 KiB | 685.3 KiB |
| Optimistic savings with 16-byte rows | 468.4 KiB | 393.5 KiB |
| Changed ranges per post | 5,598 | 3,141 |
| Instrumentation cost per post | 1.32 ms | 1.07 ms |

The estimate uses the first compatible predecessor and charges four bytes per changed range. Mismatches pay for a complete new block. These counts justify reusing resource identities and testing packed streams. Thousands of tiny Direct3D updates would be expensive. Avoid skipping an entire command based on matching geometry. Distinct layers can use the same geometry and different shader state. The two earlier moving trials also had zero complete non-projection matches, with 63.67–66.15% shape matches.

## Where extra frames could help

[ActorDeltaTiming](../tools/ActorDeltaTiming.py) asks whether an additional interpolation step could change the input for an actor actually submitted to both eyes. Across six pans there were 29.7–32.9 such first-step opportunities per second. More than 12.7 per second included the player. Changed input can be hidden behind another surface, move by less than a pixel or affect a uniform with no visible result. This is a ceiling on opportunities. The tool does not insert frames.

[PairRoomTiming](../tools/PairRoomTiming.py) counts the time between world starts, submission, GPU completion and the next deadline. A trial allowing early starts for camera movement increased the number of pairs while taking time from the game. The control and trial seconds were matched with [CompareSceneTiming](../tools/CompareSceneTiming.py) by elapsed second, draw counts, texture volume, pose coverage and adjacent capture.

| Trial vs control | Matched seconds | Game posts/s | Fresh scenes/s | New stereo pairs/s | Scene age p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Early on head movement | 8/32 | 36.66 → 32.90 | 31.56 → 29.36 | 38.80 → 40.26 | 107.62 → 114.00 ms |
| Early on ready packet | 11/16 | 33.97 → 31.12 | 31.48 → 29.92 | 39.22 → 40.79 | 115.30 → 113.83 ms |

One additional ready-packet run suffered a prolonged pacing drop and was excluded. It motivated a separate [recovery test](DisplayRecovery.md). The small matched sets and variable scenes limit these comparisons. Both early-start changes remain experimental. An improvement must leave time for the game to deliver new motion.

## Other rejected shortcuts

* Grouping D3D queries reduced the number of getters by about 37% but raised measured time per sampled draw from 3.49 to 3.76 µs and 3.58 to 3.75 µs. Reordering a smaller group of queries saved at most about 0.07 ms per post in six more trials. These paths are confined to the instrumented build.
* The resident vertex prototype reduced CPU issue time from 0.11 to 0.031 ms. Its GPU cost was flat on hits (0.176 vs 0.175 ms) and rose to 0.355 ms at 5% refill. Wider deployment needs a much better refill path.
* [Versioned textures](ResidentUpdates.md) showed a more promising byte reduction. Their validation compares the receiving device’s actual texture contents with complete deliveries. Shader uniform reuse gave little improvement when capture coverage was matched.

## Reproduction

```powershell
python -B tools/RecipeTiming.py --start 10 --end 26 $takes
python -B tools/ActorDeltaTiming.py --start 10 --end 26 $actorTakes
python -B tools/PairRoomTiming.py --start 10 --end 26 $scheduleTakes
python -B tools/CompareSceneTiming.py --start 10 --end 26 --tile-tolerance 0.15 --pose-points 10 --adjacent-points 5 --pair $trial $before $after
```

Keep the private TSV files out of the source tree. A comparison requires the relevant counters in both arms. A missing counter is an unobserved value.
