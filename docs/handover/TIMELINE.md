# From the game to the eye: one timeline (conductor, 25 Dec 17:30)
Owner's session 14:02 to 14:22, medians. Three clocks: the game's pictures, our headset loop, SteamVR with the headset. MEASURED unless marked.

## 1. Game (own rhythm, about 35 pictures a second, one every 28.5 ms)
| Step of one world | ms |
|---|---|
| game draws the picture | 12.7 |
| wait until the card has finished it | 25.9 |
| pick up / unpack | 4.0 / 8.7 |
| wait for our headset thread | 16.7 |
| upload | 4.4 |
| world ready | 73.5 after its start; every 3rd picture, about 11 worlds a second |
Poses of figures travel apart from this, 29 new ones a second.
## 2. One headset picture, counted from SteamVR's go ("release"), 28,844 complete pictures from its own lists
| Moment | ms after the go | 10 to 90 % |
|---|---|---|
| handed over by us | 17.6 | 10.7..25.6 |
| card finished (ours and SteamVR's compositor) | 41.6 | 31.6..50.7 |
| video encoded | 48.2 | 38.2..57.2 |
| sent / received by the headset | 49.3 / 56.1 | |
| decoded | 70.3 | 58.8..81.1 |
| shown (column "Submit Illumination", our reading of the name) | 100.0 | 88.9..111.1 |
| SteamVR had told us it would be shown at | 77.8 | always |
The next go comes about 22 to 24 ms later, so about four pictures are on their way at the same time. (Medians of single steps do not add up to one real picture.) "Handed over" means: SteamVR took it; we finished recording earlier.
## 3. Rules (OpenXR 1.1, Khronos pages; read 25 Dec)
xrWaitFrame of N+1 needs only xrBeginFrame of N, not its xrEndFrame; it may run on another thread. Begin and End must be synchronised by us. An image must be waited for before writing and released before xrEndFrame; WHEN it is taken is not prescribed. Not stated: whether waiting for an image holds the processor or the card, and any D3D11 rule.
SteamVR blocks in xrEndFrame/xrBeginFrame instead of xrWaitFrame; others report the same (SteamVR forum; Snowrunner-VR #10).
## 4. Settled today
- The card always has our next pair waiting (ready about 10 ms early): more overlap brings no pictures.
- SteamVR's compositor about 1.5 ms. The encoder does not hold up the next pair (24,682 pictures: -0.12 ms per ms, waiting would be +1).
- Rhythm as really shown: 1 refresh 19 %, 2 refreshes 51 %, 3 refreshes 27 % (66 % with two is only SteamVR's prediction).
## 5. NOT known
- What fills about 10 to 13 ms of card time per picture that are not ours (game or our own order). Owner's next session: card line and late-image.
- Why 27.5 ms pass in the headset between decoded and shown.
## 6. Openings, in the order of worth
1. RHYTHM. CORRECTED by the finder (17:33). From picture to picture the card finishes after 16 to 32 ms, mean 24.0, and the headset seems to keep no reserve. For 95 % of the pictures to stand for exactly two refreshes it takes about 10 ms less, or 3 ms less plus 10 ms of deliberate delay. My "2 to 4 ms" was wrong. Less SCATTER is worth as much as a lower mean. Calculated, not tested.
2. FRESHNESS. Two different waits: recorded until taken 6 to 11 ms (cautious reading -3 to 16), taken until the card starts about 8 ms, cause unknown. A fixed later start of 4 ms would make 10 to 37 % of the pictures late, so only something that adjusts per picture. "Without costing pictures" is not proven.
3. RIGHT MOMENT. The column is most likely read correctly. The prediction is always exactly 7 refreshes after the go; pictures come 0 refreshes late in 6 %, 1 in 30 %, 2 in 46 %, 3 or more in 18 %. No fixed correction. First log whether xrWaitFrame gives us the same time.
4. DEPTH. The owner's runtime lists XR_KHR_composition_layer_depth and XR_VALVE_app_space_delta_pose (not XR_EXT_frame_synthesis). Valve says depth may improve the pictures in between. No proven benefit found for games streamed from a PC; one author found none for motion vectors at 1.5 to 2 ms.
5. xrEndFrame on a thread of its own: allowed if we synchronise; frees our thread for 11.7 ms, so new worlds need not wait 16.7 ms. No more pictures. D3D11 context danger.

## 7. Which openings are universal (owner: "the best optimizations will be universal")
| Opening | Every headset? |
|---|---|
| Less card work per picture (light, reuse, solid) | yes, first |
| 1 rhythm | yes, as "a whole number of refreshes" from the period the runtime reports; some runtimes do this by themselves |
| 2 freshness | yes in principle, but how long a pair waits differs: measure at run time, never a fixed number |
| late-image | allowed by OpenXR everywhere; its benefit may exist only on SteamVR |
| 3 right moment (22 ms) | no, seen only in SteamVR's lists for one headset |
| 4 depth | optional, only where the runtime lists it |
| 5 xrEndFrame on its own thread | allowed everywhere, benefit depends on where a runtime blocks |

## 8. Where the unevenness comes from (finder, 17:48; a model fitted to the pattern, not single pictures)
Once per new world (every 3.65 pictures) one picture takes about 8.5 to 11 ms longer; that explains 44 to 74 % of the quick scatter. Candidates: the captured game picture is 4 to 5 ms dearer than an average one, our first pair 3.1 ms dearer. Spreading only the first pair takes away about a quarter. Universal, no headset involved. 0.9.51.6 logs the interval by position after a new world, so the owner's session can confirm or refute it.
