# Starting the next world during GPU execution

This is a motion-host experiment. The player still submits one world at
a time and uses the ordinary completion query. The trial changes neither
eye's resolution, geometry, shader, depth test nor camera. It does change
which pictures get finished in time to show.

## How it works

The world context signals one increasing value after the left eye and
another after the right and its depth stores. The headset and world workers
can each observe the completed value and publish whole pairs. Neither makes
a context call on the other thread. The headset need not wait for the next
world submission to finish before seeing the previous one.

The three shared slots are unchanged. Drawing, submission, display and
retirement are separate ownership states. The second issue needs a free
slot, a finished left eye, another complete scene and a new display request.
A slot reused for a later ticket ignores a late proof of its older contents.
A map retirement cuts off prior work without releasing a texture still in
use. The FIFO holds at most two submission records and no payload pointers.
The player path remains available if setup fails. A device loss sentinel
can never confirm completion.

* `timeline` changes the handoff only.
* `tail` allows one additional ready scene after the normal timing gates.
* `tailready` can use a recent valid measurement to admit a ready scene
  earlier. Admission still requires measured headroom, a stable scene, a
  current local-clock request, valid material startup, no display pressure
  and fixed resolution. Late worker observations suspend the trial.
* `tools/DriverCost.py` reports the entire cycle separately from the subset
  that starts after GPU completion. Observed time is when the worker polls.
  A pair can already have been shown by then. Use actual first presentations
  and long display intervals to judge the result.

## Validation

The CPU tests include cancellation, stale proofs, device loss, a blocked
initialization, lifetime through concurrent close, mode and generation
changes and a bounded recovery. The Windows software-renderer test exercised
eight ordered marks, verified six eye buffers and covered a partial pair,
a skipped ready frame and a reused slot.

Delta22 used GW2 at the Wizard's Tower with a fixed position and simulated
head and desk turns. All six takes were 1,821 square per eye, 80 Hz, 60%.
The same fast HUD and scene intake were active in each arm. Seconds 10–26
are below. Long intervals exceeded 18.75 ms.

| Run | Overlaps / submissions | Cycle ms | Game/s | Scenes/s | Pairs/s | Long intervals | Scene p95 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Control | 0 / 534 | 29.95 | 38.43 | 30.30 | 33.36 | 1 | 146 |
| Timeline | 0 / 543 | 29.47 | 38.75 | 31.36 | 33.93 | 3 | 138 |
| Tail | 166 / 574 | 27.87 | 38.06 | 30.61 | 35.87 | 14 | 146 |
| Tail ready | 177 / 572 | 27.93 | 37.33 | 30.95 | 35.64 | 7 | 141 |
| Layout sharing and material clocks | 0 / 552 | 28.99 | 37.84 | 30.27 | 34.53 | 3 | 144 |
| Control | 0 / 538 | 29.74 | 37.28 | 29.34 | 33.65 | 4 | 146 |

The moving comparison retained 16 of 32 seconds for the two overlap
arms, using the [same matching thresholds](CollectorTiming.md). Pairs
rose from 34.00 to 35.81/s. Fresh scenes rose from 30.20 to 31.13/s.
Queue time fell from 11.09 to 7.88 ms. Matched draw counts still averaged
858 versus 810. The early arm skipped one source ID in its full moving
window. The two simulated display queues waited for swap-image retirement
69 and 39 times over the full sessions, versus 25 and 15 in the controls.
All submitted display images retired. **Keep overlap experimental.**
Higher throughput does not compensate for the additional missed deadlines.

The fifth take shared 386,081 input declarations with the immutable layout
registry. No detached step-rate edits were needed in that sample. The
nested material sample estimated 0.43 ms/post for block staging and 0.26
ms/post across light, normals and atlas publication, including about 0.13
ms/post inside key release. The measurements sample rare events and cannot
establish a win for either layout sharing or delayed publication.
