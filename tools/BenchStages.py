"""Closed timing-host diagnostic. Attribute elapsed intervals, never certify a speedup.

Each stage-v2 marker closes the preceding interval. Children partition 11 and 13.
Foreign overlap is a sensitivity test, not a measurement of GPU execution units.
"""
from bisect import bisect_right
from collections import Counter, defaultdict
from dataclasses import dataclass
from hashlib import sha256
from pathlib import Path
import json
import re
from statistics import fmean, median

from BenchLab import plain
from BenchEvidence import diagnostic
from BenchPlan import MIB, STAGE_MODEL, STAGE_TESTS, START, END
from BenchReport import comparable, relative, summarize
from CopyTiming import merge, read as copy
from MotionTiming import percentile, read as motion
from QueueTiming import metrics
from StereoCycle import match

WINDOW = (8, 26)
MIN_CLEAN = 12
QA = ("qaRun", "qaAtUs", "qaAdopted", "qaCaptured", "qaImported", "qaConsumed", "qaFlags")
FLAGS = ("lit carry opaque planes lamps halves newHalf readHalf split surface reading saving "
         "memory carried pose fx refraction late predicate shared nameCopy mirrorView "
         "backgroundView depthView scatter recover").split()
BIT = {name:1<<i for i,name in enumerate(FLAGS)}
PARENT = ("other acquire sourceView lightMatch lightTiles planes1 planes2 sourceEnd mirrorDepth "
          "solid sky recovery lightSetup light background mirror glass effects lateSetup late "
          "resolve interface last smoothEdges").split()
REFLECTION, DEPTH, BACKGROUND = 1024, 4096, 16384
CHILD = {104:11, 101:13, 102:13, 103:13}


def require(ok, why):
    if not ok:
        raise ValueError(why)


def num(v):
    return round(v, 6)


@dataclass(frozen=True)
class Eye:
    index: int
    w: int
    h: int
    flags: int
    hw: int
    hh: int
    ref: int
    refracted: int
    late: int
    overlaid: int

    def has(self, flag):
        return bool(self.flags & BIT[flag])

    def check(self, i):
        has = self.has
        require(self.index==i and 0<self.w<=16384 and 0<self.h<=16384 and self.flags<1<<len(FLAGS),
                "Bad stage eye, dimensions or flags")
        require((0<self.hw<=self.w and 0<self.hh<=self.h) if has("halves") else not (self.hw or self.hh),
                "Inconsistent half extent")
        for flag, parent in (("planes","carry"),("lamps","planes"),("halves","planes"),
                             ("newHalf","halves"),("readHalf","halves"),("split","carry"),
                             ("surface","split"),("carried","split"),("reading","split"),
                             ("saving","split"),("shared","predicate"),("predicate","refraction"),
                             ("mirrorView","refraction"),("nameCopy","refraction"),
                             ("backgroundView","refraction"),("depthView","refraction")):
            require(not has(flag) or has(parent), "Inconsistent stage flag "+flag)
        require(not (has("memory") and has("halves")) and
                sum(has(s) for s in ("surface","reading","carried"))<=1, "Conflicting light paths")
        require(not self.ref & ~(REFLECTION|DEPTH|BACKGROUND) and not self.late & ~(DEPTH|BACKGROUND)
                and (not has("opaque") or self.ref) and (not has("refraction") or self.ref)
                and (not (has("mirrorView") or has("predicate")) or self.ref & REFLECTION)
                and (has("refraction") or not self.refracted)
                and (has("late") or not (self.late or self.overlaid)), "Screen-input path mismatch")

    def role(self):
        has = self.has
        role = ("carried" if has("carried") else "one" if not has("split") else
                "read" if has("reading") else "surface" if has("surface") else "split")
        half = ("writeRead" if has("newHalf") and has("readHalf") else "write" if has("newHalf")
                else "reuse" if has("readHalf") else "unused" if has("halves") else "off")
        return "/".join(("opaque" if has("opaque") else "general", role, half,
                         "saving" if has("saving") else "noSave"))


@dataclass(frozen=True)
class Pair:
    serial: int
    complete: bool
    eyes: tuple
    marks: tuple

    def ordinary(self):
        return sum(k<100 for k,_ in self.marks)


