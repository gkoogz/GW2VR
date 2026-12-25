# Light and sky, GPU: handover, 25 Dec 2026
"Pair" = one picture for both eyes. "World" = one new picture of the game; the owner gets about 3.7 pairs per world.
Desk = tools/LightingCost on four recorded scenes (Lion's Arch, jungle, night gate, dragon), ms for both eyes. Steps are of 255.
The lens and card are the owner's. No other headset was measured.

## Switches (src/LightMemory.h) and what was measured
- half-estimates (on): light of places the game's picture does not show, once per world at half size. Game, standing, night, 45 Hz:
  light 5.85 -> 4.67 ms per pair (standard error 0.15). Turning, leaning, running: no fault found (one place, night).
- lasting-estimates (7f0bd08; off in that commit, the conductor decided on ON for 0.9.51.6): those estimates last for the whole world,
  up to 12 degrees or 1 m. Before, they were made again after 2 degrees or 3 cm, which a running character passes in nearly every pair.
  Desk, 20 cm forward, later pair: 5.08 -> 3.84, 5.68 -> 4.32, 5.16 -> 3.85, 3.44 -> 2.79 ms. Off full light by over 8 steps: 0.15-0.7 % of places.
  Game log, 45 Hz, about 2 pairs per world: light 5.48 -> 4.92 ms (error about 0.08, log windows, not a planned comparison).
  Four running takes by day: no fault found; one take (leb-1) was higher, another character ran through it.
  GUESS: about 0.9 ms per pair at 3.7 pairs per world. NOT TESTED: sideways running, fast turns while running, other lenses.
- whole-samples + fewer-fine-reads (on): game, standing, 5.35 -> 4.75 ms (0.13). Desk 4.98 -> 4.50, no pixel off by more than 8 steps.
- true-light, light-rest, near-light, half-shadow (on): real lamps and sun for hidden places. light-rest did not cure dark far buildings.
- steady-curve, finished-sky (on): sky no longer jumps in the recordings; finished-sky was not yet seen in the game by me.
- light-memory, steady-picture (off): light-memory on is untested with the newer passes. steady-picture was worse in all four comparisons.
- keep-picture, kept-figures: only on work/keep and work/limit, see below.
- Log line "Light estimates" (2db1f1f): pairs that made the estimates for a new world, again within it, or only read them, and degrees turned.

## Where the light's time goes (desk, left eye only, later pair, Lion's Arch / jungle)
Main pass 1.35 / 1.43 ms, second pass 0.13 / 0.23, copy 0.14 / 0.14, gap search 0.11 / 0.13, gap filling 0.12 / 0.13.
First pair of a world in addition: estimates 0.66 / 0.74 per eye, sky bands 0.75-1.2 once. That pair is already the longest one.

## Next idea: ratio picture once per world (nothing built)
Fact (from the code): where one game pixel covers several of ours, each eye pixel makes 16 reads (fineTexture) to put its own fine texture back.
Idea: once per world, store for each game pixel its colour divided by the plain material there, which is already drawn from the game's camera.
Each eye pixel then needs one filtered read times its own plain material. Serves both eyes, all pairs, every headset.
Risks (guesses): outlines, shine and signs (mark them, let them take the long way), sharpness of shadow edges, extra work in the long first pair.
FIRST MEASUREMENT: how much of the 1.35 ms the 16 reads are. work/limit has GW2VR_COST_NOFINE=1; repeat.py prints with / without.
Only build the ratio picture if that share is large. Say what it costs in the first pair and whether it could run one pair later.

## Kept picture (work/keep; newest inside work/limit; do not merge)
Later pairs of a world take their finished light from its first pair. Off: bit-identical to 785a384.
Desk, head still: first pair +0.3 to +0.55 ms, later pair -1.1 to -1.6 ms, measured BEFORE lasting-estimates. Its gain on top of them is unknown.
Tool fault: the "wrong sunlit patches" (1-9 % of places) came from my turned test picture. With exact pictures 0.8-3.4 % over 8 steps,
no longer growing with the turn; old worst places 14.6 -> 2.2 %, 45.5 -> 0.8 %, 30.2 -> 0.2 %.
Dragon scene did not improve (worst place 11.5 -> 11.6 %). I see no wrong patches there; GUESS: fine detail (grass, ornaments) gets softer.
Open: times with exact pictures, flicker between first and later pairs, moving figures (never tested), over 255 labelled draws in a crowd, about 220 MB.

## Limits of the desk tool
- Still scenes, one step from an earlier eye. No moving figures, no several steps in a row, forward movement only.
- Use exact earlier pictures (default in work/limit). GW2VR_COST_ROUGH=1 brings back the old fault: half a pixel off, grid, wrong shadows.
- Times of lasting-estimates were taken with the old pictures; repeat them. The second eye's time held tool copies before 0f9994c.
- Other lenses (GW2VR_COST_LENS): written, NOT BUILT (2986bb5). Lenses wider than the owner's cannot be tested on these scenes.
- In recordings the camera changes one pair before the world number. Sort by camera, not by number.

## Branches: ready/long-estimates 7f0bd08 (holds ready/light and the counter), work/limit 2986bb5 (tool, unfinished), work/keep, work/gpu (dropped)

## Scripts, in D:\GW2VR\Claude\swarm\scratch\motion (not in git, copy them; some hold fixed local folders that must be changed)
- repeat.py: the next run. Share of the 16 reads, times and errors of today / lasting / kept. About 8 min, card alone. "pictures": errors only.
- lenses.py: errors through other lenses, needs the build of work/limit. parts.py: time by pass. limitlab.py, keeplab.py: base of both.
- alone.sh "command": waits for a quiet PC, holds team\QUIET, takes it away. k-build.sh: builds the tool. long-check.sh: build and tests.
- hfjudge.py, hfalign.py, lejudge.py: judge recordings pair by pair (need take.py, detect.py, world.py). rec.py: makes them, pilot only.
- Results of today: gate\repeat-pictures.txt, limit.txt, parts.txt, k-fair.txt, lejudge.txt, hfjudge.txt.
