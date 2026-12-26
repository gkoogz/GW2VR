# Findings (finder)

Ranked by what a player would notice. Pictures: scratch\sceptic. Tools there: comb.py (changes that should not be), hop.py (does the whole scene shift), there.py (do things come and go), rim.py, eyehop.py. "Pair" = picture number in a recording. All with the simulated headset, nearly all at the Amnoon gateway: how often it happens elsewhere is unknown until the tour.

## 1. The whole scene stands in the wrong place for a moment (NEW)
- **Player:** during a turn everything jumps up to a metre and a few degrees, and a tenth of a second later jumps back. The head did not move like that.
- **Seen:** cva-1 pair 34: 0.99 m, 4.3 degrees, back at pair 39 (0.87 m), again at 65 (0.15 m). cva-0 pairs 60, 78, 80 (0.14, 0.09, 0.02 m). fl pair 99: 0.31 m, 0.54 degrees. None in yaw1-0, yaw2-0, steadyb-0, memd1-0. While the same game picture is shown: at most 0.001 m. In cva-1 34 and 39 the fit is poorly conditioned: take the size as rough, the jump itself is plain in the picture.
- **When:** only when a new game picture arrives and the game's camera moved far (0.45 to 6 m), as when a wall pushes it. Not every such move does it.
- **Cause, measured in fl pair 99:** the add-on had measured the error itself from the draws (91 matching objects, 0.307 m, 0.549 degrees; my fit from the depth: 0.309 m, 0.54), refused the correction (refusal 3, conflict 1) and drew with the reported camera. RigidScene.h, apply(): "between two reports" is accepted only up to 0.60 m and 0.03 rad (length2<=.60f*.60f); here the camera had moved 1.54 m. That this limit is the one that refused is my reading, not proven.
- **Sure:** very, that it happens and that a refused correction goes with it in fl. The cva recordings are deleted, so their camera data can no longer be checked.
- **Picture:** F2c-ceiling-gone.jpg (pairs 33 and 34). **Repeat:** job 4-scene-hop.

- **Again, in a new build (007), night:** ksa-0 pair 48: 0.52 m, 3.1 degrees, the game camera had moved 1.70 m; none in ksa-1, ksb-0, ksb-1.

## 2. The new light draws far buildings in shade where the sun shines, with an edge that moves (known area: light, NEW in this form)
- **Player:** by day a dark patch with a hard edge lies on the pyramid and changes its shape with every new game picture.
- **Seen:** fl pairs 12-99, visible brick 121 107 84 against 72 71 69 when hidden. Jumps on buildings 120-300 m away, old light against new, same movement: 0.72 -> 1.59 and 0.90 -> 1.35 (score of comb.py; two rounds, day). The new light is worse here.
- **Cause (fixer 2, likely, replaces my guess about the far shadow map):** light is missing, not shaded. In the one frame with recorded lamps (night) the sum is right up to 200 m; at 200 to 300 m 45% of the places are too dark by about 22/15/12. The game also draws blocks of baked light for distant places, which are not calculated. Not proven for this pyramid by day.
- **Sure:** fairly. Fixer 2 confirms from the light log that "-1" was the new light (by the order of the runs; the files are deleted). fl ran with it on. **Picture:** F1-far-light.jpg, F1b.

## 3. Buildings, a palm and part of a ceiling come and go (parity list row 5, but also in the MIDDLE of the view)
- **Player:** a roof, a tower and a palm 160 to 200 m away blink off and on; part of the gate's ceiling 11 m away is suddenly sky.
- **Seen:** fl roof 3 changes in 100 pairs, tower 1; sk0 roof 3; cva-0 ceiling gone from pair 23. In cva-1 the same mixes with finding 1. Also the gold emblem of the pyramid: sky shows through its place in cva-0 and cva-1 (all closed sky holes there together: up to 2400 pixels).
- **Cause, part 1 (the setting is certain):** the store that keeps still scenery for 12 s is switched off: keepScenery=0 in settings.ini and by default (Settings.h:97). Without it there are 3 wide views (12 s, but only taken after a larger turn or way) and 4 narrow ones of at most 256 draws and 1.6 s (NativeStereo.h:370, 1835, 1905). Log of 25 December, 401 windows with missing still surfaces: 28% of them redrawn (fl 38%, day1 19%). "Missing" includes surfaces behind the viewer, so this is not the share the player sees.
- **Cause, part 2 (confirmed in the game, job 4-keep-scenery, 25 Dec 13:14, night, build 007):** switched on, the store throws most of it away again: 392 surfaces taken in, 295 (75%) dropped as "gone", 60 for space, up to 101 MB, though nothing was destroyed. The picture was the same with it on and off in the second round; the first round differs only by a scene hop in ksa-0. The far roof and palm did not come and go in any of the four, so this place at night does not show the fault itself. StillScenery.h:101-113 takes a surface whose middle lies inside the game's picture and is not drawn for destroyed (retired at 151, 173, 182; every copy blocked at 194). A roof behind the gate is exactly that case. The ceiling piece beyond the upper edge would be kept.
- **Open:** why the 1.6 s views missed roof and palm. Candidates: repeated or instanced shapes are left out (SceneryMotion.h:191, 249), or the 256 draws were used up. The logs do not tell.
- **Proposed change:** let the depth picture decide instead of the frame of the picture. ShaderLink.cpp:246-270 already compares every old triangle with the game's current depth. Add the opposite test there: drop a triangle if at its four test points the game shows something FARTHER (the place is visibly empty). Then the store need not retire what is merely "exposed". Then switch keepScenery on.
- **Risk:** something destroyed out of sight stays up to 12 s until its place is seen; triangles partly behind an edge may leave slivers; more old draws cost time and up to 192 MB; the switch is marked experimental, untested in the tour. StillSceneryTests "Destroyed panel in plain view" must still pass, and needs a sister test with a wall in front.
- **Sure:** very, that they come and go and that the store is off. That the game leaves them out because the gate hides them is inferred from their place in its view, not seen directly. Whether the change cures it: open until job 4-keep-scenery. **Picture:** F2-buildings-pop.jpg, F2b-emblem-hole.jpg.

