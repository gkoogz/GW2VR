# What happened to the gate in Lion’s Arch?

**The game changed what it sent to Direct3D when the game camera turned.** Two large pieces of the rear scene were absent from every forward capture we traced. They reached our hooks from other directions and passed our filters. Combining those directions restored the road and arched gateway in both simulated eyes, including with scene lighting and depth fill switched off.

## The experiment

We used a stationary character at the plaza in the reference screenshots. We turned the game camera and saved the scene from four directions, then returned to within 0.21° of the starting heading. The third-person camera moved about 29.7 m between the front and opposite positions. We transformed the draws into one coordinate system. The headset looked backward from the **same** starting position for both comparisons. The screenshots identify landmarks. The game camera and the headset occupy different places.

The simulator traced indexed and indexed instanced calls on the game's immediate context, both before and after the linear depth marker within the captured intervals. It compared the observed buffers, effective offsets, index count, stride, format, sizes and topology before eligibility checks and after staging. A second grouping ignores buffer identity. All seven windows completed with zero dropped or unbound calls in this trace. The IDs below are local to this run. They cannot be used as persistent object IDs.

| Game camera | Early calls | Color calls | Eligible | Staged | Gate 1828 | Road 1827 |
| --- | ---: | ---: | ---: | ---: | --- | --- |
| Forward 1 | 815 | 1,300 | 1,036 | 857 | Absent | Absent |
| Forward 2 | 911 | 1,405 | 1,126 | 906 | Absent | Absent |
| Forward 3 | 911 | 1,403 | 1,123 | 905 | Absent | Absent |
| 276.94° | 545 | 800 | 647 | 559 | Absent | Absent |
| 182.56° | 306 | 389 | 334 | 306 | Present | Present |
| 98.18° | 837 | 1,092 | 908 | 838 | Present | Present |
| 0.21° after return | 852 | 1,297 | 1,064 | 830 | Absent | Absent |

Each of these two mesh families has the same presence pattern at all four stages. Even their index counts, 33,375 and 4,206, never appeared in the four forward windows. Other meshes are less conclusive. For instance, family 233 was present throughout, but its instancing changed. A shared buffer does not establish that a particular placement was submitted. A different level of detail or a repacked mesh may have a different signature.

## What the simulated eyes saw

Both eyes used 1,120 × 1,000 pixels. The baseline replay used 879 draws and the combined replay used 2,518. The following counts measure native geometry depth before color fill. The regions are rectangles around landmarks and include adjoining scenery. Coordinates start at the upper left, with the end excluded.

| Rear region, both eyes | Forward source only | All four sources |
| --- | ---: | ---: |
| Gate, x 360–760 and y 200–500, any depth | 0 / 240,000 | 240,000 / 240,000 |
| Road, x 400–720 and y 510–820, any depth | 188,104 / 198,400 | 198,400 / 198,400 |
| Same road, axial depth under 50 m | 0 / 198,400 | 151,624 / 198,400 |
| Whole pair, any native depth | 47.00% | 95.58% |

Every road pixel with prior depth became more than 2% closer, and the remaining 10,296 gained depth. That explains why a simple coverage counter missed the problem. The exposed purple plane had depth but the wrong distance for the road. Its material remains unidentified.

We checked per-draw labels against the actual depth buffer on the private rendering device. For the combined pair, 97.94% of gate depth pixels and 98.24% of road depth pixels had usable labels. Across the whole pair the rate was 94.72%, below the 95% audit target. We excluded ambiguous pixels from attribution. The 182.56° capture alone contributed 102,324 gate-region pixels from family 1828 and 110,279 road-region pixels from 1827. Other draws also contributed. Coplanar ties and different instance placements complicate attribution.

**What this establishes.** The missing draws are consistent with view-dependent engine culling or scene selection before the observed draw calls. The trace cannot distinguish a CPU frustum test, occlusion, level of detail, streaming or another engine decision. It does not cover other contexts, indirect calls or every pass. Changing the eye projection or turning off triangle back-face culling in our replay cannot supply an absent draw.

The [Good Render interface](https://github.com/HasKha/gw2-good-render) used here first reports the scene after opaque rendering. Its camera describes the render. It provides no exposed pre-visibility camera setter or extra view requests. No client executable or culling routine was changed.

## Timing and limits

During a five-second simulated head turn with the four views frozen, we measured 450 stereo pairs at 90.03 Hz with a 12.39 ms 95th percentile interval. In a second five-second turn with the front updating, all 92 replacements retained the 1,639 additional draws and their lighting. We measured 418 pairs at 83.58 Hz, a 19.50 ms 95th percentile and 52 intervals above 16.67 ms. Median scene age was 88 ms. Side and rear observations remained frozen. These timings exclude a physical headset, its compositor and wireless transport. They do not establish 90 live world updates per second.

## Trying 0.9.2

- For a stationary scene, follow [Try multiple directions](MaterialLab.md#try-multiple-directions). Use **Inspect raw materials** to distinguish missing surfaces from lighting problems. The camera controls used to collect the diagnostic trace are absent from the user build.
- To start moving from a newly captured sweep, return to the original view and choose **Walk with saved scenery** before starting front-only updates. The renderer waits for a fresh primary pair. A rejected packet keeps the previous view. A valid new pair enters walking even if no older geometry qualifies. The observer offset carries over up to 12 m.
- The manual scene allows 4,800 draws and 896 MiB of accounted payload. The walking mode allows 3,840 draws, 512 MiB and three earlier geometry frames. The handoff prefers rear geometry and separated views, drops known skinning, blended overlays and unconfirmed instances, and excludes views already over two minutes old. A rear lighting sample can shade matching native depth. It cannot add missing surfaces. The new mode can temporarily show stale colors and props.
- The third-person orbit does not count as walking. The renderer measures 25 m of displacement from the returned camera and 12 seconds from the first fresh capture. Earlier views may disappear sooner under budget pressure, after a jump or when a lighting transform exceeds 42 m. The checks run on new captures. A paused image can stay visible longer.
- For ordinary walking without an initial sweep, **Start walking test** keeps recent observations. It now recognizes some repeated instance groups across consecutive frames and suppresses duplicates. This can only preserve scenery the game has already submitted.

The stationary comparison and live front refresh ran inside Steam GW2 with the diagnostic simulator. The new walking transition has separate offline D3D11 stereo tests, including motion, rejection, expiry and memory pressure. It has yet to be verified during a walk in Tyria or with a physical headset.

**What remains.** To keep new terrain visible in every direction as the player travels, the engine needs to supply additional viewpoints before visibility selection, or the game camera needs to follow the user’s gaze while the headset renders independently between updates. The latter can alter third-person movement and cannot guarantee simultaneous all-around coverage. The current build performs no automatic turns.
