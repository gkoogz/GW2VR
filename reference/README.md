# GW2VR system reference · 1.8.9

**Jitter on sideways mouse turns?** G47 keeps normal left and right pans level when the horizontal lock is off. Drag mostly straight up or down to tilt on the same grip. Read [CTL-28](chapters/CTL.md), [Q-050](data/questions-controls.psv) and [the tilt decision](../docs/DeliberateTilt.md). Input replay and rollback passed. The threshold still needs a worn check. G46 is the previous player.

**Camera stuck high after an event?** G46 introduced a return to the last stable angle. Read [CTL-27](chapters/CTL.md), [Q-049](data/questions-controls.psv) and [camera recovery](../docs/CameraRecovery.md). With True Depth, Orbit off and the horizontal lock on, a real sideways drag can bring the angle back. A live forced-camera return still needs checking.

**Looking up while turning?** G45 introduced the horizontal lock for both mouse buttons in True Depth and True VR. See [CTL-26](chapters/CTL.md), [Q-048](data/questions-controls.psv) and [the input decision](../docs/MouseElevation.md). A saved horizontal lock survives a normal upgrade.

**ArcDPS visible on M but missing in play?** Read [BOOT-11](chapters/BOOT.md), [Q-033](data/questions-room.psv) and [the staged study](../docs/MonitorMenus.md) before changing native HUD extraction. AW1 passed synthetic checks. The live test remains deferred.

**Map waypoints look flat?** [HUD-29](chapters/HUD.md) and [Q-047](data/questions-controls.psv) document the scaled map transfer. [HUD-30](chapters/HUD.md) covers local minimap markers, the health globe, inventory, the active tab and contact. Start with [the measurements](../docs/MapControlDepth.md) and [the reader](../tools/ReadMapStudy.py). G44 passed a simulated live check. Physical depth and clicks are still open.

**The world moves but the HUD disappears?** G42 failed in the live game and was withdrawn. [HUD-27 and HUD-28](chapters/HUD.md) cover the counter signature, verified return to G41, and the subsequent G43 recovery. Read [Q-046](data/questions-controls.psv) before blaming label depth or replaying a headset test. [HudDelivery.py](../tools/HudDelivery.py) checks the latest launch without saving images. The recovery installer for G44 is G43.

**Missing Hero controls or flat items?** [HUD-25 and HUD-26](chapters/HUD.md) separate the source timing fault from local depth on the selected tab, inventory and equipment slots, compass icons and the health globe. See [Q-043 and Q-045](data/questions-controls.psv) and the [study record](../docs/PanelContinuity.md). The G42 staging record predates the failure. G43 preserves an early source and tests the later presentation separately. The player confirmed recovery on G43.

**Does a good camera trace prove a smooth drag?** [DEP-18](chapters/DEP.md) adds irregular camera posts, zoom and delayed surroundings. Check [Q-044](data/questions-controls.psv) before changing thresholds. SWEEP42 measures accepted positions, not frame delivery.

**Why can a right drag reverse a few frames?** G41 keeps the fresh True Depth center during continuous camera motion. Start at [DEP-17](chapters/DEP.md) or [Q-042](data/questions-controls.psv). Check the matched turn and view counters before changing the controls.

**Where does the True Depth view come from?** [DEP-16](chapters/DEP.md) pins the camera for both halves. G40 replaces the head-steered Fixed behavior documented under G38. See DEP-15 for ownership and the limitations of a visible seam. [HUD-24](chapters/HUD.md) covers paused video and pinned Chromium windows. Keep [Q-039 through Q-041](data/questions-controls.psv) separate from timed throughput.

**How do I switch Orbit off in True Depth?** Clear Orbit below the three mode buttons in Start. G38 saves this choice separately. See DEP-14 for camera selection and CTL-25 for the damping shared by the three Orbit controls. [Q-038](data/questions-controls.psv) distinguishes controlled motion from physical headset validation.

**Which part of the image is actually new?** G37 adds True Depth. Start with [Q-037](data/questions-controls.psv), DEP-12 and CENTER37. The in-game sequence stopped early. See HUD-23 for name motion, DEP-13 for the Depth room colors and PKG37 for player installation.

**Which icon opens Settings?** G36 restores the light headset in the game. The Settings header keeps the wordmark and Setup keeps its own square icon. See USER-19 and [ICON36](events/controls-playtests.jsonl).

**Where is the Pro Forever tag?** Start at [Q-036](data/questions-controls.psv), USER-19 and [the status guide](../docs/ProMode.md). The [art sources](../assets/brand/README.md) and [software checks](events/controls-playtests.jsonl) document what draws in the title, launcher and headset. Free preview access to desktop windows is independent of a lifetime badge.

**A window is visible but a click misses.** Start with [Q-035](data/questions-room.psv), HUD-22 and [PANE](schematics/room.psv). [The input note](../docs/DepthWindowInput.md) covers lost releases, a Settings hand outside its own controls, lens corrections and Windows refusing an activation. [G34 evidence](events/room-tests.jsonl) preserves the failed variants and the successful synthetic checks. Mouse and controller ownership differ here.

