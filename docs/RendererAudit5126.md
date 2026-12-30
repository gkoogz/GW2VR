# Independent GW2VR review, 0.9.51.26

The independent reviewer read `3cfba08`. This report separates those findings from the reproductions and additional checks performed during integration. The review covered standalone input, shared stereo images, headset lifecycle, desktop panes, settings, scheduling, distribution and packaging. It did not inspect every material in the game.

## Player-facing failures

| Finding in the reviewed code | Change and regression check |
| --- | --- |
| A temporary screen session could turn a saved 90% eye scale into 65% on reload. | `e1685b9` moved the cap to migration of old positional profiles. `LabSavedScreen` reproduced the loss before the change. The current keyed file and backup preserve the scale. Legacy loading is still covered. |
| A window thread could append text or wheel input while the render thread read and cleared ImGui input. Escape could close a menu during its draw. | `3d3ce4a` queues bounded input and menu closes for a frame boundary. The original owner still gets the button release. A two-thread test stops inside a frame and injects events. It failed before the change. It now checks fast clicks, text, wheel, focus loss and game drag ownership. |
| Smooth head motion could run out of all three world slots if an eye completion query failed or the map hid the world while the marker ring was full. | `2b78486` records the last use of each slot and submits a missing marker even if drawing has stopped. An error or two seconds without progress takes the existing direct stereo fallback. `HeadPace` covers saturation, hidden draws, timeouts and early reuse. `HeadThreadSoftware` injects failure and checks fallback. |
| A failed worker could leave shared textures open until the end of VR. | The same change releases shared views, queries and warp resources after worker shutdown. The failure test checks that no worker views remain while the session is still open. Six 2048-square views with color and depth represent 144 MiB, or 192 MiB with the additional solid depth. This illustrates payload size. Actual driver residency depends on usage. |
| A delayed Alt+Tab helper could clear input ownership in the next session. | `4d8f789` reserves shared pane state until the last retiring helper finishes. A new room retries without blocking VR. `PaneKeys` reproduced the overlapping ownership and now tests the delayed exit. A permanently stuck helper can still delay desktop access. |
| A headset scan could miss a stop or a rapid pause and resume, delaying shutdown by the three-second scan interval. | `7046f53` rechecks the request revision after scanning. `Ux` holds a scan open while changing state. `Bridge` checks one OpenXR extension enumeration per startup, shared by setup, visibility and status. |
| The renderer could read different edge smoothing and retained scenery settings for the two eyes. | `a2edac3` latches one quality snapshot for the pair. `EyeResolution`, `HistoryBounds` and software stereo tests cover the policy. [Strong](Interface.md) keeps the wider worker image for subsequent head turns. The menu describes when corner cropping applies. |

Two extra input cases surfaced during integration. A tap could start and finish before the next frame, so a text field would miss it. `058b933` preserves short editing taps and repeat presses, cancels on focus loss and leaves game keys on their original route. `0521d91` removes a list allocation during window message dispatch. A callback removed and registered again in the same dispatch now waits for the next message. The tests reproduced both failures before the changes.

## Work and timing

A combined regression run caught a world completion timeout during a switch to Depth Mode. In a separate deterministic fault test, omitting a flush once produced the same timeout. `85d6752` explicitly flushes commands once after 100 ms of pending work. The worker still requires completion proof and keeps the two-second deadline. Three runs of the software renderer each needed a single additional flush and completed the mode switches, error recovery, and restart checks. The original timeout did not record whether the driver had received the commands.

[WorldInbox](../src/WorldInbox.h) replaces one heap allocation per headset request with three fixed CPU slots. The render worker owns the request it is reading. The producer can replace a pending pose without overwriting that request. Publication and the check before sleeping use the same lock. GPU polling and new-pair deadlines stay short. Only the idle watchdog moves to 50 ms. `HeadPace` exercises a post just before waiting, commands, shutdown and a 100,000-request burst. The number of stereo pairs allowed on the GPU is unchanged.

The `HeadPaceTests --idle` check (`dc10e64`) measures only the wait and wake mechanism. In three runs on Windows 10, 1 and 4 ms waits produced 63.28–63.98 idle wakeups per second. A 50 ms wait produced 15.86–16.03. Each run then posted 128 requests with a 2 ms delay to give the reader time to block. The 95th percentile from post to receipt was 0.0106–0.0133 ms and the maximum was 0.0490 ms. No post needed the idle timeout. These values depend on Windows timer settings. They exclude rendering and headset delivery.

