
# EXP-01 | Did the new player halve performance on the same rig?
> history | .25 .26 11 fps regression fixed 3036 1821 ordinary strict calibration | TIME-01 LAB-01 EXP-02 USER-11

@a E D088
@b E D089
@c E D090
@d E D091
@e B tools/BenchPlayerScore.py 10-62,66-108

## The scoped result

RECORD.pair[a,b,c,d] Four launches on map 1043 used one configuration fingerprint and common probe inputs. They ran the actual game and a simulated primary stereo display with a 90 Hz request, Fixed camera, 2,560 × 1,440 source and prescribed glance motion. A and B labels inside each player launch repeat the same renderer. The revision changes between launches.

MEASURE.full[a,b,e] Under the ordinary clock, the earlier player produced 21.21 and 21.26 fresh scene changes/s at 3,036 square per eye. The candidate gave 24.54 and 25.37. Median sampled scene ages were 153 and 153 ms versus 134 and 132 ms. Display submissions stayed near 90/s. These observations disagree with a universal halving on this fixture.

MEASURE.smaller[a,b] In the same launches the 1,821 square intervals gave 30.13 and 30.55 versus 32.57 and 32.67 scenes/s. This smaller-area result also favored the candidate. It does not establish a fixed multiplier. Some costs scale with pixels and others follow geometry, scheduling or data movement.

MEASURE.strict[c,d] With the one-slot stress clock at full resolution the order reversed. The candidate ran first with 18.21 and 18.09 versus 17.02 and 16.86 for the older version. Submission rates also changed, to about 83.6–84.0 and 81.0–81.3/s respectively. Neither clock measures the physical headset's actual missed-refresh distribution.

## What remains open

LIMIT.owner[a,b,c,d,e] An owner observation around 11 world updates/s in busier scenes is compatible with these measurements. The natural session can differ in crowd, scenery, graphics state, movement, runtime behavior and competing load. Declaring the symptom disproved would discard the most relevant player evidence.

CHECK.stop[a,b,c,d] Stop replaying the same version pair just to establish the direction on this station. Reopen for a new causal contrast such as a verified workload class, a physical submitted-scene identity signal at the symptom, or a changed scheduler. Name the missing observation. Do not put a raw generation slope on the same axis as selected changes.

OPEN.attribution[e] The smallest useful comparison is a joined record of what the headset path selected and what the user-facing metric counted in the same interval. If they disagree, settle instrumentation before ranking renderer changes. If they agree, separate starvation before capture, slow build, queueing and supersession.

# EXP-02 | Four timing interventions that trade one loss for another
> history | desktop30 throttling demand work service pressure GPULate timing one-credit latency | EXP-01 LAB-01 TIME-01

@a E D092
@b E D093
@c E D094
@d E D095
@e B tools/BenchReport.py 52-108,123-154
@f B tools/BenchScore.py 109-192

## What is comparable

RECORD.conditions[a,b,c,d] Each trial has two within-launch pairs in A B B A order on the strict simulated 90 Hz display, map 1043, Fixed, prescribed glances and 3,036 square per eye. Summaries below are B minus A means over [4,29) s. Configuration fingerprints differ between D092 and D093. Compare each change to its own controls.

MEASURE.throttle[a,e] The desktop pacing diagnostic added 2.501 selected scenes/s, reduced median first-display age by 93.85 ms and added 2.70 submissions/s. The game job rate fell from about 107–110 to 46/s over the scored window. The active treatment covered only part of that interval. The 99th percentile scene hold reached about 89–100 ms versus 78 ms. Keep this as competition evidence only.

MEASURE.demand[b,c] D093 and D094 share a variant name and source commit but have different worktree and binary fingerprints. D093 removed 117.0 ms from median first-display age and lost 2.798 scenes/s. D094 removed 79.8 ms and lost 2.995 scenes/s. Both had camera and coverage regressions. A fresher view on arrival can be older by the time its replacement appears.

MEASURE.service[d,e,f] D095 improved both pairs by 4.7145 and 5.1245 scenes/s. The mean first-display age difference was −47.8 ms. The same intervention lost 7.00 display submissions/s and increased missed slots by 7.78 percentage points. Queue tail, slack, late GPU submissions and long scene holds also failed screening. The stored decision was HOLD.

## Decision and reopening rule

LIMIT.divergence[a,b,c,d] These four tests do not establish that a physical runtime responds exactly like the simulated stress clock. They do establish several unsuitable routes under the tested conditions. Keep the first-use age, sustained rate, tail gap and display-slot loss together in the same record.

CHECK.next[d,e] Reopen service accounting only with a distinct guard against submitting excess GPU work or an independent reason to doubt a measurement. Verify the new guard changes actual commands and the display can still retire pairs. Require an improved rate or freshness with intact delivery, movement, image and failure gates. A new local build receipt alone cannot satisfy this.
