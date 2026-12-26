# Handover, fixer 1 (outline, late-image, timing), 25 Dec, evening
Branch feature/outline, head 03a3e22, worktree clean. Everything is in the release tree. MEASURED unless marked GUESS.

## 1. Open: does taking the headset's picture later help? (src/LateImage.h, only for 0.9.51.6)
- Old order: take the picture from the headset software, then record the whole eye. New: record the world into our own picture, flush, take the picture, last pass.
- Proven on the real card with a second device (test HeldImageHardware): Windows holds back everything after a held picture, and our own time stamps then show 0 for the wait.
- NOT known: whether SteamVR holds a picture at all. GUESS, that is the reason for the owner's session.
- Against it, in the rig (45 Hz): same own cost (8.6 / 8.7 ms), but the pair spans the card 4 ms longer, because the game's work gets in between the pieces, and by sum is finished 1.5 to 2 ms later.
- Pictures are the same in both orders (desk: same bytes. Rig: window inside 0, menu and walls at most 4 of 255, also between equal takes).
- In 0.9.51.6 the order changes by itself, 60 s of shown world each: old, new, new, old. The owner agreed to that for ONE session, and to a log of timings and the active order only. New blocks hold the world size; a clearly slower one ends early.
- **NOT FLOWN: team\queue\1-late-image-rehearsal.md.** The automatic change with dynamic resolution has never run in the game. Do that before the owner plays with it.

### Reading the owner's session
`python scratch\outline-evidence\order.py <add-on log>`; 15 minutes or more with the world in view, at least 5 new blocks.
| Outcome | Then |
|---|---|
| Pictures a second clearly higher in the new order | Fix the new order, delete the alternation. Next step: both worlds first, then both pictures (second own picture, 37 MB, draw() in two parts) |
| "held back" falls, "held at the headset image" grows as much | The wait only moved. Try the step above once, else old order |
| No difference | It is not the picture. Fix the old order, delete LateImage |
| "blocks ended early" above 0, or slower | Old order, delete LateImage |
In every case the next version has ONE order. A result holds for SteamVR with this headset only; other headset software may differ.
With dynamic resolution (on by default) and a fixed order the old one is kept, because the resolution goes by the span on the card. Change that measure before fixing the new order.

## 2. Open: what fills 12 to 13 ms of card time per headset picture that are not ours?
Known: 23.8 ms from picture to picture. Our pair at its cheapest 10.3 (older notes say 12.5: the log line added up parts that run only once per world). SteamVR about 1.5. The "Card" line in the owner's log gives the rest:
- "the game" near 450 ms a second or more: it is the game (about 13 ms a picture, against 4.5 in the rig). Then take up sparing again, level 2, and check it for dark shadows first (team\parked\2-spare-picture-last.md).
- game small, "held back" large: the card does not begin although our pair is there. late-image is the first try, then the priority of our queue (now 5 of 7), then how many pictures the game queues ahead.
- "waited for us" large: contradicts SteamVR's lists, look at overlap again.

## 3. Refuted today
- Sparing the flat picture (step A): 4.6 -> 3.7 ms per game picture in the rig, at most 2 to 3 headset pictures. Levels 3 and 4 darken the next full picture (GUESS: the game's brightness adaptation, draws 2741 to 2744; cure written, never flown).
- Overlapping our work (step E): it already overlaps. The next pair is recorded about 10 ms before the card finishes the last one; in 3 % too late. Under 1 picture a second to gain. The driver has no command lists, so deferred contexts do not help.
- The video encoder as a brake: 1 ms more encoding shifts the next pair by -0.12 ms (24,682 pictures; waiting would be +1).
- "More worlds make the character smoother": poses follow the rates of game and headset, not the number of worlds. A world is every third game picture because one lane needs 73.5 ms.
- Work done once per world instead of per pair: already so (source view, light tiles, planes, light match).
- Two of my own claims: the fade lost no light (I had multiplied light instead of display values), and the owner does use dynamic resolution (64 of 229 windows).

## 4. Smaller ideas, not started
- Solid pass: 2 to 2.5 ms a pair, cause disputed in the notes (pixels or geometry). The rig log now has a line "Solid count" (pixels painted over); read it before building. GUESS 0.3 to 0.8 ms by drawing near things first.
- Edge smoothing visits every pixel in two of three passes: GUESS 0.1 to 0.2 ms. Fresher worlds: team\parked\steady-import-and-builder.md, 10 of 138 ms.
- Size: SteamVR's driver reports 2480 x 2480, we deliver the recommended 3036 x 3036. GUESS 4 to 5 pictures a second at 2480, with rougher edges. Owner's choice; they asked for speed WITHOUT lower resolution.
- The display time given by the headset software is not when the picture is shown: 0 to 3 refreshes later, changing. Do not correct by a fixed amount.

## 5. Still waiting
- team\queue\2-outline-remains.md: remains of the target outline, its cost, chests and doors. Outline itself: proven in one place in the game.
- takes oc1b-0 and oc1b-1 (100 MB) are kept for the switch clean-edges; delete when that is judged.
- Greens over the keyboard camera: a fallback is in 627ce58 (reverted in 0ae77ef), never built. First the owner tries SteamVR's Key Threshold.
- Rig switch card-wait (waits for the card like the owner's runtime): compiled, never run.

## 6. Scripts in scratch\outline-evidence (not in git; paths inside need adjusting)
order.py old against new order | same.py, order_mask.py are two takes the same picture | wgp.py what SteamVR waits for, from its frame lists | comp.py SteamVR's own share | encoder.py encoder as a brake | shown.py when a picture is shown | parts.py cost of each stage, whole session | chain.py way of a world | early.py import rule and builder | spare.py, win.py, mean.py sparing test

## 7. Traps
Test programs load the card: before EACH one look for team\QUIET and team\running (I disturbed four flights). WorldTransition tests need a calm PC. A rate limit in the rig hides gains; at 90 Hz and above the simulated headset starves the game.
