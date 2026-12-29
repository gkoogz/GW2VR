# Recovering from a display stall

The world worker makes stereo pairs. The headset can show a more recent head pose on each display refresh, even if it uses the last completed pair again. A busy GPU must leave enough time for that display work.

## What went wrong

The headset counts gaps in predicted display time over two seconds. More than 3% lost steps increases the separation between pair starts by one refresh, up to two extra refreshes. At 80 Hz that changes the minimum spacing from 23.5 to 36 to 48.5 ms. The measured GPU budget can ask for a longer wait. A submitted pair, a new GW2 scene and a headset refresh are different events.

A live run experienced long stalls in the simulated display wait. Once the wait cleared, the game supplied 44–57 posts a second for eight seconds while the worker stayed near 20 pairs/s. With the previous requirement of five quiet windows *per step*, one further disturbance was enough for the worker to finish the entire trial at the slowest setting. We excluded that recording from the normal speed comparison.

## Recovery

[HeadPace](../src/HeadPace.h) keeps the overload threshold and the two levels of protection. After one full window with fewer than 0.5% missed steps, try recovering one step. If the extra work triggers overload again within two windows, require 2, 4 and finally 5 consecutive quiet windows. A marginal window breaks a quiet streak. Five healthy windows at normal pacing restore the short recovery time. A clock jump or pause starts a new measurement without treating the gap as missed refreshes. The GPU time budget, scene detail, stereo projection and texture resolution are unchanged.

## Results in GW2

The same stationary character in the Wizard's Tower, simulated pan at 80 Hz, 1821 × 1821 per eye. The fake OpenXR wait paused 100 ms at 4.65 and 6.65 seconds. It did no extra GPU work. The order was original, new, new, original, with the same experimental resident texture path in all four. Figures below use the fixed 12.5–17.8 second interval after the first recovery. Recovery time starts at the return of the second delayed wait. Both controls and both trials had zero further display submission gaps longer than 1.5 refresh periods from second 7 to 30.

| Order | Policy | Full recovery (s) | Game posts/s | Fresh stereo pairs/s | New scenes/s | Scene age p95 (ms) |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 1 | Original | 21.36 | 42.74 | 20.43 | 20.43 | 184 |
| 2 | New | 5.31 | 37.64 | 38.02 | 29.88 | 117 |
| 3 | New | 5.29 | 38.20 | 38.39 | 30.26 | 118 |
| 4 | Original | 21.37 | 44.26 | 20.24 | 20.24 | 190 |

Across seconds 4–30 including both disturbances, pairs/s averaged 26.0 with original recovery and 35.6 with the new logic. Game posts/s averaged 40.4 and 39.3. The extra eye work competes with the game. This is a recovery result for induced stalls. It says nothing about a higher steady-state ceiling, a physical headset, or an overheating card.

## Reproduction

* Run `HeadPaceTests` for deterministic tests at 60, 72, 80, 90, 120 and 144 Hz. `HeadPaceTests --replay 80 pace-01.tsv ...` replays timing decisions only. The recorded comparison column uses the original monitor's two-second reporting cadence. Of 63 earlier 80 Hz recordings, 62 stayed at normal pacing under both decisions. The interrupted take recovered to normal at 18.06 s, entered protection again at 22.08 s and recovered a second time at 28.09 s in replay.
* For the [guarded motion host](RecordingStorage.md) only, add `stall-NN` to a worker pan take. Add `slow-NN` alongside it to exercise the previous policy. Both switches are absent from player builds. Use `python tools/RecoveryTiming.py pace-02.tsv pace-03.tsv pace-04.tsv pace-05.tsv` on the completed logs. The script rejects missing stalls, incomplete recovery and extra pacing transitions.
* Keep the camera moving in the next headset test and check a sustained load as well as transient load. Test with a separate busy program only when appropriate. Extra missed deadlines or oscillation under sustained pressure are rejection criteria.
