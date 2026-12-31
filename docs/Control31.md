# Controller projection and timing review · 0.9.51.31

The fallback is the [0.9.51.30 player](Control30.md) at ea4a000.
Keep its live playtest separate from this work. No controller events or
captures are injected into the session. These are checks of a new candidate.

## Pointer checks

Use the Q-029 decision recorded in Control30. The production transform
had zero error at the controlled HUD centre and 1.30 m transverse error
on the plane at 10 m. Depth input and actual UI hits already refer to
a point in the original picture. Apply a different origin only when
continuing into the True VR world. Test the display and click with the
same tracking epoch. A drop of tracking must leave the unshifted rig
available immediately. A new hand at the same pixel must retire an old
presented hit. Test loading-screen motion after the mouse takes over,
a held trigger, re-entry, the existing keyboard placement action and a
runtime that implements no controller extensions.

## Q-002 · Timings with a changing display period

The owner session had adjacent reports at 11.11 ms and multiples thereof
with the same world and eye sizes. PlaytestTiming excludes the large
period jumps when it builds stable sections. Those omissions can hide
poor delivery. Preserve its strict output and add a separate account
of all otherwise valid paired records around a period change. Hold
phase, foreground, render state, pause status and dimensions constant.
Reject missing or decreasing counters, broken time order, a pixel count
inconsistent with the selected eyes and changes in geometry size.
Keep observations with changing periods apart from stable ones.
Show raw denominators and durations. Verify stable slices against the
existing tool. A mismatched same-size stable result must be explained.

Use only an existing prefix of the ordinary session log. Stop after
explaining any loss of coverage and comparing accepted intervals to
the span, requested interval, age and new-scene counters. These are
snapshot costs alongside interval counters. Geometry IDs are insufficient.
Do not compare unmatched worlds as if they were the same benchmark,
attribute the change to the profile, change the installed settings
or train a new scheduling rule on this one session.

## What changed for the controller

The panel still gives the logical mouse coordinate. In True VR the
rendering and input paths also need the physical hand that reached it.
They read a copy of the same tracking epoch, translate the ray origin
from the midpoint between the eyes to the tracked hand, then rotate that
displacement into the seated world once. Use the relative position to
avoid counting lean twice. The UI still receives the original logical
pixel. Depth selects the source picture pixel and has no second world
camera. Moving the mouse immediately restores the unshifted pick.

The trigger keeps its original game contact while down. A held button
can refresh the tracking time without dragging the click target. A new
hand on the same pixel invalidates the old hit. Loss of input, a new
tracking epoch or a physical mouse movement invalidates the hand.
On the character and loading screens, the ray follows the shared logical
pointer on handoff even when the system cursor is elsewhere. OpenXR
bindings are offered before starting the session. Pose and click actions
are still read only when focused. Mouse shows which hand is active and
warns about an unbound trigger when the runtime reports aim only.

The same analytical case now has zero transverse error to six decimal
places. The independent 3840 × 2160 sweep covers 15,552 in-bounds world
aims. Its largest geometric difference before client rounding was
0.000811 pixel. The UI sweep covers 3,240 contacts with varied curves,
tilt and aspect. A hidden window received the mapped game move, press
and release, then the unshifted coordinates when a UI panel covered the
same spot. A physical controller can still encounter inaccurate depth,
an out-of-frame target, tracking error or rejected native input. Test
those separately. No live hand clicks are inferred from a binding file.

The [continuous handoff trial](ControllerSequence31.md) subsequently
joined the synthetic OpenXR action, beam, selection and hidden input
window in one sequence. It covers mouse interruption with the trigger
held, focus return and a rejected submission on both hands. Its checks
use the same player code as this candidate.

## Q-030 · What the .30 session showed

The original report and its stable segments are unchanged. The additional
command below retains marked, changing-period observations. It requires
paired monotonic counters at the same world and eye sizes and excludes
known focus changes. The .31 log adds the count of menu and travel
pairs. With those counters the new report excludes intervals containing
staged pictures even when both endpoints are in the world. Earlier logs
can only use the recorded phase and mode changes for that check.

```
python -B tools/PlaytestTiming.py --cadence <ordinary-log>
python -B tools/PlaytestTiming.py --segments <ordinary-log>
```

One foreground .30 playtest used True VR Fixed with the head worker,
3036 × 3036 per eye, Everyday scenery, one capture slot and adaptive
detail. The analysis ends at the switch to Depth. Rates use the sum
of each counter divided by the sum of observed time. Age uses the
sum of age divided by the number of presented world views.

| Reported period at endpoints | Intervals | Seconds | Presented pairs | Fresh renders | Distinct scenes | Pairs/s | Scenes/s | Mean age |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Same | 29 | 290.110 | 24,027 | 4,498 | 4,435 | 82.82 | 15.29 | 183.50 ms |
| Different | 12 | 120.047 | 6,536 | 1,285 | 1,226 | 54.45 | 10.21 | 265.86 ms |

All 6,536 views in the second group used the strongest work reduction.
The median of sampled requested interval divided by measured span was
2.05 in the first group and 2.21 in the second. These are end samples.
One steady 160.031 s stretch delivered 89.10 pairs and 17.08 scenes per
second. Another 30 s with three changes delivered 49.57 and 9.13.
The same source bytes produced the identical strict output on both
readers. The extra intervals show the risk of studying only stable
sections. The later Depth session recorded a stretch around 90 pairs
per second at the same eye size. Its scene, head motion and workload
were uncontrolled. The pair counter cannot tell how many distinct game
worlds reached Depth, or what the player saw.

Before changing pacing, measure whether otherwise useful, completed
worlds wait for admission or whether their work itself blocks timely
head frames. Compare the same scene, movement, eye dimensions and load.
Use actual submit and completion times, age and missing views. Reject
increased head misses, older pictures, or worse geometry or cursor
agreement. Keep [the earlier pressure result](HeadsetPressure27.md)
in scope. This session provides no reason to relax a safeguard.