Three related findings were verified separately.

* Normal shading (`003ee5b`) could lose the authored normal when a constant buffer was still busy on the GPU. `DrawBatch` injects temporary delays in vertex and pixel data. Retries now keep the same candidates and the original retry bound. This does not identify the cause of every visible shimmer.
* Pair completion (`cea3eb1`) now rejects a result older than the displayed image and handles retirement during submission. The late-order unit case used to fail. The normal player path has one pair in flight. This protects future work that allows more overlap.
* Depth scratch storage (`6ceead2`) allocated 25 grids in a test alternating between two eye sizes. It now allocates two. The test compares the rendered pixels exactly. This saves allocations on asymmetric layouts. Equal eye dimensions already reused one grid.

The optional lighting history used 32-bit scene IDs even though frames use 64 bits. An isolated check of the scheduling function started at 42, 2³² − 1, 2³² and 2³³. With either starting value above the 32-bit limit, both eyes wrote their new lighting in the first pair. Matching the frame ID type in `eac862b` restored the usual left-then-right order. Both eyes still refresh together when an eye misses a scene. This option defaults off. It is unlikely to explain a slowdown in a normal play session.

### Which scheduling change did we keep?

The [quiet hall experiments](PairOverlap.md#scheduling-complete-work-in-a-quiet-scene) separate the earlier player change from a later idea that was rejected. Six additional 30-second runs used the live game, a stationary character, native 2560 × 1440 rendering and simulated head turns at 60% eye resolution. Lowering the thresholds for starting extra work raised the mean fresh pair rate from 49.95 to 50.62/s during seconds 10–26. Across 46 matched windows, distinct scene updates moved from 48.68 to 48.90/s. Displayed scene ID gaps rose from 4 to 12 across the runs and the game supplied fewer source frames. The candidate keeps the existing rule. These comparisons isolate a scheduling choice. They do not measure an overall FPS change from the audit.

## Release checks

With update verification configured, shutdown could wait for a synchronous web request. `ad10c98` cancels the request on the worker and waits for the last callback. Ten [loopback tests](ProMode.md) covered 30 cancellations across a silent peer, partial headers and an incomplete response body. The largest observed interval between cancellation and final cleanup was 32 ms on the test PC. Network and driver behavior can vary. The unconfigured preview starts no update worker.

Before `84531dc`, configuring with `BUILD_TESTING=OFF` could build an installer containing a stand-in renderer. The stand-in refused game folders. The production and test builds now share an explicit renderer target. Missing required components block production packaging. A developer fixture has its own name and no release checksum.

The installer could also accept a different Good Render DLL from the one the host would load. The original packer accepted a file containing arbitrary test text. In `c37781c` the host and packer share one [release hash](../src/host/GoodRenderRelease.cmake). `Installer-render-pin` checks changed, missing and duplicate entries, the approved DLL and a separate nonproduction fixture. The fixture still builds when the approved DLL is absent.

A separate production build with testing disabled passed the setup verifier. [Standalone_runtime](../tests/StandaloneTests.cpp) loads the player DLL through its normal loader path with software D3D11 and a private OpenXR runtime. Both the usual renderer and the separately configured player ran two start/stop cycles in each of two configurations. Each cycle requires four projection pairs before opening Settings, two more while the menu is visible and complete runtime release. The test checks menu pixels, changes a performance option on the second cycle and verifies saved resolution and hotkeys. It skips when Windows could ignore the process-local runtime override. The system OpenXR selection is unchanged.

The old menu preview could miss the requested tab and depict a different resolution policy. In `c710608` the preview uses the player menu and checks the tab and screen bounds. All 58 standard views and 18 additional display-size views passed. These checks can catch a missing tab or a window outside the screen. They cannot establish that every label is legible in a headset.

## Verification and limits

Across the integration runs, 195 distinct CTest cases passed out of 303 registered in the Windows build. All 106 cases in the `offline-vr` set passed. This was a selection, with focused reruns after changes. The separate Python tools suite passed 351 cases with OpenCV available. Comparing the Release player DLL and loader from the two build configurations byte for byte found differences only in the Windows executable timestamps.

The simulated runtime checks loader behavior, submission and shutdown. Its test host has no live GW2 scene. The six game runs used an instrumented build before the last packaging, window input and lighting changes. The next useful checks are restarting VR during a real Alt+Tab window interaction, testing the two display modes on a physical headset, and comparing frame delivery during busy combat. No result here establishes an increase in headset FPS from this audit alone.
