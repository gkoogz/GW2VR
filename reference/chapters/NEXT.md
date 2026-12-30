
# NEXT-01 | Protect the display while supplying more worlds
> design | queue depth limit WorkerSlots charge service admission pending proof bounded experiment | TIME-01 EXP-02 OS-13 BUS-10 OPS-01

@a E D095
@b L src/WorldPace.h 80-118
@c L tests/WorkerSlots.h 1-28,30-84
@d L tools/BenchPlan.py 16-25
@e L src/WorldThread.h 683-708

## Start from a failed contrast

MEASURE.cost[a] The charged-work experiment produced more selected worlds in each pair and simultaneously reduced display throughput. This is evidence that available capacity and timely service of the display are different goals. It does not prove which queue owned each delayed millisecond.

CODE.estimator[b,e] The separate laboratory revision includes a PairService window. Eight usable samples are required after initialization. Identity, time, period and range checks can clear the estimate. The interval calculation combines a deadline from the display period and pressure state with a bounded term derived from measured span and an estimated share. Read the activation path before calling this policy active.

CODE.limit[c,d] The later WorkerSlots code is guarded for a specific instrumented build. Its intended limit is on groups of world commands. It signals at selected stage codes, flushes, queries completion and can wait on a private event for up to 32 ms per attempted wait. The final image transport still has its own completion mechanism. The room and work variants test distinct changes.

MATH.depth[c] With six signals issued and a requested depth of two, a room check targets ticket 5. When ticket 5 has completed, at most ticket 6 among the already issued groups can remain outstanding in that stream. This bound says nothing about unfinished commands after the last signal, bytes in other contexts, or the duration of an individual group.

## Required proof before operational use

PROPOSE.discriminate[b,c,d] Use existing source traces to estimate the overlap between world bursts and late final work. Require a control that isolates extra flushes from the waiting policy. If delays mostly occur with no overlapping worker work, reject this explanation for that workload.

CHECK.bound[c] Stress the state machine with disabled mode, idle frames, more than one frame, delayed completion, end-of-pair work, device removal, timeout and shutdown. Verify that reported counters can detect missing signals, ineffective bounds and accidental waits on the display thread. Preserve accounting on a failed event.

OPEN.performance[a,c] Would restricting outstanding commands improve display tails without delaying the next fresh world? The earlier measurement contains no answer for this later revision. A new trial must distinguish a queued worker from game-side contention and a busy runtime, including actual bound activation.