def parse_stage(blob, take, arm):
    require(0<len(blob)<=MIB and blob.endswith(b"\n") and arm in ("A","B"), "Stage size, close or arm")
    lines = blob.decode("ascii").splitlines()
    require(lines[0]==f"# {STAGE_MODEL} {take} {int(arm=='B')}" and lines[-1]=="# dropped 0",
            "Stage version, take, treatment or trailer mismatch")
    pos = 1

    def row(tag,n):
        nonlocal pos
        require(pos<len(lines)-1, "Truncated stage table")
        parts = lines[pos].split(" ")
        pos+=1
        require(len(parts)==n+1 and parts[0]==tag, "Stage row shape or order")
        return parts[1:]

    def uint(s):
        require(re.fullmatch(r"(?:0|[1-9]\d{0,9})",s) and int(s)<=0xffffffff, "Invalid stage integer")
        return int(s)

    result = {}
    last = count = 0
    while pos<len(lines)-1:
        serial, ok, n = map(uint,row("P",3))
        count+=n
        require(last<serial and ok in (0,1) and 1<n<=73 and count<=32768 and len(result)<1024,
                "Stage order, status or cap")
        eyes = tuple(Eye(*map(uint,row("E",10))) for _ in range(2))
        for i,eye in enumerate(eyes):
            eye.check(i)
        marks = []
        for _ in range(n):
            key,stamp = row("M",2)
            k = uint(key)
            require(re.fullmatch(r"\d{1,16}\.\d{6}",stamp), "Malformed card timestamp")
            at = float(stamp)
            require((k==100 if not marks else (k in CHILD or 0<k<len(PARENT)) and at>=marks[-1][1]),
                    "Stage ID, reversed clock or missing start")
            marks.append((k,at))
        pair = Pair(serial,bool(ok),eyes,tuple(marks))
        require(pair.ordinary()<=64 and n-1-pair.ordinary()<=8, "Stage parent or child cap")
        require((arm=="B" and ok) or pair.ordinary()==n-1, "Unplanned or partial children")
        result[serial] = pair
        last = serial
    require(result, "No timed stage pairs")
    return result


def read_stage(path, take, arm):
    require(plain(path).stat().st_size<=MIB, "Stage file exceeds 1 MiB")
    return parse_stage(path.read_bytes(),take,arm)


def split_eye(eye,ids,arm):
    """Construct the exact expected issue order from the actual branch choices."""
    has = eye.has
    require(has("lit"), "Worker did not reach lighting")
    seq = [1]
    if 2 in ids:
        require(eye.index==0, "Unexpected second reference")
        seq += [2,3,4] + ([5] if 5 in ids else []) + [6]
    seq += [7,8,9,10]
    if arm=="B" and has("carry"):
        seq += [104]
    seq += [11,12]
    if arm=="B":
        if has("newHalf"):
            seq += [101]
        if has("split") and not has("carried"):
            seq += [102,103]
    seq += [13]
    if has("refraction"):
        seq += [14,15]
    seq += [16,17]
    if has("late"):
        seq += [18]
    seq += [19,20,21]
    if 23 in ids:
        seq.insert(seq.index(20) + int(ids.index(23)>ids.index(20) if 20 in ids else False),23)
    require(ids==seq, f"Unexpected eye-{eye.index} stage or child order {ids}")


def intervals(pair, job, arm, extent):
    """Yield parent and nested intervals separately. No sorting on tied timestamps."""
    require(pair.complete and pair.serial==job["id"] and job["eye"]==2 and job["stageSample"]==1
            and job["stageMarks"]==pair.ordinary(), "Dropped children or unmatched stage/worker identity")
    first = pair.marks[0][1]
    last = pair.marks[-1][1]
    require(job["start"]-.00001<=first<=last<=job["end"]+.00001, "Stage outside worker GPU span")
    marks = pair.marks[1:]
    cuts = [j for j,(k,_) in enumerate(marks) if k==1]
    require(len(cuts)==2 and cuts[0]==0, "Missing eye or unexpected preamble")
    output = [(-1,"head",job["start"],first)]
    before = first
    for eye,part in zip(pair.eyes,(marks[:cuts[1]],marks[cuts[1]:])):
        require(f"{eye.w}x{eye.h}"==extent,"Worker eye extent differs from requested fixed size")
        ids = [k for k,_ in part]
        split_eye(eye,ids,arm)
        prev = before
        lastchild = None
        for k,at in part:
            if k in CHILD:
                label = {104:"11.setupThroughMaterial",101:"13.setupThroughHalf",
                         102:"13.afterHalfThroughLead" if lastchild==101 else "13.setupThroughLead",
                         103:"13.residual"}[k]
                output.append((eye.index,label,prev,at))
                prev,lastchild = at,k
                continue
            output.append((eye.index,f"{k}.{PARENT[k]}",before,at))
            if lastchild:
                require(k==CHILD[lastchild], "Child outside enclosing parent")
                label = {104:"11.afterMaterial",101:"13.afterHalf",103:"13.afterResidual"}[lastchild]
                output.append((eye.index,label,prev,at))
            prev,before,lastchild = at,at,None
    output.append((-1,"tail",last,job["end"]))
    return output


