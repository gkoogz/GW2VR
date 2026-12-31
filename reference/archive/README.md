# Trial lookup through D095

Use this register before commissioning another run. It is a read-only companion to the [questions](../data/questions.psv), [reference constitution](../CONSTITUTION.md) and existing event catalog. Search later events separately. This series reserves no future ID and never arms a test.

~~~powershell
python -B reference/tools/trials.py one --view frame:90:100 --map 1043 --clock ordinary --motion glance --limit 2
~~~

Both 3,036-square orders matched 25/25 seconds. The single-lead treatment lost 0.280 selected scenes/s in D086 and 1.431/s in reversed D087. D087 improved first-use median by 28.50 ms but increased GPU lateness and missed slots. Stop an unchanged rerun. FH-39 links to Q-004 and Q-006. A new rule would have to distinguish expensive outstanding work from a cheap ready scene and protect supply, coverage and both tails.

~~~powershell
python -B reference/tools/trials.py hudblank --view frame:90:100 --map 1043 --clock strict --motion glance
python -B reference/tools/trials.py desktop30 --group-by conditions --matched
python -B reference/tools/trials.py demand --group-by version --json
python -B reference/tools/trials.py Q-003 --group-by hazard
python -B reference/tools/trials.py D037 --details --json
python -B reference/tools/trials.py --verify
python -B reference/tools/trials.py --verify-source
~~~

## What the answer means

The first argument is an exact switch, alias, intervention ID, D record, area or Q record. Case, underscores and hyphenation are normalized. Short labels like `one`, `both`, `same` and `pair` have meanings within a recipe. There is no substring blocklist. Omit the term to browse. `--json` returns all groups, with a zero-based index under `index`. `--details` includes measurements and the marker roster. Python callers can import `trials` from `reference/tools`, then call `db = trials.load()` and `trials.query(db, "blank", view="frame:90:100", target=1043, clock="strict", motion="glance")`.

* `PRIOR` means relevant work exists within the fields supplied. Read the counterexample and the exact arm. Matching a family, a tag or a view cannot prove intervention engagement or identical inputs. `recipeTakes` is a selector or observed plan arm, null when only a family link is known. An empty list is a related group. It cannot supply a positive sample.
* `CHANGED` retains the prior result and lists material condition differences. D025 and D026 used 1,821-square eyes at 80 Hz. Their requested map and binary cannot be recovered from these observations. The strict full-size blank test is a different question in this series. Consult the later ledger before drawing a conclusion.
* `UNCERTAIN` flags missing requested identities, unseen effective exposure or an unresolved condition. `UNTIMED` preserves attempts without usable timing. `RELATED` and `COMPONENTS` keep adjacent mechanisms visible. A bundle requires its own evidence. `REPORT_ONLY` identifies families such as spare pictures with no defensible link to a numbered take. `UNINDEXED` or `AFTER_CUTOFF` requires further search.
* `--matched` limits the returned groups to launch reports with a recorded match count or a stored comparison. It leaves the prior-work classification and counts intact. Counts may concern a different arm within that launch. Read `scope`, the ordinal roles and the finding. Restricted output cannot establish the absence of a prior attempt.
* Group by intervention, conditions, version, hazard, question or state. Hazard tags are editorial review priorities. They include supply, display-tail, coverage, activation, pose, aliasing and confounding. They are distinct from the stored scorer flags. `--version .25` and `--version .26` select the two player revisions. `--revision` accepts a 7–40-digit Git prefix. `--simulator` and `--inputs` select 7–16-digit build and worktree tags. D093 and D094 have one revision and different input and simulator identities.

## Reading a measurement

These are simulated observations. None is a headset or compositor measurement. D001–D054 and D013-NW rely on marker/report association. D055–D083 have launch identity and selected receipt checks without a durable close/restore pair. D084–D087 have stored scoring and restoration. D088–D095 retain their existing [baseline receipts](../events/baseline-timing.jsonl). The two no-pace records are D013-NW and D028. D037 keeps 01, 02, 04, 05 and 06. The marker for 03 does not create an observation. Global markers use index zero. A residual request is a historical residue flag.

Each view keeps the observed extent, refresh and available source-at-start. Missing clock, map, scale, rig or source fields remain unknown. Use `--eye 1821x1821 --hz 80` for an exact numeric lookup on early rows without a recorded rig name. D054's map 1509 is reported only. The first identified launch map here is 375 in D055. Map 1043 begins in D081. Mode and motion describe the recipe. Access to only a map does not establish a common stance, facing, load or actor set.

* Early `settled` covers projected rows in [4,30) s. `center` covers [10,26) through D083. Neither window is workload matched. Display Hz uses N−1 intervals, fresh Hz uses later-row fresh flags and selected Hz uses selected scene ID changes. Divide each by seconds between first and last submission. A serial jump is one transition. Game jobs use issue times after the first through the last submission. A new pair can repeat a scene.
* `age50` samples recorded scene age on all projections. `first50` samples submit minus source begin at scene changes when available. `hold99` uses complete gaps between changes, interpolated at p99. Times are ms. Long gaps use submissions exceeding 1.5 periods. Missed slots use adjacent predictions above 1.5 periods, floor of periods minus one half capped at 20. A gap over 500 ms on either clock is a separate freeze. Loss percent uses missed slots over missed slots plus N−1.
* `scored` and `probe` retain the historical [4,29) definitions. Player probe A/B labels are repeats within a player revision. The revision comparison is between launches. `historicalScreen` keeps the original stored comparison. GPU-late here compares calibrated completion with prediction. A001 uses a different deadline. `reportedMatches` comes from the historical comparison, in seconds or crossover blocks, with null for unknown totals. No gains are pooled across incompatible populations or different windows.

