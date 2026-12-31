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
