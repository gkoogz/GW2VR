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
The header is `window-shapes-v2`. F records give sequence, local tick in
ms, draw count, overflow count and whether the matching end callback ran.
Inspect only complete frames with no overflow and exactly that many D
records. The end record gives the last sequence and pending flag. No
names, pixels, text, pointer values or inputs are serialized.

In version 2 each F has an M record before its D rows. It gives the
target token, width, height and DXGI format at both callbacks, in that
order. Unknown targets use zeros. The same tokens apply on D rows.

D fields in paint order are the draw kind, draw count, vertex stride,
vertex buffer token, VS and PS constant sizes in bytes, pixel shader
token, texture width, height, DXGI format and token, target token, width,
height, scissor count, blend code, four integer scissor edges, vertex
constants at float slots 0 through 23 and 32 35 37 39 40 41, then
viewport x y width height and the signed first index and base vertex
for kind 3 (both −1 otherwise). Version 1 omits M, first and base, and
only has slots 0 3 5 7 16 19 21 23 32 35 37 39 40 41. It cannot
distinguish rotated borders. Tokens are equality hints in this interval.
Unavailable, nonfinite or out-of-range constants are serialized as zeros.
Do not use them to prove that an unread matrix is an identity.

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
