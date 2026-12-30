# Work that does not need an eye pose

A new game picture brings a source view, a fresh scene and the light
used to shade both eyes. The original renderer redraws the materials and
source depth once, in the source camera, after choosing the first eye.
A repeat of a previous picture can skip the source draw. The question
is whether we can start it during the previous pair's GPU time.

Only the motion host contains this trial. A builder returns a private
mesh and references to the captured resources. When the previous stereo
pair is sealed and still in flight, the consumer may look at a completed
builder. It cannot consume the result, touch the next eye position,
request a second builder or publish a new picture. Exceptions and empty
results take their normal route. Skipping the trial never waits for a
builder.

An eligible packet has a complete surface and opaque view. Draw only
its own geometry with the game's projection into a private material
target. Match the actual builder, packet, frame, generation, map,
capture time, dimensions, lens, neutral intensity, output format and
requested surface normals again at the original draw. A later scene
cannot reuse the token, even if GW2 or the allocator reused the pointer.
A request to match light can contain the viewer position. All adjustment
of that light stays at the actual pair boundary, as do camera alignment,
both eye poses and player animation.

Use `provefirst` only to test the order. The verifier copies the early
material and depth just before reuse would have happened. Draw the
original reference as usual and then copy that result. Compare rows in
staging storage without blocking on busy resources. For D32 plus S8
compare all 32 bits of depth and all eight of the label, excluding
unused padding. Compare all four bytes of material and normals.
Do not assume that issuing a comparison means the samples have retired.
At most one comparison can be pending and the tester never saves an
image. `scenefirst` is a separate timing trial, with no comparison or
readback. All game and image settings are unchanged.

## Material check

Run 51 used a stationary character in the Wizard's Tower, a simulated
80 Hz display, 1821 px per eye and a moving head. Two proof takes
produced 41 completed comparisons each. The early draw was submitted
13.78 and 14.10 ms before the regular callback, on average. This is
potential overlap, not a time saving. There were 53,023 and 26,850
different material pixels in 135,957,681 pixels per take. No depth or
label differences were recorded. Neither take had a separate normals
plane. Do not substitute the early draw on this evidence.

## A change in surface eligibility

A separated view includes materials that contribute light before the
lighting comparison. The builder has not enabled those surfaces yet.
In `provesurface`, allow them only during the early reference draw.
Restore the prior flag immediately. Do not enable interval effects.
Validate the real flag before accepting a result. If the packet is
combined or the flag differs at use, replay it in the ordinary order.

Run 52 interleaved two control draws at the normal boundary
(`provenow`), the corrected early version, the original early version,
then the corrected and control versions again, at the same settings.
Run `python -B tools/ReferenceTiming.py` with the individual timing
files. It returns a failure on the intentionally different take.

| Take | Mode | Complete frames | Lead ms | Different color pixels |
| --- | --- | ---: | ---: | ---: |
| 01 | provenow | 42 | 0 | 0 |
| 02 | provesurface | 41 | 14.04 | 0 |
| 03 | provefirst | 41 | 13.44 | 28,897 |
| 04 | provesurface | 40 | 12.21 | 0 |
| 05 | provenow | 42 | 0 | 0 |

The corrected early draw matched 268,599,321 pixels in color, depth
and labels. The normal-boundary controls matched as well. There was no
separate normal plane, so this does not validate that case. Lead measures
how much earlier the CPU finished submission, and supplies no evidence
of GPU savings on its own.

## Run 53

Two ordinary takes bracketed four `scenefirst` takes. All had fixed
pixels, `actors`, `copytime`, the 80 Hz pan and the ordinary handoff
schedule to isolate reference timing. Of 2,574 early draws issued, all
were reused. The simulation kept both eyes at 1,821 square. The worker
still paid for a separate full-size copy at the start of measurement.

Over seconds 10–26, average submission was 10.01 vs 9.50 ms. Time from
submission until the worker observed GPU completion was 19.10 vs 19.00
ms. Of 64 trial seconds, 62 met the workload criteria in both draw count
and transfer size, adjacent capture and poses. New pairs/s went from
33.44 to 33.84, new scenes/s from 28.05 to 28.28 and game frames/s from
35.93 to 35.71. Queue time fell from 9.81 to 8.60 ms. Pair gap p95
moved from 40.53 to 38.87 ms. The same control second can match several
trial seconds. This small change needs replication with the selected
handoff schedule. Keep it in the motion host.
