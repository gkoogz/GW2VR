# Delivering new game scenes to both eyes

The display can turn an older stereo picture many times without advancing
an animation. Count new game frames, new scenes first presented, and new
stereo pairs separately. For freshness, also time the first appearance of
each scene. All experiments here used the local motion simulator.

## Two opportunities

The game sometimes finishes using one of the two capture slots between
the ordinary frame decision and the first eligible depth draw. The
`second` experiment credits a start at that draw to the right frame and
checks once more for a vacant slot. It requires a settled two-slot capture,
adjacent frames, the ordinary memory check, and single-threaded ordered
surfaces. It respects late deferral, failed camera retries, map transitions,
scanning and the start of a new calibration. Never evict an undisplayed
scene. Recheck the memory budget at the start of each new session.

With `prep`, a private worker can index immutable data during texture
import. The world thread owns the device context and commits the actual
build only after successful import. A rejected import breaks its promise.
An unfinished job prevents another early start. An allocation failure
or failed preparation falls back to the ordinary build. These switches
are private to the measurement host.

## First game comparison

Six 30-second runs in one stationary scene with a moving simulated headset,
1,821 pixels square per eye at 80 Hz. The common renderer used `shade
layout gain4 witnessplain supply`. The active section below spans seconds
10 to 26. Rates are observations per second.

| Run | Additional switches | Game frames | New scenes | Stereo pairs |
|---|---|---:|---:|---:|
| 1 | None | 33.11 | 26.35 | 35.62 |
| 2 | second | 32.15 | 28.90 | 37.91 |
| 3 | second prep | 31.84 | 30.15 | 37.78 |
| 4 | second prep | 34.15 | 31.02 | 37.84 |
| 5 | second | 32.71 | 30.21 | 38.09 |
| 6 | None | 34.03 | 28.52 | 36.90 |

The second chance admitted 83, 123, 97 and 74 starts respectively during
the four enabled intervals. All four completed without a refused start.
The two preparation runs completed 481 and 497 jobs. On average 1.58
and 1.52 ms of preparation overlapped import. Overlap measures time spent
inside another task and is only an upper estimate of the possible saving.

For 17 of the 32 candidate seconds matched to controls by the workload
comparison, new scenes rose from 27.76 to 30.75 per second and new pairs
from 36.60 to 38.14. Across all display samples in those intervals, the
median scene age went from 103.63 to 98.44 ms and the 95th percentile from
149.69 to 133.47 ms. The rate of original game frames fell from 34.33 to
33.49. There were no skipped source or scene IDs in the six active
intervals. The comparison is small and the draws vary. Repeat with a
second independent run and compare preparation separately before making
either behavior the player default.

Use `python tools/IntakeTiming.py <timing files>` for admission, overlap
and first-display age. `tools/CompareSceneTiming.py` includes all sampled
ages. A run must stay in geometry with no failed or missing frames and
unbroken source and scene IDs to qualify for the intake report.
