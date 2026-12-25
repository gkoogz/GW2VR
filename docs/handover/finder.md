# Handover: finder (faults, measuring, timing), 25 December, evening

## Where my work is
| Branch / commit | State |
|---|---|
| `feature/world-hop` 5712d9f, 9e39c64 | world hop repaired, flown, holds. `double-report` for the world, `double-report-poses` brought nothing clear and is off |
| `feature/world-hop` f3a40b1 | log line "Rhythm", leap after a long stand. Tested, not flown |
| `feature/world-hop` bbce9d7 | `world-feet`: feet go back with the world's camera. Tested, not flown |
| `feature/draws-along-way` | third rule. NOT BUILT, NOT TESTED |
| `feature/scenery` 103728c | `wake-pointer`, off: wakes the sleeping game camera. Tested on the desk only |
None of these commits had a full test run (about 190 tests). I ran the 6 or 7 programs named in the commit texts.

## Facts
- **Hopping world.** The game reports the position about 25 times a second. One report in a short picture was taken for a leap (allowed: 4 cm + 2 cm per ms), the measured camera was refused and the world stood 17 to 23 cm off. New worlds off by over 5 cm: before 21/49, 11/47, skyscale 21/39; after 0/47, 0/46, 0/40. The faster the PC, the more often it happened.
- **The card always has our next pair waiting.** SteamVR takes pair N+1 within 0.1 ms after the card is done with N; it was recorded about 6 to 11 ms before. Recording earlier brings nothing.
- **One ms less for our pair is about 1.1 ms less per picture,** +1.8 pictures a second at 24.5 ms (95 %: 0.7 to 1.4 ms).
- **Intervals run smoothly from 16 to 32 ms,** no display slots. An even 45 a second needs about 10 ms less, or 3 ms less plus 10 ms of deliberate delay (calculated).
- **Shown against predicted (SteamVR):** the prediction is always 7 refreshes after the go; pictures appear 0 to 3 refreshes later than that.
- **Body hops on the seat while running: open, no repair.** Two attempts taken out (FINDINGS.md no. 8).
- **Sleeping game camera:** after the game was in the background it took none of our presses until the real mouse moved (52 in a row, 8.5 minutes, rig). Not seen in the owner's session, they use the mouse a lot.

## Guesses, not proven
- What fills about 10 ms of card time per picture that are not ours: the game, or our taking the headset image early. The encoder is ruled out. The card line and late-image are made to answer it.
- One picture per world is 8.5 to 11 ms longer and makes about half of the quick scatter (model fitted to Steam's list). Our first pair (3.1 ms) is only a small part of it.
- The larger part may be the game picture that we capture: 8.9 ms against 4.6 on average (rig).

## The captured game picture: what is copied (from the code, no sizes yet)
The extra cost lies between linear depth and the end of the surface pass, where we copy draw by draw (marks of PictureClock).
| Copy | Where | Must be of one moment? (guess) |
|---|---|---|
| constants of each draw | tests/DrawBatch.h 595, 2143; ConstantReadback.h 56; MaterialCapture.h 1022 | yes |
| vertex and index ranges | tests/DrawBatch.h pages.stage(); AnimationCapture.h 319 | moving ones yes |
| new textures, level by level | tests/MaterialCapture.h 342, 513, 853 | no, they do not change |
| opaque colour, depth | tests/DrawBatch.h 1589, 2247; src/MatchedFrame.h | yes |
| comparison shadow depth | tests/MaterialCapture.h 383, 1124 | perhaps a picture later |
| lamps, shadow maps, shadow draws | tests/LightField.h 191, 242; ShadowBridge.h 234 | perhaps a picture or two later |
| interface, Bridge colour and depth | src/HudExtract.cpp 47, 381; src/Bridge.cpp 174, 175 | run in EVERY game picture, a cost of their own |

## Next, in this order
1. Full test run on the merged tree. Then read the owner's next log: lines "Card", "Rhythm", "Image order".
2. Decide by it: held back falls with late-image -> it was the image. Nothing changes -> game or unknown.
3. Captured picture: count copies and MB per world, then try textures and shadow parts in another game picture, one switch each.
4. Rig test for `wake-pointer`: game to the background, back without the mouse, turn the head. Must fail with the switch off.
5. Build and test `draws-along-way`.

## Traps
- `paths.py`, jumps of body against eye: 11 to 29 WITHOUT any change between flights. Two takes per state prove nothing.
- Card line: more than 5 % of the eye pairs not measured -> no shares. Neither share is a bound. Lines of build 018 count missing pairs as the game's time.
- "Head error -1.0" in "Cone steering" means unknown, not one degree.
- Test runners need 25 reports a second, uneven pictures, several random sequences. With one even report per picture a useless repair passed.
- PacingTests wants every live switch on. Name one that is off on purpose there, or it turns red.
- Fix the rule for a flight before it, look at one picture before believing a mask or a column. I misread columns three times today.
- No evaluation, build or test while team\QUIET exists.

## Scripts worth keeping (scratch\sceptic, scratch\motion; not in the repository unless copied)
hop.py place of the whole world from picture to picture | judge.py the same as a verdict per take | world.py offset of every world with its registration | timeline.py, gap.py SteamVR's own frame lists | budget.py, gap2.py loop steps against card time per window | rhythm.py, scatter.py what the scatter consists of | sleep.py, sleep2.py, sleep3.py does the game camera follow the head | glow.py glove glow against the hand
