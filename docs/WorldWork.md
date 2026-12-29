# Where the game thread spends time

The display, fresh stereo pairs and newly presented scenes advance independently. Measure each rate, including losses in transit. An older scene drawn from a new viewpoint still matters when the player turns.

All numbers below come from the guarded motion host, Fixed Mode, a stationary character in The Wizard's Tower, a simulated 80 Hz headset at 60% with a camera sweep, and seconds 10 through 26 of each 30 s take. The source game kept its desktop settings. The private capture settings from [scene intake](SceneIntake.md) stayed enabled unless noted. Scene occupancy varies even at a fixed spot. These are diagnostic experiments, and comparisons below are unpaired unless specified.

## Remove one cost at a time

Use `tools/WorldCost.py` on the individual timing files. The final eye images stay at 1821 square. The reduced case changes only the world worker. The clear-only control substitutes empty eye buffers after warmup while keeping acquisition, collection, scene transport, display and most other work active. It is deliberately unusable for play.

| Run | World | Game posts/s | New scenes/s | Pairs/s | Interior risk samples |
|---|---|---:|---:|---:|---:|
| 1 | 1821 | 30.46 | 27.58 | 37.03 | 0 |
| 2 | 1288 | 31.55 | 28.73 | 41.50 | 0 |
| 3 | 1821, wait for new scene | 37.28 | 21.45 | 21.70 | 22 |
| 4 | 1288, wait for new scene | 33.96 | 30.40 | 30.46 | 6 |
| 5 | 1400 empty eyes | 34.68 | 33.80 | 43.69 | 0 |
| 6 | 1821 | 32.65 | 29.59 | 35.22 | 0 |

The display missed one scene ID in run 2 and two in run 5. The interior metric estimates whether sample rays need pixels outside the previous render. It does not count visible holes in a physical headset. Smaller eye buffers mainly increased viewpoint updates. Even eliminating the world draw did not recover a high game frame rate.

The first wait experiment had a feedback fault. Throttled redraws brought the pair rate below the threshold for taking adjacent game frames. That denied new input and kept the rate low. Decoupling that check in the second experiment restored 29.34 new scenes/s, still with just 29.71 pairs/s and 21 risky refreshes. The flanking controls had 36.09 and 36.78 pairs/s and one and zero risky refreshes. Reject waiting for new input by default. The quiet-motion variant waited only during still periods and did not defer a start during the active sweep.

## Clock the producer separately

`tools/PostTiming.py --details <directory>` reports exclusive wall time inside each phase. Outer scopes remove all nested work. The command wrapper clock runs on sampled posts only, so compare it only to the other components on those same samples. Never add it again to the inclusive per-command clocks. The residual includes game work, other plug-ins, scheduling and device waits. Timings cannot by themselves tell CPU execution from GPU blocking.

The first control contained 503 complete posts, 64 with command clocks. Across sampled posts, 31.62 ms split into 7.41 ms scoped, 7.46 ms additional command handling and 16.75 ms other work. Across all 503 posts the HUD label step consumed 2.03 ms. Collecting and starting a completed scene took 2.11 ms, including 0.72 ms mapping inputs and 0.70 ms on animation. The late control measured 2.01 and 2.26 ms respectively. Do not attribute the whole 31.62 ms to either the eye shader or the game.

## A cache hit is not enough

Verifying already-held light and atlas resources against the full material path gave 467,199 matched slot 14 lookups and zero mismatches, with no slot 13 or atlas hits. An interleaved comparison on the next take used 145,571 ordinary draws averaging 3,668 ns and 144,877 trial draws averaging 3,710 ns. Do not promote this shortcut. The verifier and timing modes are distinct. See also [carrying lighting within one eye](LightingContinuation.md).
