# Fast iteration · one operator, two visible confirmations

Start here for an authorized GW2VR comparison. The [question register](data/questions.psv), [first evidence](README.md), [bench reference](../docs/Iteration.md) and [recovery path](#restore) answer different questions. The bench never types into the game. A normal player session needs no bench.

## A short session

1. **Recover first.** Read the bench status and check for a temporary-host notice. A pending test takes precedence over any new launch. Confirm the intended player files and options. Keep the game closed until staging says it is ready. The headset, desktop and compute workload belong to the owner. Leave unrelated work, display shading, cooling and driver policy alone.
2. **Change one cause.** Name the prior decision and the condition it did not cover. Record a falsifier, an expected effect above the noise of an unchanged control, exact output checks, duration, space and a stopping rule. Screen the saved inputs first. A drawn pair in a simulator is evidence about this pipeline. A missing compositor, other headset or different setting is a limit on that evidence.
3. **Prepare off the clock.** Independently assign evidence review and test design. Keep one writer over the build and one operator over Steam and GW2. With the game closed, verify a warm incremental build and original rollback. Select the game in Steam's Library. Verify the intended character and safe map from the latest authorized session. Check the shared working volume and spillover margin. A competing GPU workload invalidates a timing verdict. Do all this before arming.
4. **Arm once.** Use the checked-host route for the approved plan. A one-use request expires. The bench can handle successive short A/B comparisons in one manual launch. Do not start separate games per arm. On this workstation the regular selected-character route can be abbreviated to Enter, then Enter. Each key belongs to its own observed screen.
5. **Start.** In the existing Steam client choose Play for Guild Wars 2. At the ready GW2 launcher, if Play is the visible active default, press **Enter once**. If the launcher proceeds on its own, skip that key. An updater, different modal, credential screen or missing focus requires attention. Avoid repeated input while the app loads.
6. **Enter the world.** Recheck the active game window. At character selection the correct portrait must be selected and Play enabled. Press **Enter once**. Observe the loading artwork and subsequent world entry. The owner's shortcut is a navigation hint, never a timed macro. Use the visible Play button if the default action is unclear. Sending another Enter after loading starts can open chat. Never confirm an unexamined prompt.

   On the December 30 return to map 1043 the launcher had Auto-Play checked. One run spent 80.668 seconds between the logged character-select and world phases, including a long stretch with the menu hidden and the character still animated. With no visible Play button, wait for a phase change. On the next launch the same character-select menu was still visible two minutes after Return. One deliberate click on the game’s **Play** button then preceded world entry by about eight seconds. For this setup prefer that visible control when available. The log measures phase changes and cannot prove which key or click the game consumed. Check for credentials, updates or a new dialog before acting. Only take measurements after the intended map, own link and scene are valid.
7. **Measure.** Check the first claim, requested map and advancing records. Let the simulated headset provide the planned motion. For a stationary run do not walk, pan, click, open menus, change options, move focus or put on the physical headset. Keep the rig's output separate from normal player evidence. Enforce the finite run limit. Analyze already sealed previous runs in parallel. Treat the active suffix as provisional until closure and recovery.
8. **End normally.** When the last take finishes use the game's exit control or close just its confirmed active window. Avoid the physical interrupt key. Verify process exit before declaring the DLL available. If interrupted, stop sending app input. Preserve the recovery notice.

## Restore

Run the following commands from the repository with the existing private lab selected in the environment. The first command is read-only with respect to the game. The second is only for an interrupted test with GW2 fully closed. For a completed trial use finish without the partial flag, unless the original runner already restored the player.

~~~powershell
python -B tools/Bench.py status --lab $lab
python -B tools/Bench.py finish --lab $lab --partial
~~~

Do not change the rollback pin to force a match. After recovery check absence of a pending test, absence of the notice, managed-file hashes, unchanged preferences, effective graphics and an empty recorder directory. Repeat the storage check. Keep a partial run and the failure reason. Never count it as a clean control.

## Spend launches on decisions

* **Avoid a launch** when a unit test, input recording, reproduced report, same-frame shader comparison or isolated driver measurement can disprove a proposal. A narrower decision is usually cheaper to answer.
* **Within a launch**, use the same display clock, effective eye size, map and scene motion in each pair. Explicitly label control and treatment. A reversed arm order helps detect thermal, population, weather, clock and caching drift. It does not cancel all of them.
* **After a launch**, inspect image and input equality first, direct stage time next, then the whole pair, tail latency, misses, delivery and actor updates. Preserve recorded active settings including worker use. A larger World number can coincide with worse motion.
* **Before a player trial**, restore a clean build without switches, screen grabs or test toggles. Compare the physical headset with the same native landmarks, action, pose, eye scale and presentation route. Mark a missing check open. Preserve room to return immediately to the previous verified package.