## Integrity and updates

The ordinary check uses no private inputs. It binds the normalized event and intervention series, validates count and assignment joins, checks source ranges, tests representative decisions and verifies the anonymous take index. `--verify-source` additionally verifies the public source set against exact B Git blobs. A missing Git object fails that optional check. The ordinary edition seal covers these files. Existing question links can evolve while their IDs stay stable.

The 88 early events are append-only entries in [the normal catalog](../events/early-trials.jsonl). `B:path:first-last` cites the edition pin with inclusive line numbers. `E` refers to an existing D event. `RET` links to a private historical inventory row, `SIB` to four numeric sibling censuses, and `RPT` to an archived 162-line report. Only commitments to the private evidence sets are published. The launch notes, observation projection, intervention assessment and extraction routine form the RET commitment in sorted digest order. SIB uses original ordinal order. RPT uses its original report digest. The anonymous 16-hex keys support grouping and duplicate detection inside this corpus. Offline verification establishes the integrity of published evidence and cannot authenticate absent raw measurements.

Update under [the existing procedure](../UPDATE.md). Add a successor event and preserve the old result. Keep historical judgments separate from revised intervention advice. Register the new scope, hazard flags, measurement units, verified prior links and stopping rule. Recompute the normalized digests and joins in a reviewed edition. Never move this cutoff forward by editing the date alone.

## Proposed discrimination test for Q-003, Q-004 and Q-005

**Question.** Does work on desktop pictures that never feed a selected world coincide with stale delivered worlds, or does the next selected world already wait behind a service gate? D092 improved first-use median by 93.85 ms while sacrificing about 61–63 game jobs/s and increasing both hold tails. D095 gained 4.919 selected scenes/s with 7.78 percentage points more lost slots. Neither establishes which desktop jobs were dispensable. FH-52 records darkening of later full pictures when parts of earlier ones were spared.

**First tier.** Use the eight existing D092 and D095 timing takes only. Work offline, one take at a time, no new game exposure, no image access and no retained data other than a compact aggregate. Keep launches separate. Preserve their own ABBA order, strict 90 Hz, 3,036-square eyes, map 1043, native source and glance phases. Score [4,29) and show D092's active limiter window [6,27) separately. Check every issue, clock offset, receipt and complete pair before comparing adjacent work. If the closed numeric evidence is absent, report unavailable.

**Measurements.** For submissions i and i+1, let `a` be submit minus the displayed scene's `sdBegan` and `d` the next submit gap in ms. Sum `a*d + d*d/2`, then divide by summed `d`. This is time-weighted age of a held selection under continuous display of the most recently submitted world. It is a model of submission age, independent of scanout. Retain changed-scene first age p50/p95, hold p99, actor and camera coverage, new scenes/s, late jobs and lost slots. Use the actual selected scene and its immutable timing chain. The latest game source serial is a different quantity.

Use B `tools/SceneDelivery.py` 21–88 and `tools/StereoCycle.py` 23–58 to separate ready-before-gate waits from a source still building and to match worker jobs without nearest-time substitution. B `tests/ActorDelta.h` 13–30, `tests/DrawBatch.h` 929–934, 2272 and 2790–2796, `tests/LabEyes.h` 468–477 and `src/Session.cpp` 2163–2173 define the source and pair receipts. Try a unique CPU interval containing the source begin and seal, with 0.002 ms text tolerance. Count ambiguous, unobserved, skipped and edge-censored jobs separately. A nonmatch is unknown. Look beyond the score boundaries for displaced selections. Label a bracketed job without a selected scene as a candidate only. HUD, actor inputs, exposure or future state can still consume it.

**Discriminator.** Use B `tools/QueueTiming.py` 15–24 and `src/GamePicture.h` 5–42. Within each complete worker GPU span count the union of calibrated candidate desktop intervals once. Show both zero-padding and a 0.8 ms exclusion sensitivity. Report mean overlap per complete pair, including zeros, and the incidence of ready-before-gate waits. Treat the overlap as an opportunity screen. A card span can contain preemption or idle time.

In the fixed-order model assume the entire candidate overlap can vanish. If even the generous bound including ambiguous jobs is under 1 ms per pair in either stock order, close this narrow in-span explanation there. If the lower and upper classifications disagree or either clock fails, preserve the ambiguity. If both orders show opportunity and lower time-weighted age tracks less candidate overlap, the next test is a consume-only witness on existing source jobs. Record the producing post ordinal and all world, pose, HUD and history consumers before allowing a suppression study. Any useful consumer, older first-use tail, longer hold, more lost slots or differing subsequent full image vetoes that proposed suppression. This archive test cannot authorize a fixed throttle, omit a draw or establish a causal speedup.
