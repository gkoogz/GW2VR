
# LAB-01 | Identify the measurement instrument before comparing runs
> rig | A/B A/A ABBA nominal strict command simulator player probe coverage misses evidence | TIME-01 EXP-01 EXP-02 OXR-06 OPS-01

@a B tools/BenchPlan.py 8-44,59-110
@b B tools/BenchPlayerScore.py 10-62,66-93
@c B tools/BenchScore.py 109-192
@d B tools/BenchReport.py 32-89,123-154
@e E D088
@f E D095

## Same game does not mean same observer

CODE.minimal[a,b] Player-probe sessions use a committed renderer as the subject in one launch. The ordinary variant is the only permitted plan choice on that path. Takes labeled A and B within such a session are repeats of the same source revision at that view. The actual revision comparison is between compatible launches.

CODE.rich[a,c,d] The full rig places variant markers on B takes, can alternate pair order and records additional job timings. It joins scene changes to ordered source stamps, computes holds and validates focus and workload evidence. A common view name does not make this binary equivalent to a player probe.

RECORD.scope[e,f] D088 and D095 both used a simulated display with real game work. D088 exercised the older player revision under the ordinary clock. D095 used a separate, instrumented work policy under a stricter clock. Subtracting the two scene rates would confound renderer, instrumentation, motion interval, scheduling and extension conditions.

## Analyze the window that was actually scored

CODE.phases[a,b] The main interval is [4,29) seconds. The glance plan also measures [4,9), [9,15), [15,21), [21,27) for still, 60, 120 and 200 degree-per-second target segments. The aggregate includes two further seconds. Segment labels are prescribed motions. Check achieved motion fields before making a claim about actual velocity.

CODE.age[b,c] The player probe takes the median of sceneAge across sampled submissions. The instrumented first50 takes the median of submission time minus source begin on transitions only. A single old picture held through several frames gets extra weight in the first definition. Store both definitions, including units and denominator.

LIMIT.match[d] The decision helper's matched-second counts and margins are screening conditions. The full-window rate difference remains the difference between arm means. Do not reinterpret that difference as an estimate computed from only the matched seconds, an independent confidence interval or evidence of identical rendered pixels.

CHECK.repro[a,b,c,d] Before accepting any cross-run result require the instrument class, exact inputs, clock policy, profile, eye and source sizes, activity, map, focus, arm order and usable denominator. An integrity failure merits a record and a recovery decision. A valid negative result deserves a closed path.
