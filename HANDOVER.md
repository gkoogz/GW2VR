# Handover, 25 December 2026, evening

**26 December update.** Start with the [scenery timing candidate and its measurements](docs/SceneryTiming.md). It has separate controls for complete scene collection and per-eye lighting. Keep both off for a baseline. The earlier release notes below are historical.

## Follow-up after scenery performance

- [ ] **Depth Mode pointer depth.** The gold ray currently ends at the theater surface even over open terrain. Intersect interactive interface elements at their actual curved placement. Elsewhere use the scene depth behind the HUD and place the ring at the same world point in both eyes. Keep the native mouse hit aligned. Check near and far ground casts, inventory edges, open and closed panels, head turns and mode switches against True VR Mode.
  - Traced to the seated branch in [Session.cpp](src/Session.cpp). It calls `sheetPointer` with the game pixel before HUD preparation. That helper uses only `panel.point(u,v)` and the eye midpoint. The resulting range cannot respond to world depth. The caller also shares this helper with menus and desktop windows, which should keep their surface hits.
  - Resolve overlay ownership first. For exposed terrain keep the game's original mouse pixel and use the matching frame's linear depth. Match the two-eye projection in [Project.cpp](src/Project.cpp) and the inverse `stereoStep` already used for theater names in [HudDraw.hlsl](src/HudDraw.hlsl). The distance to the curved panel and the world scale both matter. Keep the emitter continuous, avoid a CPU wait on the depth texture and handle missing depth, sky, loading and open windows explicitly.
  - Extend the existing centroid comparison in [HudTests.cpp](tests/HudTests.cpp) to compare the ring with a known world feature and a visible button. Repeat at the same pixel with the panel open and closed. This is a follow-up, outside the scenery timing change.

> This is the original 25 December handover. Start with the [0.9.51.8 interface and window tests](docs/Release518.md), [0.9.51.7 and next steps](docs/Release517.md), the [candidate review](docs/Quality51.md) and [turn measurements](docs/TurnEvidence51.md). The version and open tests below describe the earlier snapshot.

For the agent who takes over. This file gives the whole picture. The notes of the three helpers (`docs/handover/`) hold the details. Where a number was only calculated or guessed, it says so.

## 1. Where things stand

| | |
|---|---|
| Installed on the owner's PC | **0.9.51.5** (branch `keep/0.9.51.5`, commit 9e6d9a0) |
| Next version | **0.9.51.6**, this branch. Code state 0a6f3e5, built with fresh shaders, NOT installed |
| Tests of 0.9.51.6 | see section 2 |
| Missing before it is installed | three failed tests explained, the rest of the tests, and a 9-minute rehearsal in the game: [1-late-image-rehearsal.md](docs/handover/1-late-image-rehearsal.md) |

What the owner wants, in their own words: "my character certainly doesn't feel like he is updating at that rate. That's the key target for improvements", "system-wide speedups rather than mild blending and illusions", and "many users will be in Meta Quest headsets. And other brands as well. So the best optimizations will be universal." They asked for speed without lower resolution or game settings.

Their last session (Steam Frame over SteamVR, 90 Hz): 41 new headset pictures a second, 35 game pictures, 11 new worlds, 29 new poses of the character.

## 2. Tests of 0.9.51.6

State 0a6f3e5, 25 December, 192 tests. The run was stopped at the owner's wish to wrap up, so it is NOT complete.

- **Passed: 145**, among them Registration (the world hop), PoseBlend, FocusNotice and FocusNoticeSession, WalkAnchor.
- **Failed: 3** (HeadThreadSoftware, HeadThreadWorldSoftware, LabSoftware).
- **Not run on this state: 44** (BridgeSoftware, CanopyHardware, CompletionSignalHardware, EyeWarpSoftware, GapFillSoftware, HeadSampleSoftware, HeadThreadHudSoftware, HeldImageHardware, HudHardware, HudRaySoftware, IndexedHardware, LensMaskSoftware, OccludedSkySoftware, OverlapPendingScene, OverlapPlayerHardware, OverlapStrafeDelayed, OverlapVisiblePlayer, OverlapWorldTransitions, OverlayHardware, PlayerArmedSoftware, PlayerCaptureHardware, PlayerHeavyOutfitSoftware, PlayerHudSoftware, PlayerLiveHardware, PlayerLiveRawHardware, PlayerPendingHudSoftware, PlayerPipelineHardware, PlayerPipelineSoftware, PlayerSparseOutfitSoftware, PlayerStereoHardware, PlayerVisibleSoftware, PointerStereoHardware, PositionMapHardware, ProjectionSoftware, ReflectionSlopesHardware, ReflectionVisibilitySoftware, SharedLightSoftware, ShorelineSoftware, SkySteadyHardware, SkyTilesSoftware, StereoMotionHardware, WorldLedgerHardware, WorldTransitionSoftware, WorldTransitions).

