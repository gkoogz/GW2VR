# 0.9.51.6, what goes in (conductor; state 25 Dec 16:55)
| Piece | Commit | Missing before it ships |
|---|---|---|
| half-estimates | aeb4eb5 (in 5cbdca9) | cost DONE 17:07: light 5.85 -> 4.67 ms, -1.18 (error 0.15), one place, night, STANDING. While running most of it is probably lost: the estimates are made anew once the eye moves 3 cm, in 96 to 97 % of later pairs (from recordings). MOTION DONE 17:32: ten takes (fast turn, lean, running at 10 m/s), no jump or flash that is not there without it as well; one place, night. Cost while running not measured. Picture in the game: see the job |
| whole-samples, fewer-fine-reads | 785a384 | cost DONE 17:12, standing: light 5.35 -> 4.75 ms, -0.60 (error 0.13) for both together |
| clean-edges | a71886c (in 5cbdca9) | cost DONE 17:15, standing: light +0.13 ms (error 0.13), not distinguishable from 0, up to 0.4 possible. Ships ON |
| near-light, true-light off really off | in 5cbdca9 | nothing new |
| finished-sky | 02468fd | seen in the game by day (2-sky-kept-day) |
| fade, reminder, menus behind windows | 6c8a9d7 + fixer 1's next commit (30 % left everywhere, text) | commit, one short look; the owner tries the click |
| card line, two new numbers | the finder's commit WITHOUT feet-from-body (179632a stands on top of it, do not merge that one) | cost DONE 17:18: -0.12 ms on the card (error 0.24), headset thread 6.80 / 6.89 ms: none found, up to about 0.5 would not show. The commit itself (plus his second one: safe in stalls, map, loading) |
| late-image: world first, headset image only for the last pass; changes by itself every 60 s (old new new old) | f9967d6, merged | desk 12 of 12; rig 18:08, 12 takes: pictures the same. MISSING: with dynamic resolution (the owner has it ON) the size is held in new blocks, early end of a bad block. In the rig the new order finished 1.5 to 2 ms later by calculation: outcome open. Same picture bit for bit in both states, rig option that holds an image back, falls back to the old order on any error. **Owner 17:09: "Yes, switch by itself. One session compares both orders and logs only timings and the active order."** Only for this one version |
| turn counter | 2db1f1f, merged | linked, LitStereoTests passed; one flight |
| world hop while running fast (double-report) | 9e39c64, merged, starts ON | FLOWN 17:53, build 020, day, 10 m/s: off 21 of 49 and 11 of 47 new worlds over 5 cm (up to 20 cm), on 0 of 47 and 0 of 46 (largest 1.7 cm). Skyscale 12 m/s: off 21 of 39 (up to 27 cm), on 0 of 40. double-report-poses: nothing clear, stays OFF. Body against eye, matched (021): jumps off 17 and 24, on 18 and 21: equal. rms off 11 and 13, on 15 and 15 cm: slightly more in both pairs, may be the missing step back for the world's report; look once more after that commit. Does not stop the release |
| sealed shader store | 9ecba50 | build with GW2VR_FRESH_SHADERS=1 |
Texts for every headset (three messages, SteamVR no longer named alone): in the release tree, committed, not built yet.
Tested only on Steam Frame over SteamVR and in the simulator. NO test on Meta Quest or any other headset; say so in Release51.md.
NOT in it: feet-from-body (flown 16:55: 11 -> 10 and 12 -> 4 jumps, the rule wanted half in both pairs; closed), 8d0d033 and 75fd297 (contain it, or rig only; for the fade take 7fd8c27), step A (parked), kept picture (visible sun/shade fault at turned head), smooth-motion on by default.
Before installing: full test set, the three WorldTransition tests alone and calm, check-shaders.py, rollback copy of 0.9.51.5 (5f8c9e65), settings.ini untouched, Release51.md, README, PLAY-TEST.md with OWNER-TRIES.md.

## World hop, cause corrected (finder, 18:03)
Not two reports at once (79 cm), but ONE report (about 40 cm) in a SHORT game picture: WalkAnchor.h allowed only 4 cm + 2 cm per ms, at most 60. Refused when the game picture is shorter than 9 ms at 5.4 m/s (normal run), 18 ms at 9.9, 23 ms at 12.5; from 16 m/s always. The faster the player's PC, the more often the world hopped: matters most for strong PCs.
Still to merge for the release: his log line "interval by position after a new world" with the leap fix; the step back for the world's report of his feet (parts drawn only by the world could stand about 17 cm behind his body in corrected worlds).
The camera repair for the body stays rejected: its test was not confounded.

## Tell the owner with this version
- The "GPU" number in the performance display jumps by several ms every one to two minutes: that is the comparison, not a fault.
- At least 15 minutes with the world in view. Try the menu behind an external window (OWNER-TRIES.md).
- Not tested on Meta Quest or any other headset.