**Can a headset see the room while OBS shows black?** [Q-034](data/questions-room.psv) and DEP-11 distinguish the game eye, compositor and PC camera. [G33 operation](../docs/RoomView.md) covers the eye under the Depth screen. [SURROUND](schematics/room.psv) follow the click to both eyes. [Evidence](events/room-tests.jsonl) separates simulated pixels, the PC camera query and the verified 0.9.51.33 installation. A worn confirmation remains open.

**What reaches the eyes?** See [Q-031 through Q-033](data/questions-room.psv), DEP-10, CTL-24 and BOOT-10. G31 was installed and running at the comparison cutoff. G32 is the [Depth theater](../docs/TheaterRoom.md) and [distance-sensitive contact](../docs/ContactSize.md) player package. [ROOM](schematics/room.psv) follows the source frame, physical seat, two eyes and a different overlay producer. [Local Nexus diagnosis](../docs/MonitorMenus.md) separates what a supplied window can do from what the standalone host actually receives. [G32 evidence](events/room-tests.jsonl) records the interrupted fade failure, software measurements and installer checks. Check the local install receipt before identifying the current player.

**Which controls and which player?** [G30 controls and settings](../docs/Control30.md) and [G31 controller targeting and timings](../docs/Control31.md) precede G32. Use [Q-027 through Q-030](data/questions-controls.psv), USER-18, CTL-22, CTL-23, OXR-15 and CASE-21. [HAND](schematics/controls.psv) traces a trigger, a panel hit, the optional world projection and mouse takeover. [PAD30, PAD31 and P30A](events/controls-playtests.jsonl) distinguish package identity, simulated pointing and a live session with changing frame periods. Live acceptance with a tracked controller remains open.

**Where to start.** For startup and mode problems use USER-18 before the previous menu descriptions. For settings apply the documented recommendation to the Advanced subset only. For pacing look up Q-030 before Q-002. Keep stable and changing-period comparisons separate and retain the matched follow-up requirement.

**Fourth mode and preview ownership.** Use [Q-026 · Depth Orbit](../docs/DepthOrbit.md), DEP-09 and CTL-21 for the player candidate G29, seated screen, input order and return after a camera turn. USER-03 describes the earlier three-mode baseline. [Q-025 · Hero equipment preview](../docs/HeroPreview.md) and HUD-21 document a separate deferred study excluded from the normal player. Look up MENU27 for the ordinary launch, DO29 for the simulator controls and DO29V for the [verified candidate package](events/theater-playtests.jsonl). These records establish no headset result for G29.

**Offline readers.** The [portable guide](PORTABLE.md) describes the indexed print edition, offline search, SQLite graph, individual source locators and integrity check. Use an existing sealed copy directly. The [publisher](tools/publish.py) is for an editorial workstation with all named Git revisions. The checkout CLI below requires no PDF or browser.

