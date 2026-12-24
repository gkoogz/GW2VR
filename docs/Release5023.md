# 0.9.50.23 · Scenery through turns and steadier resolution

This build has passed software tests only. It has not been played in a headset yet.

## Scenery that dropped out during a turn

GW2 bakes most scenery into world coordinates. The per-object catalog from 0.9.49.5 needs an object position, so it never accepted any of it. A 34 minute Steam Frame session logged zero candidates. The separate still-surface tracker did recognise this scenery, but lost it in two ways.

* A surface that disappeared and came back received a new identity, so earlier copies no longer matched. An exact matrix match now keeps the identity.
* A surface first seen after the last wide saved view had no copy at all. Up to four narrow views, each at most 1.6 seconds old, now fill those gaps. They only use memory left over by the wide views and are capped at 256 draws and 600,000 indices.

A new level of detail at the same placement retires the old one, so the two are not drawn over each other. Characters, moving parts, streamed meshes and gear near the player stay excluded as before.

### Replay of recorded sessions

Six recordings of live GW2 with simulated head motion were replayed through a model of both rule sets. Coverage is the share of still, uniquely shaped surfaces missing from the current capture, and last seen under 1.6 seconds ago, that a saved view could supply.

| Recording | Before | After |
| --- | ---: | ---: |
| W10 | 54% | 83% |
| W9 | 52% | 87% |
| W4 | 50% | 88% |
| frame97b | 2% | 71% |
| frame98 | 6% | 83% |
| frame109 | 9% | 78% |

The model leaves out the memory, draw and level of detail limits. It cannot show how the result looks. Scenery the game has never sent still cannot be drawn.

## World resolution

The adaptive control lowered the world size after two slow pairs and needed ten clean ones in a row to raise it. Isolated spikes held it at the floor. In that session 160 of the 169 windows at the floor had an average GPU time inside the budget. It now judges the typical recent pair. Two pairs at more than twice the budget still cut the size at once.

This lets the GPU use more of its budget. On a PC that runs hot, lower **Eye resolution** and use GW2's frame limiter.

## Checks

`SceneryHistory` drops world space scenery twice within one small turn and compares both eyes with a full render. The 0.9.50.22 logic fails it. `Registration` covers identity, level of detail and shared origins. `EyeResolution` covers isolated slow pairs. Its marginal load case now alternates fast and slow pairs, because the old single slow sample described the fault.

In a session log, compare **Wide views stable, absent, replayed** and **Stereo targets** with an earlier build.