**Do not install 0.9.51.6 before the failures are explained.** The first three below failed twice, the second time alone on the PC:

| Test | Message | What is known |
|---|---|---|
| `LabSoftware` | "No world for the order of pictures", both times | It is the new part for `late-image` (tests/LabTests.cpp, about line 1054), on the slow software device: no world within 20 s. The same program on the real card (`Lab`) passed on 03a3e22. Settle this first, because `late-image` runs in the owner's session |
| `HeadThreadSoftware` | first "The report misses scenes of overtaken pairs", then "A scene was not shown after Depth Mode" | Concerns "Smooth head motion", experimental and off by default. Two different messages; GUESS: time limits on the software device |
| `HeadThreadWorldSoftware` | failed twice, 50 s each | Same setting; one of the WorldTransition programs |

NOT checked: whether 0.9.51.5 fails the same three. That comparison is the quickest next step: build `handover/0.9.51.5` and run these three alone. Logs on the owner's PC: `out/merged-test1-stopped.log`, `out/merged-solo-*.log`, `out/merged-quick.log`.

Not covered by any test or flight:
- The automatic change of the picture order together with dynamic resolution, in the real game.
- `world-feet` and the log line "Rhythm" in the real game.
- Meta Quest or any headset other than the simulated one and the owner's.

## 3. What is new in 0.9.51.6

| Piece | Switch | Evidence |
|---|---|---|
| **The world no longer hops at speed** | `double-report` on | Game, 10 m/s: new worlds off by over 5 cm 21 of 49 and 11 of 47 before, 0 of 47 and 0 of 46 after. Skyscale 21 of 39 before, 0 of 40 after. The faster the PC, the more often it happened. All headsets |
| Feet go back with the world's camera | `world-feet` on | Tests only |
| Light of hidden places at half size, once per world | `half-estimates` on | Game, standing: light 5.85 -> 4.67 ms per pair of eyes (error 0.15) |
| Those estimates last while the eye moves | `lasting-estimates` on | Game log: 5.48 -> 4.92 ms. Four running takes without a fault. Sideways running and other lenses untested |
| Fewer reads per pixel | `whole-samples`, `fewer-fine-reads` on | Game, standing: 5.35 -> 4.75 ms (error 0.13) |
| Cleaner outlines | `clean-edges` on | Game: +0.13 ms (error 0.13), no clear cost |
| Dark surroundings and a notice while another window has the keyboard, menus behind external windows | - | Seen in the game. At least 30 % of the brightness stays |
| Log lines "Card", "Rhythm", "Light estimates", "Image order" | `card-time` on | No measurable cost, up to about 0.5 ms would not have shown |
| **Experiment, this version only:** the order of taking the headset's picture changes by itself every 60 s of shown world | `late-image` | Agreed by the owner for ONE session: "One session compares both orders and logs only timings and the active order". The next version must have one fixed order |

`double-report-poses`, `light-memory` and `steady-picture` stay off on purpose.

## 4. Next steps, in this order

1. **Explain the failed tests, then finish the rest** (section 2). First: do they fail in 0.9.51.5 too? Run the WorldTransition and Hardware tests alone on a calm PC; they fail from processor load, in old versions too.
2. **Fly the rehearsal** with a rig build of this state. Main question: is anything visible when the order changes?
3. **Install** only if both are clean. Keep 0.9.51.5 as the way back. Tell the owner beforehand that the "GPU" number jumps by a few ms every one to two minutes, and that 15 minutes with the world in view are needed.
4. **Read that session's log** with `tools/measure/headset/order.py`. The table of outcomes and what to do for each is in [fixer1.md](docs/handover/fixer1.md).
5. **Light, universal, probably the best next gain:** the ratio picture once per world. First measure how much of the main pass (1.35 ms per eye) its 16 reads take: build `handover/light-tool`, run `repeat.py`. Details in [fixer2.md](docs/handover/fixer2.md).
6. **Even rhythm:** find out what makes one picture per world 8.5 to 11 ms longer, and spread it. The copies made in the captured game picture are listed in [finder.md](docs/handover/finder.md); their sizes are missing.

## 5. Open faults

