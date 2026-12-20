# GW2 VR 0.9.47 · When a new scene reaches the eyes

## What the player should notice

In Geometry, the headset can turn between world captures. A new head pose applied to an older capture can expose the edge of the scenery the game supplied. This build delivers more fresh scenes during the same amount of game time. The desktop camera still limits which objects GW2 submits.

## What changed

The game thread previously checked GPU completion at points that could be a game frame apart. While walking, the add-on now submits the finished batch once after all shared transfers, key releases and the completion query. This requires matched world colour and depth. Calibration and map views skip this opportunity.

The producer can check once after publishing the desktop bridge and once on the next indexed draw outside a capture. It uses D3D11_ASYNC_GETDATA_DONOTFLUSH. A pending result returns immediately. Normal polling remains available if either callback is absent. A successful read, interruption or reset retires the extra checks. Each eye pair still shares one completed scene. There is no polling loop. Explicit submission can have a driver cost, which may vary with the GPU and load.

In three short comparisons, the rate of issuing captures moved from 15.00 to 19.95, 15.01 to 20.18 and 15.02 to 19.55 per second. Each comparison interleaved settings in the same session. The first comparison measured 15.47 with submission alone and 15.91 with earlier checks alone. Moving the completion query ahead of the last transfers produced an empty scene in one experiment. That ordering was discarded.

## Live game test · Gendarran Fields · 19 December 2026

The game ran through Steam with Nexus and Good Render, on foot at 2560 × 1440 with a 30 fps limit. A simulated 30 Hz OpenXR headset used two 560 × 500 eye targets. A diagnostic build supplied right-button state and horizontal mouse counts to the grip controller. The operator triggered the two strafes separately. Each used the game movement bindings through Nexus. The real client provided the character's movement, heading, camera and scene data. The add-on rendered the two eyes. The release DLL contains no test movement adapter.

| Full recording | 0.9.46 | 0.9.47 |
| --- | ---: | ---: |
| Elapsed time | 13.216 s | 13.236 s |
| Stereo observations | 388 | 389 |
| Distinct scene IDs presented to the simulated eyes | 194 | 253 |
| Distinct scenes per second | 14.68 | 19.12 |
| Median capture age | 79 ms | 63 ms |
| 95th percentile capture age | 125 ms | 110 ms |
| Sampled scenes with readiness observed within 5 ms of sealing | 0 of 63 | 38 of 82 |

The comparison counts distinct scene IDs divided by recording duration. The logged 255 captures in the second run include scenes outside the eye sample range. There were no reported capture errors or failures. Capture age uses the recorded scene timestamp and the eye sample clock. It excludes streaming and display latency. Readiness samples cover every third scene after the first eight. The two runs used the same head path but the strafe timings differed. These rates are specific to this workload.

### One continuous right hold

The hold lasted 4.375 s across 131 game samples. The first strafe lasted about half a second with a 103-count left pan. The button stayed held through a pause while the head kept moving. The second strafe and opposite pan returned the character within 0.14 m of the start. The character moved up to 2.45 m left, turned 22.09° and returned within 0.01° of the original heading. The peak difference between the VR seat and the character was 0.70°. Head yaw ranged from −50.77° to +52.24° relative to the seat.

| Observation window | Views | Distinct scenes | Median angular error | 95th percentile | Peak |
| --- | ---: | ---: | ---: | ---: | ---: |
| Right hold | 129 | 84 | 3.43° | 8.89° | 11.48° |
| Motion from 1.35 to 12.10 s | 316 | 208 | 2.91° | 9.87° | 14.01° |

The angular error compares the desired view with the captured scene axis, including yaw and pitch, using the worse eye. In every hold sample the central 40° square at 20 m fit inside the source camera frustum. Across the motion window the full-eye median overlap was only 23.26% at 5 m and 66.31% at 100 m. At least one near sample reached zero. Overlap measures which rays could have been covered. It does not count visible meshes or determine which ones survived culling. Previously captured geometry can extend the visible area.

The test bypasses physical Windows right-button engagement. It cannot establish Steam Frame performance, comfort, tracking latency, peripheral completeness or reliability in combat. The earlier abrupt PC power losses remain unexplained. These short capped runs do not establish the machine's stability under extended load.

See [the earlier steering comparison](StrafeMotion.md) for control behavior and [the software test instructions](Engineering.md#software-rendering-checks) for reproduction without launching GW2.

## Checking a recorded head turn

Run `python tools/MeasureStability.py path/to/eyes/series/01 --hz 80` with NumPy installed. Use a single simulator take with head rotation, no physical lean or roll, constant zoom, and a level desk. The input files are `pairs.tsv` and `frusta.tsv`. Matching clocks and scene numbers are required. Optional `worker.tsv` and `timing.tsv` in the eyes directory give CPU stage times and sampled GPU times over the same interval.

The script transforms each eye from capture space back into the game world. It compares the eyes' midpoint to the observer, their forward vectors to the requested gaze, and the desk-relative seat across pairs. It also counts intervals longer than twice the requested display period. A change of scene during a long interval is a correlation. Audio, streaming and the SteamVR compositor are outside this measurement.

Two saved stationary Lion’s Arch takes from the 0.9.49.3 investigation had 810 and 913 pairs. All 1,723 pairs agreed with the simulated gaze to within 0.0001° and the eye midpoint to within 0.013 mm. At an 80 Hz reference, 54 and 34 intervals exceeded 25 ms. Of those, 20 and 16 coincided with a fresh geometry scene. Readbacks in a diagnostic build can cause long intervals. These numbers check the pose transform and illustrate timing variation. They cannot establish what a player saw or whether a material changed from one scene to the next.
