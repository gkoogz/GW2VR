
# TIME-01 | Seven clocks that can all be called frame rate
> mixed | performance fps sceneHz gameHz left right scene display age frames latency miss rate | NAT-02 BUS-09 OXR-06 LAB-01 USER-11

@a B tools/BenchPlayerScore.py 10-62
@b B tools/BenchScore.py 109-194
@c P src/Session.cpp 1716-1745,2048-2074
@d W xr.frame
@e E D089

## Index the observation before doing arithmetic

CODE.game[b] For the instrumented scorer, the game-side rate comes from job records tagged eye zero whose issue times are inside the measured submission span. Treat it as the measured stream of game jobs. Independent Windows scan-out, simulation tick, client network tick and the number of altered desktop pixels require different observations.

CODE.scene[a,b] A source can be accepted yet never contribute to a displayed world. At a display boundary the scorer counts adjacent changes in the selected scene identifier. A jump from 400 to 404 yields one change. The rig rejects a new scene on a held pair and checks source timing and ordering. The player comparison separately records backward steps.

CODE.pair[a,b] A fresh eye pair can be made from an unchanged scene. Re-rendering for a pose, animation update or other change can therefore raise pairs/s without raising fresh scenes/s. A held pair can still contribute to another output submission with new head-dependent work.

SPEC.display[c,d] Waiting and ending are application calls. The compositor controls the presentation path. Nominal display cadence, software end-call rate, compositor delivery and physical illumination are separate clocks. The last two need an independently observable reference. The measurement harness sees only part of this path.

## A concrete counterexample to a single FPS field

MEASURE.example[a,e] The first 60% take in D089 yielded about 90 application submissions, 46.3 fresh pairs and 32.57 selected scene changes per second in the same 25 s analysis window. Rounding any of these to the headline FPS changes what a performance claim promises.

MATH.span[a,b] Given N eligible samples at monotonic submission points, Δt is the last minus first in milliseconds. Display rate is 1,000(N−1)/Δt. Count the N−1 transitions for the pair and scene rates. Subtracting the first ID from the last silently counts unseen generations when IDs skip.

CHECK.behavior[a,b,c] Use a fixture with held scene, new pair, skipped scene IDs, a repeat, a reversed source and a missing display period. Verify both score paths distinguish them. A user reporting motion of the character requires a separate pose-advance observation. A user reporting tracking comfort also requires head-age and delivered-interval evidence.
