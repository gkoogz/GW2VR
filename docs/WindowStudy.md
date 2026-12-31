# Window draw evidence

Use `Bench.py` with variant `windowstudy`, view `frame:90:60`, an explicit
numeric map and `--strict` in the guarded motion lab. The two arms are
identical. `--repeat` gives four takes. This is a recognition diagnostic,
so neither scoring path accepts it. Never compare its performance.
See [the rapid loop](../reference/RAPID.md) for preflight and restoration.

The local simulator observes interface draws under the before-windows
callback through the matching UI-finished callback. The ordinary player
target does not compile this recorder. The file ceiling per take is 12 MiB
on top of the regular 24 MiB, or 208 MiB including slack for four takes.
The observer samples no more than 136 intervals per take, at least 260 ms
apart. A read that would block defers publication. A final pending frame may
be missing. It cannot be used as evidence that a menu was closed.

Keep the numeric files private. `shapes-NN.tsv` is space-delimited ASCII.
The current header is `window-shapes-v3`. Version 2 remains readable. F records give sequence, local tick in
ms, draw count, overflow count and whether the matching end callback ran.
Inspect only complete frames with no overflow and exactly that many D
records. The end record gives the last sequence and pending flag. No
names, pixels, text, pointer values or inputs are serialized.

From version 2 each F has an M record before its D rows. It gives the
target token, width, height and DXGI format at both callbacks, in that
order. Unknown targets use zeros. The same tokens apply on D rows.

D fields in paint order are the draw kind, draw count, vertex stride,
vertex buffer token, VS and PS constant sizes in bytes, pixel shader
token, texture width, height, DXGI format and token, target token, width,
height, scissor state, blend code, four integer scissor edges, vertex
constants at float slots 0 through 23 and 32 35 37 39 40 41, then
viewport x y width height and the signed first index and base vertex
for kind 3 (both −1 otherwise). Version 1 omits M, first and base, and
only has slots 0 3 5 7 16 19 21 23 32 35 37 39 40 41. It cannot
distinguish rotated borders. Tokens are equality hints in this interval.
Version 3 marks an enabled scissor without one usable rectangle as 2.
It records a zero viewport if the producer has no usable viewport. A
zero-instance draw has count zero. A missing VS word is zero, but an
invalid word has magnitude 100000, outside the accepted open interval.
Version 2 could map a rejected constant to zero and could lose the
distinction between absent scissor and enabled empty scissor. Its
instanced draw counts did not carry zero instances. No replay can
recover those facts. Rounded transforms remain a source of error.

Compare a closed and open control over the same owner. Check the actual
render target, geometry, clips and later painting outside it. Include a
standalone tooltip, a child of a large inventory, nested menus, an edge
near the compass and a dimmed confirmation. Dismiss without accepting,
trading, deleting, casting, changing maps or joining a match. Record
unknowns separately. Repeated draws with identical signatures do not
increase independent UI coverage.

## Safe handoff

An XR stop turns off observation and closes the numeric stream. Only the
game render thread can release the immediate context and the staging
buffer. These references live in the game session, outside the global
observer. A rebuild between window markers cancels its span. A pending
footer bit says the latest block was never collected. It gives no GPU
completion time.

Wait for the matching **Window study retired** record before issuing
another request. A capture-stop message only identifies an earlier state.
The new record follows XR join and producer-side release. Neither record
is a graphics fence. A missing acknowledgment, failed draw, or unexpected
process exit invalidates the trial. Close GW2, call the guarded finish
command with `--partial`, and verify the player files and settings. Never
use existing display queue counts to infer what happened on a different
device. `WindowOwnerTests --warp` exercises the two stop orders, dangling
and canceled draw spans, late callbacks, idempotent close and restart.

## Recheck a panel after a code change

From the repository, with the private lab selected and no active trial,
run `python -B tools/Bench.py windows --lab "$lab" <closed-id> [more-ids]`.
It verifies each closed study, builds the current detector, then feeds
version 2 or 3 draw records to `HudWindowTests --shapes` on standard input.
It needs no game process, headset or D3D device. It writes no new take.
Keep the receipt, raw file hash, detector revision, worktree digest and
executable hash together. Results describe the **current** locator on
those bytes. They do not identify what the older binary decided.

Add `--samples` to list each source tick, status, draw count after
filtering, transform demand, draws ignored at other sizes, recorded
draws, dimmer hint and geometric candidates. The reader reconstructs
the input list from metadata. It calls the source tree's actual locator
but never executes the live D3D hooks, colour tests or readback timing.
A demand above 128 describes the requested transforms, even though
the ordinary player would already have stopped copying them.