def ledger(jobs, take, admission, guard):
    require(0<len(jobs)<=12288, "Copy ledger count")
    streams = []
    for eye in (0,1,2):
        stream = sorted((j for j in jobs if j["eye"]==eye),key=lambda j:j["issued"])
        require(stream and all(a["id"]+1==b["id"] and a["finished"]<=b["issued"]
                               for a,b in zip(stream,stream[1:])), "Discontinuous copy ledger")
        streams.append(stream)
    observed = 0
    for j in jobs:
        metrics(j)
        require(j["stageSample"] in (0,1) and 0<=j["stageMarks"]<=64 and
                (j["eye"]==2 or not j["stageSample"]) and (j["stageSample"] or not j["stageMarks"])
                and not (j["twice"] or j["duplicates"]), "Bad sampling counters or doubled work")
        require(set(k for k in j if k.startswith("qa"))==(set(QA) if admission else set()),
                "Admission columns do not match exposure")
        middle = guard[0]<j["issued"]<=guard[1]
        if middle and not j["eye"]:
            require(j["hudN"] in (0,1) and (not j["hudN"] or j["hudProgram"]==1),
                    "Unplanned HUD comparison")
        if admission:
            if j["qaRun"]:
                require(j["qaRun"]==take and not j["eye"] and j["qaAtUs"]>0, "Wrong admission linkage")
                observed+=int(middle)
            else:
                require(not any(j[k] for k in QA), "Unlinked admission data")
    require(not admission or observed, "Missing admission observations")
    return *streams,observed


class Union:
    """A repeated duration query over the merged game and display intervals."""
    def __init__(self, intervals):
        self.spans = merge(intervals)
        self.ends = [b for a,b in self.spans]

    def overlap(self, a, b):
        total = 0.
        i = bisect_right(self.ends,a)
        while i<len(self.spans) and self.spans[i][0]<b:
            left,right = self.spans[i]
            total+=max(0.,min(right,b)-max(left,a))
            i+=1
        return total


def record(a,b,shift,foreign):
    raw,aligned,padded = foreign
    d = max(0.,b-a)
    overlap = raw.overlap(a,b)
    corrected = aligned.overlap(a-shift,b-shift)
    guarded = padded.overlap(a-shift,b-shift)
    return d,overlap,corrected,guarded


def summarize_intervals(rows):
    # Never count a tied timestamp towards a clean sample threshold.
    elapsed = [r[0] for r in rows]
    raw = [d for d,x,_,_ in rows if d>0 and x==0]
    aligned = [d for d,_,y,_ in rows if d>0 and y==0]
    clean = [d for d,x,y,z in rows if d>0 and x==y==z==0]
    # Longer intervals are less likely to fit entirely between foreign jobs.
    # Keep every opportunity for this sensitivity range. Conditional on the
    # selected intervals being clean, fill each other value with zero, then
    # with its whole elapsed duration. Neither end measures exclusive time.
    low = median(clean+[0.]*(len(rows)-len(clean)))
    return dict(n=len(rows),ties=elapsed.count(0),meanMs=num(fmean(elapsed)),
                medianMs=num(median(elapsed)),p95Ms=num(percentile(elapsed,.95)),
                conditionalMedianSpanMs=[num(low),num(median(elapsed))],
                outsideRecordedMeanMs=num(fmean(max(0.,d-y) for d,_,y,_ in rows)),
                rawClear=len(raw),alignedClear=len(aligned),paddedClear=len(clean),
                paddedMedianMs=num(median(clean)) if len(clean)>=MIN_CLEAN else None)


def distributions(buckets):
    return {name:summarize_intervals(rows) for name,rows in sorted(buckets.items())}


def channel(rows,lo,hi):
    inside = [j for j in rows if lo<=j["start"]-j["shift"] and j["end"]-j["shift"]<=hi]
    require(inside and rows[0]["start"]-rows[0]["shift"]<lo and rows[-1]["end"]-rows[-1]["shift"]>hi,
            "Missing coverage on one queue")
    return inside