## 4. A near wall changes between stone, blur and silver gloss (NEW)
- **Player:** the gate wall 5 m to the right is matt stone, then blurred with fine stripes, then shines like wet metal.
- **Seen:** cva-0 pair 15 -> 16; gloss in cva-1 from about pair 31 on. Both with true-light on and light-memory off, so NOT the release state.
- **Cause:** unknown. **Sure:** of the pictures yes, of the conditions no. **Picture:** F5-near-wall.jpg.

## 5. Dashed ghost of the character on the ground (parity list row 13, still there)
- **Player:** thin bright dashes on shaded ground draw the outline of spear, head and shoulders ahead of the character.
- **Seen:** yaw1-0, yaw2-0: bright specks on 2.3% of the pixels within 3 pixels of the border of what he hides, 0.3% elsewhere. Night: 1.1% against 0.3%, steady picture off and on alike.
- **Cause (measured in one dumped game frame, mix.py, 4808 outlines):** the first ground pixel beside a nearer thing already contains some of its colour: median 6%, a quarter of them more than 22%, the second pixel 1%. Its depth is that of the ground, so LitStereo.h:2709 accepts it as ground. The strong ones are the steps of the outline, hence dashes.
- **Proposed change:** in SteadyPicture.hlsli:28 write alpha 0 for a pixel that has a clearly nearer neighbour (nearer than its own depth by 2% plus twice the difference to the neighbour opposite, so that sloping ground does not count), and skip such pixels at LitStereo.h:2709. One pixel is enough by the measurement.
- **Risk:** one more pixel of ground around everything is estimated instead of measured; between leaves and fence bars nothing measured may be left, which could shimmer more. One more look-up per pixel read. With steady-picture off nothing changes.
- **Sure:** very of the place, fairly of the cause (one frame). **Picture:** F4-ghost.jpg.

- **REPAIRED, seen in the game** (build 014, Lion's Arch, night, switch clean-edges, steady filter off, two rounds of 40 pictures; job 3-clean-edges-la): bright specks within 4 pixels of the border of what he hides, above the strip just outside it: 0.9 and 1.3 points without, 0.0 and 0.3 with it. Enlarged: the white dashes of the spear tip are gone, faint remnants stay (F5c-ghost-la.jpg). Leaves in front of a wall: no difference beyond the noise (change per picture right behind leaves 1.45 and 1.65 without, 1.56 and 1.55 with it).
- **Open:** cost on the card not measured. By day and against bright ground not looked at. The light estimate in hidden places still reads the mixed pixels (fixer 2).

## 6. White sparkle on far brick in hidden places (small)
- fl pairs 82-90: 19 -> 94 bright points on 1925 pixels. Cause unknown. Picture: F3-sparkle.jpg.

## Looked at and dismissed
Large jumps in memd2 (boss fight with real effects), mounted player in yaw1-1, the pointer and its line. **Not checked:** differences between the two eyes (recordings hold the left eye only; the tour adds pictures of both).

## 7. Orange dots flicker in the relief of a dark wall (NEW, perhaps the game's own fault)
- **Player:** on a dark carved wall 7 m away rows of small orange dots light up and vanish with a new game picture.
- **Seen:** west mouth of the Amnoon east gate, night, build 007, in all six scanned takes of job 5-shimmer (sh*), steady-picture on and off alike; for example shqa-1 pair 12: 26820 pixels, change 14 of 255.
- **Cause (guess):** stripes of a lamp's shadow map. The wall lies inside the game's own picture, so the original may show the same.
- **To settle:** look at the same wall in the flat game while the camera turns slowly. Only if it is calm there is it ours. **Picture:** F7-dots.jpg.

## 8. The character hops on the seat while he runs (CLOSED without a repair, 25 December)
- **Player:** at a run his body moves unevenly in front of the wearer. With the switches off a picture-to-picture step of body against eye scatters by 13.5 to 17 cm.
- **Cause, partly known:** the game reports his position about 25 times a second (0, 40 or 79 cm per pose at 10 m/s), his body in the draws moves on in every picture, and the reported feet are what is put on the seat.
- **Tried:** feet from the skeleton (build 016, no gain) and from the camera of the draws (build 019). Rule set beforehand: jumps over 10 cm must at least halve in both pairs. They went 11 -> 10 and 12 -> 4. Not met, code taken out.
- **What that says about the cause:** in the log of the game's own poses the second repair did what it was built for (feet against an even run: over 10 cm in 64% before, 2% after, his place known in every pose). In the pictures the scatter stayed (14.6 -> 15.4 and 13.5 -> 14.1 cm). So the uneven reports are not the main reason for what the pictures show, or the body is not carried as rigidly with that camera as assumed, or the measure sees mostly the swing of his shirt. Not settled.
- **For whoever tries again:** the same count WITHOUT any repair was 29 (fba), 28 (fbc), 11 (fda) and 12 (fdb). It scatters by more than a factor of two between flights. Two takes per state cannot show a gain of a half; take more, by turns, and check the measure first (shirt or seat). The test runner in PoseBlendTests now behaves like the game (25 reports a second, uneven pictures, swinging joints); passing there is necessary, not enough.
- **Also seen in the test, not in the game:** a part drawn from the complete scene can stand up to 31 cm beside his body at 10 m/s, for the same reason.
