# Measuring nested lighting and potential scene starts

These are simulator-only diagnostics. Use the launch, storage, environment and restoration checks in [the rapid guide](../reference/RAPID.md). Treat the values as elapsed timestamp intervals, never exclusive GPU cost. No image is captured by this instrument. The following is an inert preview at an example location.

```
python -B tools/Bench.py plan --map 1043 --variant lightmarks --view frame:90:100 --strict --glance --repeat
```

One stationary launch has four 30 s takes, A B B A by default or the reverse. It reserves 164 MiB. Both arms retain the ordinary parent intervals and both write a versioned stage table. Only B adds interior timestamps. `lightmarks` holds a 30 ms desktop limit in both arms. `lightmarksNative` allows unpaced desktop work. `lightmarksAdmission` is unpaced with admission metadata in both arms. Keep different launches, scales, workloads, arm orders and instrumentation conditions separate. A rate difference between free and paced runs is confounded by game posts, workload and contention.

## How to read a closed run

```
python -B tools/Bench.py report CLOSED
python -B tools/StageObserver.py CLOSED
python -I -B tools/AdmissionScore.py --self-test
python -I -B tools/AdmissionScore.py CLOSED --take 1 --size 3036
```

Use the last command only after normal validation of an admission trace. Read all four takes separately and match the table hashes and size. Keep the report and originals local. The admission counter checks its own input shape, state and scale. It cannot authenticate the build, restore, mode or rest of the trial.

* The closed manifest and live session check determine eligibility. Every planned control is an empty extensionless file, including `stagetime-NN` for A. The nonempty `stagetime-NN.tsv` appears on both arms. Unexpected switches, incorrect ordinals, missing workers, missing children, clock contamination and coverage gaps can veto comparisons.
* In seconds [8,26) use the complete worker jobs. One sampled pair typically covers four jobs. The two eye records are correlated. A marker closes the previous interval. In parent 11, 104 closes recovery through material. In parent 13, 101 closes setup through half, 102 through the leading draw and 103 through residual. The tail belongs to the parent. Some paths legitimately omit children. Read the role, flags, dimensions, fresh or carried evidence and resource availability before comparing intervals.
* The parent screen checks both orders, same-code spread and change relative to a ceiling. A hold can mean observation overhead or drift. An in-screen result only means no predeclared veto fired. Absolute shift plus the larger repeat spread is a sensitivity scale, not a confidence limit. The second reader compares the sampled worker, the following worker, the next two and the full four-worker cycle at matched path, job and motion phase. Discard interpretations lacking path support.
* Intervals overlapping game or headset jobs may share idle time and execute in parallel. Their complements are not exclusive work. The subset wholly outside even padded intervals favors shorter work. `conditionalMedianSpanMs` keeps all intervals, provisionally trusts the selected set and assigns zero then the entire elapsed duration to everything else. This is a missing-data sensitivity check. It cannot detect other processes, hidden work, or pipeline overlap across the timestamp. Use independent real-input replay for a shader cost claim.
* The admission trace measures when an offered post might fit while another scene waits. A direct opportunity needs an actual overlap grant and a later import. An occupied lane only supplies a proxy, and uploads can race selection. A count of possible closures cannot demonstrate a successful hypothetical start. Compare source cadence, poses, effect coverage and display age separately. Never omit a game job simply because it did not supply a new world.

Reject inconsistent arms and unsupported clocks. No diagnostic can authorize a release or a new default. The first paced example on map 1043 flagged drift or perturbation for both sampled GPU and issue, recovery and lighting. Its 392 sampled pairs are evidence about paths in that scene only.
