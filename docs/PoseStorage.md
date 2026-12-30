# Reusing memory for moving characters

The experiment recycles capacity for constants and streamed vertices.
Each animation frame still owns both vectors exclusively. A free entry
contains two zero-length vectors. A last release returns at most one
entry, including releases on the stereo thread. A scene reset can leave
a retired pool with the last frames that still reference it. The next
session starts with a new pool.

The pool has eight entries and a combined 32 MiB idle limit per animation
capture. The limit excludes packets still in use. Neither checkout nor
return waits for a busy lock. Ordinary allocation remains available on
every miss. A reused packet still gets new row indices, a new capture
identity and a full write of every byte including alignment padding.

## Standalone check

Build `PoseStorageTests` and run with `--timing`. It keeps three prior
frames live per method. Each packet includes a mixture of sizes, streamed
vertices and 256-byte padded constants. It checks the output on every
iteration outside the clock. It also checks retirement on another thread,
independent lifetimes, the memory limit, rejection rules and repacking.

| Parts | Total bytes | Original µs | Single write µs | Recycled µs |
|---:|---:|---:|---:|---:|
| 12 | 266,784 | 78.4 | 81.6 | 11.0 |
| 40 | 732,192 | 218.7 | 226.7 | 25.2 |
| 90 | 1,594,400 | 290.8 | 292.0 | 54.3 |
| 210 | 3,665,440 | 716.5 | 711.2 | 233.3 |

These are the first observed medians for a synthetic packet including
retirement. The original writes zeros and then copies. Single write
appends the content and zeroes just the padding. Recycling uses the second
write method with retained capacity. The separate single-write arm gives
little reason to expect a gain from changing the copy alone.

## Live comparison

The [second HUD session](HudWork.md#the-launch-point-matters) included
`posepool` in 01, 03, 04 and 06. The other two takes are controls.
The isolated pool take was last. Use `PostTiming.py --details` on the
motion files. These are averages per game post for seconds 10 to 26,
including posts with no capture. Pack and publication cover the full
scene's contribution to its predecessor. Other pose sources also use the
pool and count toward reuse.

| Take | Packet buffers reused | Pack ms | Publish ms | Animate ms |
|---|---:|---:|---:|---:|
| 01 | 967 / 1,002 | 0.101 | 0.088 | 0.649 |
| 02 | — | 0.231 | 0.224 | 0.870 |
| 03 | 1,341 / 1,416 | 0.107 | 0.117 | 0.736 |
| 04 | 1,489 / 1,587 | 0.063 | 0.073 | 0.540 |
| 05 | — | 0.148 | 0.155 | 0.737 |
| 06 | 1,442 / 1,497 | 0.067 | 0.078 | 0.517 |

Work varied. In 05, the requested constant bytes totalled 942 MB. In 06
they totalled 748 MB. Matching 06 against 02 and 05 used 16 of 16 seconds.
Game supply went from 34.91 to 36.42/s and fresh scenes from 28.46 to
28.88/s. Stereo pairs went from 36.36 to 34.90/s and median pair age
from 39.33 to 42.01 ms. **Keep the pool in the test host** until it helps
the complete experience.

The same session split the handoff clock. For take 05 it recorded
0.153 ms preparing normal data, 0.164 ms releasing the stream key,
0.257 ms finishing comparison inputs including normal and shadow
resources, and 0.026 ms sealing material blocks per post. Empty handoffs
and the stream copies each took less than 0.002 ms per post on the
issuing thread. These clocks measure time spent issuing calls. They
cannot establish the GPU cost or isolate contention. The new subclocks
roll up to the same parent fields when reading older files.