def phase(t):
    return "still" if t<9 else "glance60" if t<15 else "glance120" if t<21 else "glance200"


def observe(rows, jobs, table, take, arm, extent, admission=False):
    base = [r for r in rows if START<=r["s"]<END]
    window = [r for r in base if WINDOW[0]<=r["s"]<WINDOW[1]]
    require(window and window[0]["s"]<8.1 and window[-1]["s"]>25.9 and
            all(a["submit"]<b["submit"] and a["s"]<b["s"] for a,b in zip(base,base[1:])),
            "Incomplete diagnostic window")
    game,display,workers,observed = ledger(jobs,take,admission,(base[0]["submit"],base[-1]["submit"]))
    shown = {x["id"] for x in match(rows,jobs,START,END)}
    lo,hi = window[0]["submit"],window[-1]["submit"]
    use = channel(workers,lo,hi)
    for other in game,display:
        channel(other,lo,hi)
    require(all(j["kind"] in (1,2) for j in use), "Empty worker in diagnostic window")
    issued = {j["id"]:j for j in workers if j["stageSample"]}
    expected = [j for j in use if j["stageSample"]]
    require(expected and all(j["id"] in table for j in expected), "Missing interior timestamp result")
    # At close a worker stamp and the inner queries retire independently.
    # Edge records are counted separately, never used to fill an interior gap.
    for key,p in table.items():
        if key in issued:
            j = issued[key]
            require(j["stageMarks"]==p.ordinary() and j["start"]-.00001<=p.marks[0][1]
                    and p.marks[-1][1]<=j["end"]+.00001,"Wrong outer stamp for sampled pair")
        else:
            require(key<workers[0]["id"] or key>workers[-1]["id"], "Unlinked stage result in ledger")
    foreign = (Union((j["start"],j["end"]) for j in game+display),
               Union((j["start"]-j["shift"],j["end"]-j["shift"]) for j in game+display),
               Union((j["start"]-j["shift"]-.8,j["end"]-j["shift"]+.8) for j in game+display))
    parents,parts,strata,screen,phases = (defaultdict(list) for _ in range(5))
    roles,dimensions,flags,draws,loads = (Counter() for _ in range(5))
    bounds = [r["submit"] for r in window]
    child_count = 0
    samples = []
    for job in expected:
        p = table[job["id"]]
        shift = job["shift"]
        kind = "fresh" if job["kind"]==2 else "repeat"
        speed = phase(window[bisect_right(bounds,job["start"]-shift)-1]["s"])
        spans = intervals(p,job,arm,extent)
        sums = Counter()
        child_count+=len(p.marks)-1-p.ordinary()
        for e in p.eyes:
            roles[kind+"/"+e.role()]+=1
            if e.hw:
                dimensions[f"{e.hw}x{e.hh}"]+=1
            flags.update(name for name in FLAGS if e.has(name))
            draws["refSubmitted"]+=e.refracted
            draws["lateSubmitted"]+=e.overlaid
            draws["refPositiveEyes"]+=int(e.refracted>0)
            draws["latePositiveEyes"]+=int(e.overlaid>0)
        for index,label,a,b in spans:
            row = record(a,b,shift,foreign)
            name = label.split(".")[-1]
            parent = name in PARENT or index<0
            (parents if parent else parts)[label].append(row)
            if parent:
                sums[name]+=row[0]
            if index<0:
                continue
            e = p.eyes[index]
            if label.startswith("13."):
                strata[f"{kind}/{e.role()}/{name}"].append(row)
                phases[f"{speed}/{name}"].append(row)
            if name in ("background","mirror","glass"):
                code = "r"+str(e.ref)+"/"+("calls" if e.refracted else "empty" if e.has("refraction") else "off")
                code+="/pred" if e.has("predicate") else "/open"
                if e.has("nameCopy"):
                    code+="/names"
                screen[f"{name}/{code}"].append(row)
            if name in ("lateSetup","late"):
                code = "l"+str(e.late)+"/"+("calls" if e.overlaid else "empty" if e.has("late") else "off")
                screen[f"{name}/{code}"].append(row)
            if name=="effects":
                screen[name+("/fx" if e.has("fx") else "/noFx")].append(row)
        m = metrics(job)
        require(abs(sum(sums.values())-m["ms"])<.0001, "Parent partition does not close")
        samples.append(dict(lightPair=sums["light"],recoveryPair=sums["recovery"],
                            sampledIssue=m["issue"],sampledGPU=m["ms"]))
        loads[kind]+=1
    allms = [metrics(j) for j in use]
    observer = {k:num(fmean(s[k] for s in samples)) for k in samples[0]}
    observer.update(workerGPU=num(fmean(s["ms"] for s in allms)),workerIssue=num(fmean(s["issue"] for s in allms)))
    return dict(take=take,arm=arm,workers=len(use),sampled=len(expected),
                seenOnDisplay=sum(j["id"] in shown for j in expected),sampledKinds=dict(loads),
                workerFresh=sum(j["kind"]==2 for j in use),children=child_count,
                samplePct=num(100*len(expected)/len(use)),qaObserved4to29=observed,
                edges=dict(noStage=len(issued.keys()-table.keys()),noWorker=len(table.keys()-issued.keys()),
                           incomplete=sum(not p.complete for p in table.values())),
                observerMs=observer,eyeRoles=dict(roles),halfDimensions=dict(dimensions),
                flags=dict(flags),draws=dict(draws),parents=distributions(parents),
                nested=distributions(parts),byRole=distributions(strata),
                byScreenPath=distributions(screen),byPhase=distributions(phases))