- **The character's body hops while he runs**, 11 to 15 cm against an even view. Three attempts failed today; none is in the version. Read FINDINGS.md no. 8 before trying again.
- **Uneven picture rhythm:** 16 to 32 ms from picture to picture. An even 45 a second at 90 Hz needs about 10 ms less, or less scatter (calculated).
- **10 to 13 ms of graphics card time per headset picture are not ours** and not explained.
- **Greens turn grey** while the keyboard camera is open. Likely SteamVR's per-application "Chroma Key"; the owner was asked to try "Key Threshold" 0.3, then 0.5. No answer yet.
- **The game camera can stop following the head** after a return to the game by keyboard, until the mouse moves. A repair is on `handover/camera-wake`, off, tested on the desk only.
- Fine shimmer, buildings that come and go at a distance, far buildings too dark under the new light: FINDINGS.md.
- Menu behind an external window: tested offline only; the owner was going to try the click (OWNER-TRIES.md).

## 6. Tried and refuted, do not start again without new evidence

| Idea | Why not |
|---|---|
| Not drawing the flat picture when nobody needs it | 4.6 -> 3.7 ms per game picture, at most 2 to 3 headset pictures; strong levels turn shadows black |
| More overlap of processor and graphics card | Exists already: the next pair is ready about 10 ms early |
| The video encoder as a brake | 24,682 pictures: no delay |
| More new worlds a second | The character follows the poses, not the worlds |
| Once-per-world work done per picture | Already once per world |
| Feet from the skeleton or from the camera of the draws | Failed the rule fixed before the flight |
| Drawing for 22 ms later | The delay varies from 0 to 3 refreshes |

## 7. Ideas for later

- The finished light kept from the first picture of a world (`handover/light-tool`): rejected once because of a fault in the measuring tool, deserves a fair second look on top of `lasting-estimates`.
- Eye tracking: the owner said "yes implement eye tracking as optional feature, enabled by default if headset supports". Nothing built. Expect sharpness where they look, little speed. Use the gaze for drawing only, never store or log it.
- Handing depth to the headset software (XR_KHR_composition_layer_depth), as an option. No proven benefit for games streamed from a PC was found.
- 2480 x 2480 instead of 3036 x 3036 per eye: by estimate 4 to 5 more pictures a second, rougher edges. The owner's choice.

## 8. Branches pushed with this one

| Branch | What | State |
|---|---|---|
| `handover/0.9.51.6` | this one | release candidate |
| `handover/test-rig` | simulated headset (GW2VRDesk), build 021 | works. Merge this branch into it for the rehearsal; `double-report` still starts off there |
| `handover/light-tool` | desk tool, ratio measurement, kept picture | unfinished, newest part not built, do not merge |
| `handover/camera-wake` | wakes the sleeping game camera | off, desk tests only |
| `handover/draws-along-way` | third rule for worlds without a last report | not built, not tested |
| `handover/0.9.51.5` | the installed version | way back |

Not on GitHub, only on the owner's PC: recordings, the four desk scenes the light tool needs, the game logs and the pilot's handbook, all under `D:\GW2VR`.

## 9. Rules that proved themselves

- Fix the rule for a flight BEFORE it. Two repairs looked good on the desk and failed in the game.
- Look at one picture before believing a number. Three faults today were in the measuring tools.
- Check that the game's camera follows the head in a take, that nobody walks through it, and that no build or test ran meanwhile.
- Timings: part by part (`tools/measure/light/partcost.py`). The whole picture scatters by 1.3 ms, the light alone by 0.2.
- Never leave a test build installed when the owner may play. Never change their settings, SteamVR's or the game's without a yes.
- D:\GW2VR stays under 100 GB. Older recordings (six early takes on D:, more on F:) wait for the owner's yes before deletion.
- Do not read or copy Raidcore Nexus. Only `third_party/nexus/Nexus.h` is used.
- Timing knowledge from SteamVR with one headset is not a fact about others: [TIMELINE.md](docs/handover/TIMELINE.md).

## 10. Where to look

- [docs/handover/TIMELINE.md](docs/handover/TIMELINE.md): one picture from the game to the eye, measured, with what is unknown.
- [docs/handover/FINDINGS.md](docs/handover/FINDINGS.md): visible faults, causes, evidence.
- [docs/handover/RELEASE-0.9.51.6.md](docs/handover/RELEASE-0.9.51.6.md): the working list of this version. Where it differs from this file, this file is newer.
- `tools/measure/`: the scripts. They hold fixed folders of the owner's PC; `<LOCAL-FOLDER>` marks a path that was taken out.
- [docs/Release51.md](docs/Release51.md): release notes for players.