* `ok` means the current locator could evaluate a nonempty list. A dash
  means no geometric candidate under that interpretation.
* `empty` means no usable draw on this target. `invalid` means lost
  evidence, an unknown owner or an unfinished window phase. Neither
  establishes a missing panel. Report both counts.
* `unresolved` means the dimmer has no matching decision geometry.
  Suppress the lists beneath it. Treat this as a geometric miss when
  checking a known confirmation. The live colour path might still
  recover it. The observations cannot establish whether that happened.
* `limit` means the transform budget refused a window. `refused`
  means competing owners or rejection by the locator. Count both
  as flat outcomes when checking a known open menu. The recorder
  itself can truncate at 768 draws. A nonzero lost count then makes
  the sample invalid because later draw ownership is unknown. Draws
  at the final target size must share that target. A different binding
  before the first draw alone does not establish a conflict.
* T, R and L stand for tooltip, action list and dropdown. D requires the
  decision frame and a matching full-view dimmer hint. D? marks frame
  geometry without this clue. Only the live tile tests can prove which
  branch applies. A dimmer alone proves no decision.
* Coordinates are client pixels from the top left. The final pending
  sample contributes nothing. The clock is unsigned milliseconds with
  forward wrap and a 260 ms minimum step. A summary includes the largest
  step within each group and over the whole take. A panel present in
  every sample may still have disappeared between observations.

Use `python -B tools/TestWindowReplay.py path/to/HudWindowTests.exe` to
exercise the compiled reader against synthetic binary and malformed
records. Run `python -B -m unittest TestBench` from tools for the envelope,
ownership and receipt checks. A changed reader, source change, malformed
row, incomplete take or trailing bytes withhold the combined verdict.
A result cannot prove colour coverage, visible text, click registration,
stereo contact or delivery to a wearer.

The production dialog path additionally needs a separately retained
window page, a full-screen dimmer accepted on that page, current late
ink and a closed frame with a decision button. Its decorative allowance
is three bevel widths, clipped to the backing. No translated label,
item ID, game position or absolute screen coordinate selects a menu.

## A dark window can still own the front surface

Reproduction in `HudTests --warp` uses one tooltip on a patterned map
and on a black map. Only the map changes. On the latter, the black fill
stops contributing to the late-window pixel count. The visible button,
rim and two lettering strokes change 1,680 of 14,336 pixels, below the
usual one-fifth test. That made the whole tooltip go flat.

The follow-up candidate to player Z keeps the dense rule. When its
density or quadrant test fails, the same picture can establish a
sparse painted frame. It needs transformed edges, per-pixel tile counts,
a nonmodal body and at least eight tiles per axis. Each of the four
noncorner runs needs three quarters of its tiles with at least three
changed pixels apiece. The perimeter uses the tiles touching the frame.
Using only fully enclosed tiles lost a one-pixel edge on a one-pixel
translation. A two-tile inset keeps the interior check independent.
Only interior tiles with at least three changed pixels count. Require
floor(interior tiles / 10), clamped to 2 through 8 and distributed over
at least two rows and two columns. A short left-aligned caption need
not extend across its entire background. The four-sided test already
checks the other side. Requiring fully enclosed tiles in all quadrants
even in this path lost 406 of 1,920 fractional placements.

This exception does not relax clip-only placements, the compatibility
grid, a decision prompt or a missing window. It uses neither prior
frames nor a timer. Occlusion and front-pixel contact still apply.
`HudWindowTests --warp` shifts two kinds of window through all 16 grid
phases and checks sparse, missing and incomplete controls. A second
test sweeps five fractional sizes at 64 half-pixel positions, three rim
widths and two label lengths. The negative controls use a one-pixel
line. A sufficiently thick rim on a small panel can itself exceed the
ordinary coverage threshold. The two eye
marks in `HudTests` measure the panel and map independently.

These are synthetic cases. Colour differences can also belong to the
parent window. A decorative panel with the same geometry and paint as
a final tooltip remains ambiguous. A shape recording alone cannot
resolve that. Keep the four-region overflow fail-closed until complete
ownership of a larger stack can be represented in both eyes and input.

## Ordinary player counters

Use `python -B tools/MeasureMenus.py <add-on-folder>` to follow the
three retained logs. A rotation at 5 MiB can split a single snapshot.
Alternatively supply specific logs in chronological order. An optional
`--intervals` list describes deltas between adjacent matched reports
8–13 s apart from the same section with positive decoded counts.
Do not divide a classified count by the headset rate to infer how long
a prompt was visible. Even the rate of prepared HUDs can vary within
one interval. The reader
resets at the latest standalone launch, including a launch without a
headset. A prior study with the same version string is never a substitute.
Zero reports means no complete pair of messages has arrived. The last
partial line in an active log is ignored. The reader emits no UI text,
paths, scene identifiers, coordinates or wall-clock timestamps.