**Start with a raised menu.** One launch can have several HUD resets. Use [the ordinary counter procedure](chapters/FAST.md#fast-09--what-the-ordinary-menu-counters-can-establish), [RELIEF](schematics/boundaries.psv) and Q-021 to keep arrival, geometry, paint and contact separate. Q-024 covers the matching-background reproduction, the D2 failure on short captions and its D3 follow-up. Those candidates do not alter the Z installation receipt.

**Which player?** Day zero **P** describes 0.9.51.26. The subsequent [0.9.51.27 receipt PKG27](events/window-depth.jsonl) identifies **Z** by hash. For a crash near simulator shutdown start at [OS-15](chapters/OS.md#os-15--releasing-a-game-resource-is-a-device-call). For menu depth start with [Q-021 and Q-022](data/questions.psv), then HUD-16 through HUD-18. For test planning see [rapid iteration](RAPID.md). Use the receipt for the specific trial before treating any result as current.

**Purpose.** Protect the player's experience, identify where a problem originates and spend the next test on something that can change a decision. This is the engineering entry point for GW2VR. The document and the game have separate versions. [Day zero](DAY-ZERO.md) identifies the player, rig and unshipped laboratory work. [Constitution](CONSTITUTION.md) defines the evidence standard. [Updates](UPDATE.md) and [format](FORMAT.md) keep prior findings usable.

## Start in under one context window

1. Read [the question list](data/questions.psv), [theater additions](data/questions-theater.psv) and [controls](data/questions-controls.psv) or search a symptom. For an unresolved result, record the exact missing measurement. For a bounded or rejected result, keep the applicability conditions and do not repeat the experiment unchanged.
2. Open one question, one matching interface and the single most relevant topic/claim. Follow the local [*letter] to the receipt, API or function. Each source key belongs to its page. The address OXR-07*c means source c on the clock page. An address with a slash selects one proposition.
3. Check the counter, clock, route, build and prerequisites before generalizing. An observation in a simulated runtime, a successful local fixture and a result on the physical headset require different evidence.
4. Preserve contradictory evidence. For a new experiment, supply a decision that changes, paired conditions, the actual counter and clock, acceptance and stopping rules, preflight permissions and a tested way back.

Use Python 3.10 or newer and a local Git checkout with the revisions in [edition.json](data/edition.json). The reader does not launch the game, build binaries, scan personal files or contact the network. Run from the repository root.

~~~text
python -B reference/tools/lookup.py "11 fps"
python -B reference/tools/lookup.py Q-002
python -B reference/tools/lookup.py IF-031
python -B reference/tools/lookup.py EXP-02/service
python -B reference/tools/lookup.py "OXR-07*c"
python -B reference/tools/lookup.py --impact Session.cpp:1729
python -B reference/tools/lookup.py --json D095
python -B reference/tools/lookup.py PATH
python -B reference/tools/lookup.py RELIEF@3
python -B reference/tools/lookup.py --questions --limit 20
python -B reference/tools/topology.py
~~~

## Paired surface

| Begin outside the installation | Cross the interface | Continue inside the delivered system |
|---|---|---|
| [Ordinary client, DX11 draws and culling](chapters/NAT.md) | [IF-001…014](data/interfaces.psv) | [Source](chapters/SRC.md) · [Capture](chapters/CAP.md) · [Transport](chapters/BUS.md) |
| [Windows, drivers, GPU, memory and desktop](chapters/OS.md) | IF-015…026 | [Eyes](chapters/EYE.md) · [Lighting](chapters/LIT.md) · [Effects](chapters/FX.md) · [History](chapters/HIST.md) |
| [OpenXR and headset](chapters/OXR.md) | IF-027…038 | [Session](chapters/XR.md) · [Depth](chapters/DEP.md) · [Timing](chapters/TIME.md) |
| [Processes, input, shell and external services](chapters/IO.md) | IF-039 onward | [Package](chapters/PKG.md) · [Startup](chapters/BOOT.md) · [Experience](chapters/USER.md) |
| [Hardware and operating envelope](chapters/ENV.md) | Follow each IF's factors | [Control](chapters/CTL.md) · [UI](chapters/HUD.md) · [Transitions](chapters/LIFE.md) |

Read the three foundation diagrams as dependency orders. [PATH, CLOCK and FEEDBACK](schematics/frames.psv) separate scene arrival, display opportunity and input feedback. An application frame is not a new source scene by definition. A diagram row can refer to work continuing across several later display intervals.

## Evidence and action

[Cases](chapters/CASE.md) · [Measurement methods](chapters/LAB.md) · [Experiments](chapters/EXP.md) · [Diagnosis](chapters/FAULT.md) · [Build and maintenance](chapters/OPS.md) · [Open designs](chapters/NEXT.md)

[Player receipt](data/identity.json) · [Scored evidence](events/baseline-timing.jsonl) · [Core sources](data/web.psv) · [Windows sources](data/web-io.psv) · [Hardware sources](data/web-env.psv)

Exact quotes and short function locators accompany the local edition. This source tree contains no raw player recordings. On the original evidence workstation, history.py accepts the authorized lab directory and rechecks the eight day-zero sessions without replaying the game. Missing files elsewhere are an observability limit. No code here should infer a device result from a generated document.

## Rebuild and verify

The catalogue describes an ordinary GW2 render without the add-on first. It separates operating system and hardware conditions, interface contracts, the delivered code and the experiments that informed it. [Scene diagrams](schematics/scene.psv) cover retained geometry, poses, refraction and loading. [Input and measurement diagrams](schematics/tests-and-input.psv) distinguish visible contact from action dispatch and measured latency from observed status. All joins resolve in the draft and publication checks.

Run the following from the root with bound, separate report and scratch directories. The publication performs the complete seal check again and refuses to overwrite a published inventory. The saved-run readers are optional when the private evidence is unavailable.

~~~text
python -B -m unittest discover -s reference/tools -p "test_*.py"
python -B reference/tools/trials.py --verify-source
python -B reference/tools/seal.py --draft
python -B reference/tools/publish.py --draft
~~~

After editorial review create the next seal exactly once with `python -B reference/tools/seal.py --create`. For an existing numbered edition use `python -B reference/tools/seal.py` to check it. Build a new local copy with `python -B reference/tools/publish.py`. It writes the registered output under the version directory. Run its `check.py` and inspect rendered pages. If new evidence arrives after sealing, start a new edition. Never update old receipts in place.

## Storage and publication

**50,000,000,000 bytes total.** Use economy.py source to check the partial tree on another checkout. Before publishing on an editorial workstation, bind ordinary existing directories using economy.py bind --output REPORT_DIRECTORY --scratch WORK_DIRECTORY, once. Register other retained document directories with retain. The private path file is ignored by Git. Check current and peak bytes with economy.py audit. Respect the shared working data ceiling and free-space reserve independently.
