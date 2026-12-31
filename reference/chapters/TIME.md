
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

# TIME-02 | When the player may start the next world pair
> player | scheduler WorldPace interval due first early ready supply share span pressure backoff single flight headThread start gate occupancy | TIME-01 TIME-03 BUS-09 BUS-01 XR-12 EXP-04 USER-13

@a P src/WorldPace.h 14-68
@b P src/WorldThread.h 477-512
@c P src/WorldThread.h 666-723
@d P src/WorldPace.h 75-146
@e P src/WorldPace.h 153-183
@f P src/WorldHandoff.h 22-30,44-82
@g P src/HeadPace.h 20-46,50-75
@h P src/Settings.h 113-117
@i P src/StereoGpuTime.h 19-32
@j E A001

## Where these rules apply

LIMIT.path[h] Everything on this page needs the separate head thread. The stored default of headThread is off. Without it the headset thread draws the eyes itself and no rule below decides when a pair starts. Name this setting with every pacing result.

CODE.gate[a,b] A pair can start only when a request for a new tick is waiting and no pair is in flight. That makes it available. It is then started when the clock has passed due, or earlier when the clock has passed first and the builder holds a complete scene. A pair that finishes on the card does not release the next one by itself.

## The ordinary distance

CODE.interval[a,c] After each pair due is set to its start plus an interval. The interval is the larger of two terms. One is two periods plus one period per pressure level minus 1.5 ms. The other is the smoothed span times the estimated own share divided by one half, capped at 100 ms. At level one half of the foreign part is charged again, at level two all of it.

CODE.share[a] The one half is a compile-time constant, not a setting. It is the largest part of the card the world is meant to hold. The own share starts at one, is averaged with the ratio of cheapest to mean stage times after every sixteen timed pairs and never falls below 0.4.

MATH.levels[a] At level two the doubled span decides as soon as the span exceeds 27.0 ms at 72 Hz, 24.3 at 80, 21.5 at 90, 15.9 at 120 and 13.1 at 144. Below that the floor of 54.1, 48.5, 42.9, 31.8 or 26.3 ms decides. Above a span of 50 ms the cap decides. At level zero the floors are 26.3, 23.5, 20.7, 15.2 and 12.4 ms and the own work decides once it exceeds half of the floor.

MATH.other[a] With another constant s the level-two interval would be the span divided by s. Between floor and cap the world then holds the fraction s of the time. This is the direct lever on occupancy, and EXP-03 shows what occupancy costs the display on the rig.

MEASURE.held[a,j] In the full-size strict controls of A001 pair spans covered 47 to 48% of the window. That is what a constant of one half gives after a small delay from the end of the interval to the actual start.

## Starting early

CODE.early[a,b,c] An early start needs pressure level zero, the game in front and an ordinary geometry request. For the pair whose sample just arrived first is set by the own work with a floor of 1.25 periods. For the three pairs between samples first equals due unless two further gates are open.

CODE.carry[c,e,i] Normally one pair in four is timed. The first gate carries that sample over at most three pairs and 180 ms, counted from the start of the timed pair. A late, lost or changed sample closes it.

CODE.supply[c,d,f] The second gate asks for a game that supplies enough frames and for a calm display. It works only at periods from 10 to 17 ms, so not at 120 or 144 Hz. It judges windows of at least 360 ms, opens with frames for 74% of the refreshes or 58 frames per second and stays open down to 66% or 54. A gap of more than eight source frames or a period change beyond 0.05 ms resets it. The display part needs 32 well-timed refreshes in a row.

## What pressure switches off

CODE.effects[b,c,f,g] Level one or two lengthens the floor, charges foreign work, forbids every early start and returns grouped flushes to one flush per stage. A pause above 500 ms clears the counters and keeps the level. One loss can therefore change four things at once. Record the level with every rate.

CHECK.edges[a,b,c] Feed the rule spans on both sides of each limit above, a finished pair before due, a scene that completes between first and due, a lost sample and a level change in flight. Verify which condition released each start, not only the resulting rate.

# TIME-03 | How the timing rig changes the same scheduler
> rig | strict ordinary clock one-slot fenceclock markers surplus sustained displayrate parity pressure lab service ondemand slotbudget | TIME-02 LAB-01 EXP-01 EXP-03 EXP-04 OXR-06

@a B src/WorldThread.h 478-492
@b B src/WorldThread.h 680-740
@c B tests/MotionAuditRun.h 211-232
@d B tests/FakeXR.cpp 838-857
@e B tools/BenchPlan.py 13-30,72-93
@f L src/WorldThread.h 690-706
@g L src/WorldPace.h 83-117
@h E A001
@i E D089
@j E D090
@k P src/WorldPace.h 83-90

## Same source, other gates

CODE.policy[a,c,k] In the timing build the supply gate is off unless the marker surplus is present, and its policy comes from the markers sustained and displayrate. The player always uses the gate and chooses the policy from the period. An unmarked timing run is therefore not the player.

CODE.parity[e,k] The bench plan adds surplus and sustained to every ordinary take and displayrate for rates above about 81 and up to 100 Hz. This matches the choice of the player for those rates. A hand-made set of markers does not get this check.

CODE.trials[b] The variants slotbudget and ondemand replace due and first or delay the capture after the ordinary values were computed. They exist only in this build. A result under such a marker describes a changed rule and says nothing about the installed one.

## Two display models

CODE.clock[d] The ordinary clock of the simulated runtime waits for the next period and does not look at the card. The strict clock gives an unfinished stereo submission one more slot at each refresh. The comment in the source says that it models no particular compositor or video link.

MEASURE.level[h,i,j] The two clocks lead to different pressure. In D089 no row reached level two and display submissions stayed at 90 per second. In D090 the same player stood at level two in 99.9% of the rows with 83.6 and 84.0 submissions. Rates from the two clocks compare two states of the scheduler, not two speeds of the renderer.

LIMIT.blind[d,h] The ordinary clock can hide late work. In two full-size takes of A001 under that clock 47 and 49% of the draws finished late on the card, with 1.9 and 1.3% missed intervals. A display rate near 90 from such a run is no proof of timely pictures.

## The lab revision

CODE.service[f,g] The L revision can replace the smoothed sample by the mean span of eight consecutive pairs and offers a mode that charges only the estimated own share at every level. D095 measured an earlier state of this idea under its own receipt. Any rule of this kind raises occupancy by design.

CHECK.compare[a,c,d,e] Before comparing a rig take with the player confirm the head thread, the markers of the supply gate, the clock, the period and the pressure level over the scored window. State the level beside each rate. If one of them differs, compare the takes with their own controls only.
