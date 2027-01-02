# Q-033 · Why can Ctrl+O appear only on the monitor?

BOOT-05 and ENV-14 distinguish a Nexus-hosted add-on from the standalone
GW2VR player. The standalone host has its own ImGui context, chosen before
its render callbacks. Addon::showMenus submits the draw data of that
context to MenuCapture. A second program in the same game process can
have another context and present to the same monitor. World colour is
copied before this UI and the VR path can also use a separated game HUD.
A visible monitor menu therefore does not establish that its commands
reached the VR menu capture. Ctrl+O was confirmed visible on the monitor
during the G31 playtest. The GW2VR panel has a separate binding.

## Decision before the check

Use two independent ImGui contexts with two D3D11 software devices.
Render only a synthetic options window in the second context. Require an
empty first feed with the standalone source, correct coverage with an
explicit synchronous draw from the second source, no stale overlay on
close, no changes to the caller's active context and no loss of the first
feed when both windows exist. Stop on device or context mismatch. Keep
this check independent of a live Nexus installation. Never enable two
copies of the VR renderer as a workaround.

The SDK exposes a GUI post-render callback and an ImGui context. A
separate compatible contributor could render to its own transparent
surface there. The experiment below can establish that the consumer
works with a distinct producer. It cannot establish Nexus callback timing,
ABI compatibility, load order, game-window input ownership or unloading.
Do not keep borrowed lists or textures after the callback, use global
context switching in the player, or assume the monitor's final image can
be safely differenced to recover arbitrary overlay alpha. A real bridge
would need explicit versioning, independent source lifetime, active-panel
and hit-test ordering, clipping, reset on device or map change and
opt-in installation. Keep G31 as the rollback for the player.

## Observed with StageTests, G32

The first feed was empty with only the second window open. Supplying the
second source independently reached the consumer with transparent bounds.
Two nonempty feeds used distinct image resources. Closing the second left
the first visible. The existing exact-alpha, text, clipping, resize and
D3D state checks passed too. This explains why the older single-context
test could pass while a second application's window remained invisible.

No live third-party integration ships in this change. There is no need
to change keybindings, restart the headset or re-enable an older add-on
copy to test this distinction. Keep the two-context fixture when adding
an actual integration.

## AW1 decision before testing · external menus in ordinary play

An ArcDPS meter was reported visible on the monitor during gameplay and
in VR only over the map. No continuously visible Nexus menu was reported.
G32 establishes a missing producer, not the game-specific draw order.
G44 still exports the current ImGui context. Its map path includes a
later picture than ordinary split-HUD gameplay. The open question is
whether a compatible group of indexed draws reaches the actual client
target after UI_FINISHED and before the standalone host starts.

* Use a separate simulator target. Compare the second context's original
  transparent ImGui sheet with a reconstruction from D3D11 inputs, on
  two software devices. Require exact pixel coverage, correct clipping,
  both stereo placements, preserved local windows and an immediate close.
  Reject wrong surfaces, unsupported state, oversized streams and missing
  boundaries. Check that a deferred native panel never includes a second
  copy. No foreign callback, executable lookup or pixel subtraction.
* If later authorized, measure stationary 60% Depth with split HUD, first
  with just the meters, then with Nexus open and closed. Compare accepted
  draws, extra window publications and both eye paths. Recheck H, inventory
  and M. An accepted draw cannot identify an add-on or prove what its
  window looked like. Stop on a missing HUD, duplicate panel, reset,
  unexplained load, wrong resolution or incomplete observation.
* The player stays on G44. Stage outside the game, no launch or swap.
  Before any future run verify storage, backups, player hash and settings.
  Restore those exact files after exit even if the experiment fails.
  No game pixels, strings, names, inputs or meter values in the study log.

## AW1 staged result · no live confirmation

The saved pre-fix map trace has 13 repeated groups in which one
full-client read was followed by 20-byte vertex streams sampling a
512 by 128 RGBA image and a 64 by 64 RGBA image. A grouped row records
repetitions, not glyphs. Target dimensions and stride are useful clues.
They cannot identify ArcDPS, Nexus, their load order or colour coverage.
The later successful map study ends at the completed map stack so its
lack of that tail is inconclusive.

The optional `GW2VRWindowStudy` target observes the existing indexed
draw path between ordinary UI completion and the host pre-render event.
It checks the immediate context, buffer format and ranges, the current
back-buffer identity, blend, raster state, scissor, transform, sampler and
atlas. A disabled depth test may have a depth view bound. The source
texture must be ordinary RGBA or BGRA without render-target, shared or
array bindings. These rules can reject a legitimate add-on, and a
different overlay using the same conventions could qualify. No producer
is identified from a texture size.

Compatible commands use GPU-only snapshots of the vertex/index buffers
and the original 64-byte projection, bounded to 8 packets, 16 MiB of
geometry and 512 commands per sheet. The original texture and sampler
are referenced only through that same post. Use the owned menu shaders,
one transparent feed and local settings on top. An optional deferred
Hero or inventory panel has one extra pre-overlay image of at most
64 MiB. If this copy fails, retain the original native HUD. Skip the
supplement on an incomplete batch or a missing checkpoint. No second
pass over the map. This route changes neither input ownership nor the
mouse cursor.

The two-device software test used a second ImGui context with the real
DX11 backend. Its isolated meter matched the direct reference at all
960 by 540 pixels, including 28,800 covered pixels. The first attempt
misplaced a viewport at (-327, 153). Reusing the producer's transform
restored exact coverage. The test also exercised an overlapping local
panel, closure under the 24 ms refresh interval, writer contention,
clipping, reused dynamic buffers, mismatched surfaces, over-budget input,
the map transition and both eyes. Only synthetic fixtures use readback.

### Reproduce without touching the game

Build `ExternalMenuTests` and run the CTests `ExternalMenus` and
`ExternalMenuStage`. The former checks the independent producer. The
latter repeats the ordinary panel and menu tests with the study enabled.
Also run `python -B tests/test_window_study.py`. Keep `Stage` and
`ScaledMapStereo` as unmodified-path controls.

### Later live comparison

The study is excluded from Setup. It uses the same guarded one-use
start as the map test with a different output name, `windows-study.txt`.
Only run after permission. Use the storage checks in
[RecordingStorage](RecordingStorage.md) and preserve the installed
player, settings and earlier evidence. Leave the character stationary
with the meter visible, open and close Nexus separately, then check
the Hero panel, inventory and map. Record the timing of these intervals.
Automatic stop occurs on a later host tick after five minutes or a log
failure. Close the game normally and verify restoration before play.

Use `python -B tools/ReadWindowStudy.py FILE --start 10 --end 20` with
seconds relative to the first sample. Compare separate intervals.

| Observation | Next check |
|---|---|
| No ordinary frames or indexed draws | Check the UI checkpoint and presentation order before changing formats. |
| Packed streams with no output | Check the presentation surface, index range and topology. |
| Output without matches | Compare blend, raster, matrix and atlas gates in order. |
| Matches with no publication | Inspect admission limits, missing pre-render and busy feed counts. |
| Publications with local-only eye draws | Check split HUD selection, reader revision, shared image and timing. |
| Matching revision in both eyes | Verify actual meter identity, alpha, occlusion and clicks in the headset. |

A revision match is conservative. If the writer advances before either
eye draws, that pair is omitted. Counter samples are independent across
threads. Consecutive reporting intervals are not evidence that every
display frame contained a menu. No input or performance claim follows
from the software check.