* Groups separate stops, falling counters, changes in counter format,
  game phases, render states and stereo activations. The latest split
  reason is in `boundary`. A split marks an observation boundary. A scale
  or mode change can keep previous counts even when a new group starts.
  First and last values are snapshots. Do not add snapshots or infer an
  event count from them. A reset between messages can go undetected.
* `modal` counts the broad screen decision. `prompt` requires a surface
  with relief while modal. `menu` counts nonmodal HUD pictures with
  relief. One opening can account for hundreds of pictures. The counters
  describe decoded frames and cannot establish continuous display.
* `deferred` counts read attempts that were still busy. A missing field
  is null. `clicks` is the most recent separate gesture report in the
  launch. It is not a click-by-click record or a match to a given image.
* Collecting an observation requires the HUD enabled and the reporting
  path to run. The normal cadence is over ten seconds. An interaction
  near shutdown can be absent. Ask what the wearer actually saw.
* `holds` is the last available release report for split right turns.
  It distinguishes press origins on the interface and in the world,
  with motion and tap counts kept separate. A session with many turns
  in the world can have no interface presses in this path. An absent
  report is null. Short taps, another input path or a late release can
  escape this report. It cannot identify an item or confirm a selection.

## Distinguishing a flat dialog from an unobserved one

The installed 0.9.51.27 counters describe decoded layout rectangles. In a
regular headset playtest a pre-travel snapshot had 10 modal pictures and
9 with a raised rectangle. That is a discrepancy in preparatory work.
No single picture, click, popup type or amount of visible flicker can
be inferred. Do not treat those frames as ten different decisions.

Later builds of this source count only regions surviving the common HUD
profile. A recognized rectangle can have no window page, or start above
its retained rows. Neither a flat region nor a region with no valid page
contributes. The host still cannot observe an individual eye's perception.

The optional `Dialog depth.` line in the ordinary aggregate report follows
`HUD depth.` when the current HUD has registered modal pictures or
a matching decision frame without a veil.
`MeasureMenus.py` keeps `proof` for the last matched pair in a group.
It rejects inconsistent totals, reordered messages and stale timestamps.
Older builds supply null. No extra copies or input hooks are required.

* `byShape` means a complete late decision frame and button passed.
  `byTiles` counts surviving tile bounds without that refinement.
  Their sum must equal `prompt`.
* Of the remaining modal pictures, `primary` denotes the earlier page.
  A late prompt can lack a consumable window list (`missing`), the
  necessary page or tile data (`page`), a complete frame and controls
  (`shape`), available panel bounds (`bounds`), or sufficient current
  paint (`ink`). A full-screen veil is insufficient by itself.
* `dropped` counts raised to flat transitions on consecutive decoded
  modal source sequences from one generation. `oneFrame` counts a
  return to raised on the very next sequence. These are subsets, not
  additional pictures. A skipped sequence, generation change or
  nonmodal breaks adjacency. Adjacent modal pictures can still
  represent different prompts. These counts cannot identify the user
  action, nor whether an eye saw the intermediate picture.

A synthetic test with a fixed late decision frame and an admitted modal
passes with 4 changed pixels per 4 × 4 tile and stays flat at 3. This
brackets the existing 20% test and does not establish which test rejected
any particular game frame. The experiment retains the same input and
render rules. Never invent a raised surface on a following picture.

## Checking the veil independently

Q-021, IF-012. In the follow-up candidate, a complete decision frame
and button can be counted even when the tile detector did not recognize
the dimmer. This second reading never changes input, adds a graphic,
or reuses an earlier rectangle. It inspects the same late transforms,
once per list with sufficient matrices. It needs no additional device
queries. Use the counters only on the build that reports them.

* `listed` counts available late lists among all prepared HUDs.
  `dimmedShape` and `plainShape` count qualifying frame geometry
  with and without modal detection, before page, bounds and ink tests.
  The second can identify disagreement, including a brief transition.
  It does not prove a missed confirmation. A new family without these
  frame pieces, an occluded panel or a lost list can elude both counts.
* Of the flat dimmed pictures, `flatEntry` immediately follows a known
  nonmodal source picture and `flatUnknown` lacks an adjacent predecessor
  in the same generation. The remainder followed a dimmed picture.
  `dropped` is a subset of that remainder. No counter identifies the
  user or the menu. The wearer remains the authority on visual comfort.
* Z has none of these detail fields. Do not backfill missing evidence
  with zeroes. A full-frame veil, an accepted rectangle and a rendered
  eye are three different observations.
