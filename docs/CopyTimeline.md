# How much GPU time goes into collecting constants?

In the test host, add `copytime-NN` to a numbered worker run. Use
`doublecb-NN` instead for a deliberately redundant command after every
successful constant-page copy. Each replica goes into an independent
staging buffer with the same description and offset. It is never mapped,
bound or passed to the renderer. Standalone fallback copies are counted
separately and left alone. The trial never changes what Map returns to GW2.
The released player has neither the recorder nor the extra copies.

`tools/CopyTiming.py copytime-01.tsv ...` requires the matching pace files.
Each recording adds at most 2 MiB of local timing data. Analysis uses
seconds 10–26. Each picture is tagged by its actual full-scene vertex
work or, without that, by animation sampling. A picture in the second
group can still gather preliminary surface normals for a possible
late start. The player and display continue normally.

Subtract the union of the stereo worker and display spans from each
game picture's GPU interval. GPU timestamps measure elapsed time.
Scheduling and waiting inside a span can inflate a measurement. Concurrent
work counts toward VR first. The three columns must not be added together.
A missing channel, incomplete replica, timing gap, mixed trial, file
overflow or inconsistent clock origins invalidate comparison.

## Six stationary passes in the Wizard’s Tower

Fixed Mode with simulated 80 Hz head turns at 1821 square per eye. The
camera distance changed between passes 3 and 4. Passes 4–6 used the same
15.198 m target and original animation route.

| Pass | Page commands | Full pictures | Full median ms | Other median ms | Game ms/s | VR ms/s | New pairs/s |
|---|---|---:|---:|---:|---:|---:|---:|
| 4 | Regular | 461 | 6.580 | 4.891 | 224.1 | 738.6 | 35.97 |
| 5 | Twice | 484 | 7.289 | 5.501 | 247.7 | 716.5 | 37.24 |
| 6 | Regular | 461 | 6.683 | 4.700 | 231.3 | 732.2 | 36.72 |

The 1,360,139 extra copies raised the full-picture median by 0.66 ms
against the midpoint of the controls. There was no corresponding
decrease in stereo throughput. The scene included other players and
the workload varied. This bounds expectations for this particular
experiment. It cannot measure the exact cost of removing the first
copy or predict a different map.

Across all six passes there were 8,235,546 original page copies. The
census of normal, world vertex and material inputs covered 8,072,109.
Zero of those inputs were immutable and none aliased another observed
binding in the same draw. The remaining 163,437 copies came from the
animation observer. Seeing a dynamic buffer again at the next draw
does not establish that its contents are unchanged.

The larger opportunity in this session was the stereo worker, whose
spans alone covered 697–726 ms per second. Keep the original transfer
semantics. This result gives no reason to intercept the game's writes.