def workload(x, y):
    full,ok = comparable(x,y)
    a,b = WINDOW[0]-START,WINDOW[1]-START
    middle = [(u,v) for u,v in zip(x[a:b],y[a:b]) if u and v]
    hits = sum(all(relative(p,q)<=t for p,q,t in zip(u,v,(.08,.10,.15))) for u,v in middle)
    means = [relative(fmean(u[k] for u,_ in middle),fmean(v[k] for _,v in middle))
             for k in range(3)] if middle else [1,1,1]
    return dict(full=full,inside=hits,balanced=ok and hits>=15 and
                all(value<=tol for value,tol in zip(means,(.05,.08,.10))))


def contrast(takes, validated):
    require(len(takes)==len(validated)==4 and "".join(t["arm"] for t in takes) in ("ABBA","BAAB"),
            "A single balanced diagnostic launch is required")
    flags = set()
    for t,v in zip(takes,validated):
        s = v["timing"]
        if not s["calibrated"] or s["focusVerified"] is not True or s["pauses"] or s["blankSeconds"]:
            flags.add("focus, clock or continuity")
        if s["overBudget"] or s["posePct"]<1 or s["split"]:
            flags.add("budget or pose evidence")
        if t["sampled"]<24 or not 18<=t["samplePct"]<=26:
            flags.add("sample coverage")
        if t["arm"]=="B" and not t["children"]:
            flags.add("no child opportunity")
        if t["flags"].get("carried"):
            flags.add("unexpected carry trial")
    comparisons = []
    for left in (0,2):
        a,b = sorted((left,left+1),key=lambda i:takes[i]["arm"])
        u,v = takes[a],takes[b]
        balance = workload(validated[a]["timing"]["workload"],validated[b]["timing"]["workload"])
        if not balance["balanced"]:
            flags.add("workload")
        # Total variation over mutually exclusive light command paths.
        tv = .5*sum(abs(u["eyeRoles"].get(k,0)/(2*u["sampled"])-v["eyeRoles"].get(k,0)/(2*v["sampled"]))
                    for k in u["eyeRoles"].keys()|v["eyeRoles"].keys())
        if tv>.10 or abs(u["samplePct"]-v["samplePct"])>3:
            flags.add("sample or path mix")
        for k in ("refPositiveEyes","latePositiveEyes"):
            if abs(u["draws"][k]/(2*u["sampled"])-v["draws"][k]/(2*v["sampled"]))>.10:
                flags.add("screen path mix")
        comparisons.append(dict(order=takes[left]["arm"]+takes[left+1]["arm"],roleTV=num(tv),
                                matching=balance,
                                deltaMs={k:num(v["observerMs"][k]-u["observerMs"][k]) for k in u["observerMs"]}))
    noise = {}
    for key in takes[0]["observerMs"]:
        a,b = [[t["observerMs"][key] for t in takes if t["arm"]==arm] for arm in "AB"]
        aa,bb = abs(a[0]-a[1]),abs(b[0]-b[1])
        delta = fmean(b)-fmean(a)
        peak = max(abs(c["deltaMs"][key]) for c in comparisons)
        # Fail closed when a wide A/A spread would otherwise make agreement trivial.
        ceiling = max(.1,.15*fmean(a))
        if abs(delta)>aa+.000001 or peak>max(.1,2*aa)+.000001 or max(aa,bb)>ceiling+.000001:
            flags.add(key+" perturbation or drift")
        noise[key] = dict(AA=num(aa),BB=num(bb),meanDelta=num(delta),peakAbs=num(peak),spreadCap=num(ceiling),
                          absoluteShiftPlusSpread=num(abs(delta)+max(aa,bb)))
    b0,b1 = (t["nested"] for t in takes if t["arm"]=="B")
    qualified = sorted(k for k in b0.keys() & b1.keys()
                       if min(b0[k]["paddedClear"],b1[k]["paddedClear"])>=MIN_CLEAN)
    # This is only an opportunity count. Different shader paths cannot be pooled.
    return dict(comparisons=comparisons,observerMs=noise,flags=sorted(flags),
                observer="HOLD" if flags else "WITHIN SCREEN",
                paddedCoverageBothB=qualified,
                status="DIAGNOSTIC ONLY",performanceVerdict=None)


def digest(path):
    return sha256(plain(path).read_bytes()).hexdigest()


def receipt(folder):
    meta, _, _ = diagnostic(folder)
    plan = meta["trial"]
    require(plan["variant"] in STAGE_TESTS and plan["stageSchema"]==STAGE_MODEL,
            "A versioned diagnostic plan is required")
    for tag,cap in (("pace",20),("copytime",4),("stagetime",1)):
        files = sorted(folder.glob(tag+"-*.tsv"))
        require(files==[folder/f"{tag}-{i:02}.tsv" for i in range(1,5)] and
                all(0<plain(p).stat().st_size<=cap*MIB for p in files), "Missing or excessive "+tag)
    # The collector writes nonempty stagetime-NN.tsv for *both* arms.
    # stagetime-NN without a suffix is a separate, empty control for A.
    controls(folder, plan)
    return meta


def controls(folder, plan):
    switches = {p.name:p for p in folder.iterdir() if not p.suffix}
    require(set(switches)==set(plan["markers"]) and
            all(plain(p).stat().st_size==0 for p in switches.values()), "Changed diagnostic controls")
    for marker in ("stagetime","lightmarks","admittrace","pace30"):
        expected = {name for name in plan["markers"] if name.startswith(marker+"-")}
        if marker=="stagetime":
            expected.update(f"stagetime-{i:02}.tsv" for i in range(1,len(plan["takes"])+1))
        require({p.name for p in folder.glob(marker+"-*")}==expected,
                "Missing or extra diagnostic marker for "+marker)


def score(directory):
    folder = plain(Path(directory),folder=True)
    meta = receipt(folder)
    plan = meta["trial"]
    # Keep the normal validators. No speed comparison or multi-run pooling.
    checked = summarize(folder,stages=True)
    verified = checked["takes"]
    require(len(verified)==4 and len({v["sourceAtStart"] for v in verified})==1 and
            len({v["timing"]["jobsSha256"] for v in verified})==4, "Moved source or duplicate ledger")
    takes = []
    for i,v in enumerate(verified,1):
        stage = folder/f"stagetime-{i:02}.tsv"
        pace = folder/v["file"]
        jobs = folder/f"copytime-{i:02}.tsv"
        table = read_stage(stage,i,v["arm"])
        item = observe(motion(pace),copy(jobs),table,i,v["arm"],v["eyeSize"],
                       plan["variant"]=="lightmarksAdmission")
        require(digest(pace)==v["sha256"] and digest(jobs)==v["timing"]["jobsSha256"],
                "Take changed during analysis")
        item["inputSha256"] = dict(pace=v["sha256"],copytime=v["timing"]["jobsSha256"],stagetime=digest(stage))
        item["guard4to29"] = {k:v["timing"][k] for k in
            ("focusVerified","calibrated","desktopLimit","traceUs95","pauses","overBudget","split","posePct")}
        takes.append(item)
    identity = {k:meta[k] for k in ("revision","worktreeHash","simSha256","buildConfigSha256","requestedMap")}
    identity.update(condition=plan["variant"],view=plan["views"][0],sourceAtStart=verified[0]["sourceAtStart"],
                    environmentSha256=sha256(json.dumps(meta["environment"],sort_keys=True).encode()).hexdigest(),
                    receiptSha256=digest(folder/"Run.json"))
    return dict(schema=STAGE_MODEL,reader="stage-analysis-1",window=list(WINDOW),guard=[START,END],
                identity=identity,takes=takes,**contrast(takes,verified),
                interpretation="Elapsed spans. Parents include nested work. Other queues, idle and predication remain possible.")
