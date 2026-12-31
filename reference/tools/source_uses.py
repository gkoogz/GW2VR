"""U092/U095/U096. Inspect only the pinned, closed timing records. No files written.

Usage: python -I -B source_uses.py ARCHIVE > reviewed-output.jsonl
ARCHIVE contains delta92, delta95 and delta96. Use --only 92 95 for the initial screen.
--check PATH verifies a retained projection. With no ARCHIVE, verify only the published
record's digest and internal joins. Standard library only. Keep raw material private.
"""
from __future__ import annotations

import argparse
from bisect import bisect_left, bisect_right
from collections import Counter, namedtuple
from datetime import datetime
import hashlib
from io import BytesIO
import json
import math
from pathlib import Path
import re
import stat
from statistics import fmean, median
import sys

# SHA-256 of the concatenated original bytes in META order. Each closed score
# supplies the digest of each pace/job file. No other files or scans are needed.
META = ('closed.json', 'Run.json', 'restored.json', 'score.json', 'ThisSession.log')
PINS = {
    92: ('desktop30', '602c0ab529e957be658d92baca7c0ea78d205f52f8f3cbb810a09b074d7c80e2'),
    95: ('work', '49f47463b73032541cca10eee363c75914a9e7f1c917bebf95dc4ff8ce1c5134'),
    96: ('blank', '65aa1972df1350ce4f4a0859888aca77797743665a6912b8d442b2efd65d3b19'),
}
# Canonical UTF-8 of each public analysis, with no line ending.
PUBLISHED = {
    92: 'd36b1b61aae2b0ee42408e0ebeb835d826ff9fe4388064a6746bb8235c15b708',
    95: 'c193525d36f3c3695a75f60f70da0da8e3bf76792cf5d4b5c32785845b57f504',
    96: '2254f9421378916e287380a22e9cc90b566affdcf09bac2d7a8135b03c1a9f9a',
}
EPS = .002  # text rounding on CPU clocks in ms
SOURCE = 'sdBegan sdSealed sdRead sdPublished sdPicked sdUploaded sdBuilt sdJoined'
GATES = 'sdRequest sdFirst sdDue sdShort'
PACE = ('s submit predict projected geometry thread scene source pair fresh failed w h requestedHz '
        'srOwnLoad srGlance srFenceClock ease panTarget panShown outside interior pose '
        'adTick adBegan adIssued adCompleted adSample adPose adRendered adPlayerSplit sdScene '
        'pcPosts pcDropped pcHudN pcHudDispatchN pcHudLabelsN pcPosePublishN '
        'hbEnable hbUsed hbFallback ' + SOURCE + ' ' + GATES)
COPY = 'eye id issued start end seen copies vertices poses finished handed shift kind limit twice duplicates'
HUD = 'hudN hudProgram hudW hudH hudSceneW hudSceneH hudFlags hudHistory hudLayout'
CHANGED = ('scenesHz', 'pairsHz', 'gameHz', 'displayHz', 'first50', 'first95', 'hold99', 'missedPct')
METHOD = 'source_uses.py · archived numeric receipts and asynchronous component counters'
TITLES = {92: 'Desktop limit', 95: 'Worker charge', 96: 'HUD blank branch'}


def need(value, reason):
    if not value:
        raise ValueError(reason)


def digest(blob):
    return hashlib.sha256(blob).hexdigest()


def encode(record):
    return json.dumps(record, sort_keys=True, separators=(',', ':'), ensure_ascii=False, allow_nan=False)


def rounded(v):
    if isinstance(v, float):
        return round(v, 4)
    if isinstance(v, dict):
        return {k: rounded(x) for k,x in v.items()}
    if isinstance(v, list):
        return [rounded(x) for x in v]
    return v


def ordinary(path, folder=False):
    info = path.lstat()
    check = stat.S_ISDIR if folder else stat.S_ISREG
    need(check(info.st_mode) and not getattr(info, 'st_file_attributes', 0) & 0x400,
         'Expected ordinary local archive data')
    return info


def blob(path, cap, expected=None):
    before = ordinary(path)
    need(0 < before.st_size <= cap, 'Input outside reviewed size limit')
    with path.open('rb') as f:
        data = f.read(cap + 1)
    after = ordinary(path)
    need(len(data) == before.st_size == after.st_size and before.st_mtime_ns == after.st_mtime_ns,
         'Input changed during review')
    need(not expected or digest(data) == expected, 'Changed timing receipt')
    return data


def rows(data, fields, *, ledger=False):
    source = BytesIO(data)
    header = source.readline().decode('ascii').split()
    keys = fields.split()
    need(len(header) == len(set(header)) and set(keys) <= set(header), 'Unknown timing schema')
    indexes = [header.index(k) for k in keys]
    Row = namedtuple('Entry', keys)
    for line in source:
        if ledger and line.rstrip() == b'# dropped 0':
            need(not source.read(1), 'Data beyond end marker')
            return
        tokens = line.split()
        need(len(tokens) == len(header), 'Broken timing row')
        row = Row(*(float(tokens[i]) for i in indexes))
        need(all(map(math.isfinite, row)), 'Nonfinite timing value')
        yield row
    need(not ledger, 'No zero-drop marker')


def quant(values, frac):
    a = sorted(values)
    i = (len(a)-1) * frac
    lo, hi = math.floor(i), math.ceil(i)
    return a[lo] + (a[hi]-a[lo])*(i-lo)


def pairs(seq):
    return zip(seq, seq[1:])


def log_counters(data):
    # Only numeric counters at the last two coverage samples within each timed
    # take. These intervals have their OWN clock. Never assign them to a job.
    header = re.compile(rb'^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3})\s+.*?\[INFO\]\s+'
                        rb'(Timing worker|True VR interface|Nameplates|3D pointer depth)\.(.*)')
    block = {}
    names = {b'True VR interface': ('hudSubmitted', 'hudReady', 'labelsPresent', 'bridgeAdvanced'),
             b'Nameplates': ('namePasses', 'isolated'),
             b'3D pointer depth': ('prefetch', 'sameFrame', 'retarget', 'viewMatched', 'viewCorrected', 'fallback')}
    indexes = {b'True VR interface': (2, 4, 6, 15), b'Nameplates': (0, 1),
               b'3D pointer depth': (0, 1, 2, 3, 4, 5)}
    current = None
    for line in data.splitlines():
        match = header.match(line)
        if not match:
            continue
        timestamp, key, rest = match.groups()
        instant = datetime.fromisoformat(timestamp.decode('ascii'))
        counts = list(map(int, re.findall(rb'\d+', rest)))
        if key == b'Timing worker':
            need(counts == [len(block)+1, 1043, 1043, 1], 'Timing or map identity changed')
            current = block[counts[0]] = {k: [] for k in names}
            start = instant
        elif current is not None:
            t = (instant-start).total_seconds()
            if 0 <= t <= 30:
                current[key].append((t, [counts[i] for i in indexes[key]]))
    need(list(block) == [1, 2, 3, 4], 'Missing timing block')
    result = {}
    for ordinal, tags in block.items():
        metrics, bounds = {}, []
        for k, subset in tags.items():
            need(len(subset) >= 2, 'Missing consumer counters')
            (x, a), (y, b) = subset[-2:]
            need(9 < y-x < 12 and all(i <= j for i,j in zip(a,b)), 'Counter reset or misalignment')
            metrics.update({name: j-i for name,i,j in zip(names[k],a,b)})
            bounds.extend((x, y))
        need(max(bounds[::2])-min(bounds[::2]) < .1 and max(bounds[1::2])-min(bounds[1::2]) < .1,
             'Coverage observations out of phase')
        metrics['logFromTakeMarkerSec'] = [min(bounds), max(bounds)]
        result[ordinal] = metrics
    return result


def receipt(folder, d):
    ordinary(folder, True)
    variant, expected = PINS[d]
    raw = [blob(folder/name, 300000) for name in META]
    need(digest(b''.join(raw)) == expected and raw[0] == raw[1], 'Wrong or changed close, run, restore, score or summary')
    close, _, restore, score = map(json.loads, raw[:4])
    run, = score['runs']
    comp, = score['comparison']
    trial = close['trial']
    need(close['id'] == f'delta{d}' and trial['variant'] == run['variant'] == variant
         and trial['views'] == ['frame:90:100'] and trial['strict'] and trial['repeat']
         and not trial['reverse'] and not trial['orbit'] and trial['glance'] and run['glance']
         and trial['requestedMap'] == run['map'] == 1043 and run['window'] == [4, 29]
         and close['simSha256'] == run['binary'] and close['revision'] == run['revision']
         and close['environment'] == run['environment'] and run['graphicsUnchanged']
         and restore['graphicsUnchanged'] and restore.get('desktopUnchanged', True)
         and len(run['takes']) == 4, 'Wrong launch or restore envelope')
    for i,t in enumerate(run['takes']):
        m = t['timing']
        need((t['arm'],t['pair']) == ('ABBA'[i], 1+i//2) and t['requestedHz'] == 90
             and t['eyeSize'] == '3036x3036' and t['sourceAtStart'] == '2560x1440'
             and t['scalePercent'] == 100 and t['rendering'] == 'worker'
             and t['fenceClock'] and t['glance'] and m['calibrated'] and m['focusVerified']
             and not (m['pauses'] or m['blankSeconds'] or m['overBudget']), 'Bad take')
    return run, comp, log_counters(raw[-1])


def calibrate(j):
    need(j.shift and j.issued <= j.handed <= j.finished <= j.seen and j.start < j.end
         and j.issued-.4 <= j.start-j.shift and j.end-j.shift <= j.seen+.4, 'Unusable clock')
    need(j.eye in (0,1,2) and j.kind in ((1,2,3) if j.eye==2 else (0,))
         and not j.twice and not j.duplicates, 'Unexpected queue stream')
    return j.start-j.shift, j.end-j.shift


def ledger(jobs):
    streams = []
    for eye in (0, 1, 2):
        stream = sorted((j for j in jobs if j.eye == eye), key=lambda j:j.issued)
        need(stream and all(a.id+1 == b.id and a.finished <= b.issued for a,b in pairs(stream)),
             'Discontinuous stamp IDs or overlapping CPU submissions')
        streams.append(stream)
    for j in jobs:
        calibrate(j)
    return streams


def contained(games):
    starts, ends = [g.issued for g in games], [g.finished for g in games]
    def find(start, seal):
        need(start <= seal, 'Reversed source interval')
        return games[bisect_left(ends,seal-EPS):bisect_right(starts,start+EPS)]
    return find


def source_index(visible, games):
    # Use every projected receipt before and after score boundaries.
    find = contained(games)
    intervals, pose, worlds, uncertain = {}, set(), {}, set()
    missing = Counter()
    for r in visible:
        if not r.adSample or r.adSample in intervals:
            continue
        hits = find(r.adSample, r.adSample)
        intervals[r.adSample] = len(hits)
        if len(hits)==1:
            pose.add(hits[0].id)
    by_scene = {}
    for r in visible:
        sid = r.sdScene
        if sid in by_scene:
            need(by_scene[sid] == chain(r), 'Changed immutable scene timing')
            continue
        by_scene[sid] = chain(r)
        hits = find(r.sdBegan, r.sdSealed)
        if len(hits) == 1:
            need(hits[0].id not in worlds, 'Two scenes assigned to one job')
            worlds[hits[0].id] = (sid, r.submit)
        else:
            outside = r.sdBegan < games[0].issued or r.sdSealed > games[-1].finished
            missing['edge' if outside else 'ambiguous' if hits else 'noJob'] += 1
            uncertain.update(j.id for j in hits)
    ordered = sorted(worlds)
    need(ordered and all(worlds[a][0] < worlds[b][0] for a,b in pairs(ordered)), 'Scene order changed')
    def classify(job):
        j = job.id
        if j in worlds:
            return 'world'
        if j < ordered[0] or j > ordered[-1]:
            return 'edge'
        i = bisect_left(ordered, j)
        if worlds[ordered[i-1]][0]+1 != worlds[ordered[i]][0]:
            return 'gap'
        if j in uncertain or job.vertices:
            return 'ambiguous'
        return 'candidate'
    states = {j.id:classify(j) for j in games}
    evidence = dict(worlds=len(by_scene), joined=len(worlds), edge=missing['edge'],
                    ambiguous=missing['ambiguous'], noJob=missing['noJob'],
                    poseTimes=len(intervals), poseSingle=sum(n==1 for n in intervals.values()),
                    poseAbsent=sum(n==0 for n in intervals.values()), poseAmbiguous=sum(n>1 for n in intervals.values()))
    return worlds, pose, states, evidence


def chain(r):
    return tuple(getattr(r,k) for k in SOURCE.split())


def worker_index(visible, workers, lo, hi):
    # StereoCycle.match plus the immutable scene and gate checks of SceneDelivery.
    issued = [j.issued for j in workers]
    shown, by_id = [], {}
    last = None
    for r in visible:
        if r.s < .5 or r.s >= 29.7:
            continue
        key = (r.adTick, r.adBegan, r.adIssued, r.adCompleted, r.scene, r.pair,
               r.adSample, chain(r), r.sdRequest, r.sdFirst, r.sdDue, r.sdShort)
        if last and last[0] == r.adTick:
            need(key == last, 'Republished pair changed')
            continue
        if last:
            need(last[0] < r.adTick and last[3] <= r.adBegan+EPS, 'Broken worker order')
        last = key
        ii = bisect_left(issued, r.adBegan-EPS)
        jj = bisect_right(issued, r.adIssued+EPS)
        need(jj == ii+1, 'Missing or ambiguous pair stamp')
        job = workers[ii]
        need(job.id not in by_id and job.kind in (1,2) and job.finished <= r.adIssued+EPS
             and 0 < r.adBegan < r.adIssued <= r.adCompleted <= r.submit+EPS
             and job.end-job.shift <= r.adCompleted+.4 and r.sdJoined <= r.adIssued+EPS
             and all(a <= b+EPS for a,b in pairs(chain(r))) and r.sdBegan > 0
             and 0 < r.sdRequest <= r.adBegan+EPS and 0 < r.sdFirst <= r.sdDue
             and r.sdShort in (0,1), 'Broken pair, source timing or scheduling clocks')
        by_id[job.id] = r
        shown.append((job, r))
    need(shown and shown[0][1].submit < lo < hi < shown[-1][1].submit, 'Insufficient edge context')
    return shown, by_id


def weighted_age(rows):
    # A held submission ages at unit rate. The last record contributes no
    # unobserved interval. Split at scene changes for a second calculation.
    elapsed = rows[-1].submit-rows[0].submit
    total = 0.
    first_age = held = 0.
    anchor = rows[0]
    for a,b in pairs(rows):
        dt = b.submit-a.submit
        need(dt>0 and 0<a.sdBegan<=a.submit, 'Invalid age')
        total += dt*(a.submit-a.sdBegan+dt/2)
        if a.scene != b.scene or b is rows[-1]:
            period = b.submit-anchor.submit
            first_age += period*(anchor.submit-anchor.sdBegan)
            held += period*period/2
            anchor = b
    need(abs(total-first_age-held)<.001, 'Age decomposition mismatch')
    return total/elapsed, first_age/elapsed, held/elapsed


def measure(rows, display, game):
    a0, an = rows[0], rows[-1]
    elapsed = an.submit-a0.submit
    submissions = [j for j in display if a0.submit<j.issued<=an.submit]
    need(len(submissions)==len(rows)-1, 'No complete display match')
    changes, fresh, late, missed, invalid, skips = [], [], 0, 0, 0, 0
    source, held_source = 0, 0
    slack = []
    period = 1000/90
    for (a,b), job in zip(pairs(rows),submissions):
        need(a.submit < job.issued <= job.finished <= b.submit+EPS and a.source<=b.source and
             a.scene<=b.scene and b.fresh==int(b.adTick!=a.adTick), 'Invalid transition')
        need(a.predict<b.predict and a.s<=b.s and a.submit<b.submit, 'Reversed clock')
        slack.append(b.predict-(job.end-job.shift))
        late += slack[-1]<0
        dt = b.predict-a.predict
        if b.submit-a.submit>500 or dt>500:
            invalid += 1
        elif dt>1.5*period:
            missed += min(20,int(dt/period-.5))
        if a.source != b.source:
            source += 1
            held_source += a.scene==b.scene
        if b.fresh:
            fresh.append(b)
        if b.scene != a.scene:
            need(b.fresh and b.sdJoined>=b.adBegan-EPS, 'Changed world on old pair')
            skips += int(b.scene-a.scene-1)
            changes.append(b)
    need(not invalid and len(changes)>=2, 'Frozen or short sample')
    first = [r.submit-r.sdBegan for r in changes]
    holds = [b.submit-a.submit for a,b in pairs(changes)]
    age, origin, held = weighted_age(rows)
    scale = 1000/elapsed
    search = []
    for a,b in pairs(rows):
        target = math.degrees(math.remainder(b.panTarget-a.panTarget,math.tau))
        if abs(target)>.1:
            actual = math.degrees(math.remainder(b.panShown-a.panShown,math.tau))
            search.append(abs(actual-target))
    need(all(0<r.adPose<=r.adSample+EPS and r.adSample<=r.submit+EPS for r in fresh),
         'Missing goal or displayed actor clock')
    rate = dict(displayHz=scale*len(submissions), pairsHz=scale*len(fresh),
                scenesHz=scale*len(changes), gameHz=scale*len(game),
                first50=median(first), first95=quant(first,.95), hold99=quant(holds,.99),
                missed=missed, missedPct=100*missed/(missed+len(submissions)),
                gpuLatePct=100*late/len(submissions), gpuSlack05=quant(slack,.05), skips=skips,
                posePct=100*fmean(bool(r.pose) for r in fresh), actors=fmean(r.adRendered for r in fresh),
                split=sum(r.adPlayerSplit>0 for r in fresh),
                outsidePct=100*fmean(r.outside for r in rows)/2048,
                insidePct=100*fmean(r.interior for r in rows)/1568,
                pan95=round(quant(search,.95),3) if search else None)
    extras = dict(submitIntervals=len(submissions),changed=len(changes),fresh=len(fresh),
                  late=late, sourceStep=int(an.source-a0.source), sourceChanges=source,
                  whileHeld=held_source, weightedMs=age, originMs=origin, holdTermMs=held,
                  elapsedMs=elapsed, actorGoalAge50=median(r.submit-r.adSample for r in fresh),
                  actorBlendAge50=median(r.submit-r.adPose for r in fresh),
                  actorGoalAge95=quant([r.submit-r.adSample for r in fresh],.95),
                  actorBlendAge95=quant([r.submit-r.adPose for r in fresh],.95),
                  publicationWait50=median(r.sdPicked-r.sdPublished for r in changes),
                  builtWait50=median(r.sdJoined-r.sdBuilt for r in changes))
    return rate, extras


def union_ms(spans, pad=0.):
    # First take the union. 0.8 ms trims BOTH ends of each disjoint component
    # in the sensitivity test and cannot turn touching spans into a new gap.
    merged = []
    for a,b in sorted(spans):
        if b <= a:
            continue
        if merged and a<=merged[-1][1]:
            merged[-1] = merged[-1][0], max(b,merged[-1][1])
        else:
            merged.append((a,b))
    return sum(max(0.,b-a-2*pad) for a,b in merged)


def direct_hud(rows):
    if not rows or not hasattr(rows[0], 'hudN'):
        return None
    return dict(dispatch=sum(j.hudN==1 for j in rows),
                namePass=sum(bool(int(j.hudFlags)&8) for j in rows),
                historyBound=sum(j.hudHistory==1 for j in rows),
                accepted=sum(int(j.hudLayout)&3 in (1,2) for j in rows),
                withLabels=sum(bool(int(j.hudLayout)&16) for j in rows),
                modal=sum(int(j.hudLayout)&3==2 for j in rows),
                rejected=sum(int(j.hudLayout)&3==3 for j in rows),
                noResult=sum(j.hudLayout==0 for j in rows))


def no_recorded_activity(j, pose):
    # Necessary exclusion, not sufficient proof of independence. Blank and
    # unknown telemetry are different. Older traces have no direct HUD flag.
    return (not j.vertices and not j.poses and j.id not in pose and
            not getattr(j,'hudN',0))


def opportunity(workers, games, states, pose, by_id, lo, hi):
    # Any GPU worker span wholly within the scoring clock counts once, including
    # zeros. Jobs are selected by GPU intersection, even across CPU window edges.
    jobs = sorted((g.start-g.shift,g.end-g.shift,g) for g in games)
    starts = [a for a,b,g in jobs]
    peak, ends = -math.inf, []
    for a,b,g in jobs:
        peak = max(peak,b)
        ends.append(peak)
    found = {}
    edge = unseen = 0
    for w in workers:
        a,b = w.start-w.shift, w.end-w.shift
        if b<=lo or a>=hi:
            continue
        if a<lo or b>hi:
            edge += 1
            continue
        if w.id not in by_id:
            unseen += 1
        all_game, cand, upper, no_link, residual = [], [], [], [], []
        for x,y,g in jobs[bisect_right(ends,a):bisect_left(starts,b)]:
            v = max(x,a),min(y,b)
            if v[1]<=v[0]:
                continue
            all_game.append(v)
            if states[g.id] != 'world':
                upper.append(v)
                if states[g.id]=='candidate':
                    cand.append(v)
                    if g.id not in pose:
                        no_link.append(v)
                    if no_recorded_activity(g,pose):
                        residual.append(v)
        # Favor the saving and allow removal anywhere within each candidate
        # intersection. Capping by union avoids double-counting covered time.
        budget = min(union_ms(upper), sum(min(1.,y-x) for x,y in upper))
        found[w.id] = dict(spanMs=b-a, allGameMs=union_ms(all_game),
                           candidateMs=union_ms(cand), candidateTrimMs=union_ms(cand,.8),
                           upperMs=union_ms(upper), upperTrimMs=union_ms(upper,.8),
                           noLinkedPoseMs=union_ms(no_link), noRecordedActivityMs=union_ms(residual),
                           cap1PerJobMs=budget, intersected=len(cand))
    need(found, 'No complete worker span')
    result = {k:fmean(r[k] for r in found.values()) for k in next(iter(found.values()))}
    result.update(n=len(found), edge=edge, unmatched=unseen,
                  nonzero=sum(r['candidateMs']>0 for r in found.values()),
                  candidate50=median(r['candidateMs'] for r in found.values()))
    return found, result


def gate_pass(ready, first, cut):
    # With the next earliest gate held fixed, how much earlier could the max
    # of the two necessary times become? No feedback or speed prediction.
    return max(ready,first)-max(ready-cut,first)


def scheduling(shown, found, rows):
    lo, hi = rows[0].submit, rows[-1].submit
    selected = {r.adTick for r in rows}
    own = [(j,r) for j,r in shown if r.adTick in selected]
    need(len(own)==len(selected), 'Selected pair without stamp')
    metrics = []
    missed = 0
    for (j,a), (k,b) in pairs(own):
        need(k.id>j.id and b.scene>=a.scene, 'Pair order')
        if k.id!=j.id+1:
            missed += 1
            continue
        advanced = b.scene!=a.scene
        need(advanced==(k.kind==2) and (not advanced or b.sdJoined >= b.adBegan-EPS)
             and a.adBegan-EPS<=b.sdFirst<=b.adBegan+EPS and lo<b.submit<=hi, 'Gate linkage')
        ready, begin, first = a.adCompleted, b.adBegan, b.sdFirst
        gate = min(begin,max(ready,first))
        scene = min(begin,max(gate,min(b.sdDue,b.sdBuilt) if advanced else b.sdDue))
        gated = max(0.,gate-max(ready,b.sdRequest,b.sdBuilt)) if advanced else None
        timing = dict(advance=advanced, slack=first-ready, floor=gate-ready,
                      pending=scene-gate, other=begin-scene, gated=gated, id=j.id,
                      begin=begin-a.adBegan, pass1=gate_pass(ready,first,1.))
        metrics.append(timing)
    # The first selected pair might have started outside the score interval.
    both = [r for r in metrics if r['id'] in found]
    changed = [r for r in metrics if r['advance']]
    need(changed and both, 'No comparable gates')
    opportunities = [min(found[r['id']]['upperMs'],max(0.,-r['slack'])) for r in both]
    fixed1 = [min(found[r['id']]['cap1PerJobMs'],max(0.,-r['slack'])) for r in both]
    return dict(n=len(metrics), skipped=missed, advanced=len(changed),
                readyBeforeFirst=sum(r['slack']>EPS for r in metrics),
                readyAfterFirst=sum(r['slack']<-EPS for r in metrics),
                allReadyBeforeGate=sum(r['gated']>EPS for r in changed),
                slackMinMs=min(r['slack'] for r in metrics),
                floorMs=fmean(r['floor'] for r in metrics), pendingMs=fmean(r['pending'] for r in metrics),
                otherMs=fmean(r['other'] for r in metrics), cycleMs=fmean(r['begin'] for r in metrics),
                afterRequestAndBuildMs=fmean(r['gated'] for r in changed),
                pass1PerPairMs=fmean(r['pass1'] for r in metrics), both=len(both),
                pass1PerJobMs=fmean(fixed1), passFullUpperMs=fmean(opportunities))


def coverage(rows, games, worlds, states, pose, all_games, hi):
    counts = Counter(states[j.id] for j in games)
    cand = [j for j in games if states[j.id]=='candidate']
    need(cand and all(j.vertices>0 for j in games if states[j.id]=='world'), 'Capture path changed')
    post = {k:int(getattr(rows[-1],k)-getattr(rows[0],k)) for k in
            ('pcPosts','pcDropped','pcHudDispatchN','pcHudLabelsN','pcPosePublishN')}
    need(min(post.values())>=0, 'Producer counter reset')
    by_id = {g.id:g for g in all_games}
    proof = direct_hud(cand)
    if proof is not None:
        proof['successorHistory'] = sum(j.hudN==1 and j.id+1 in by_id and
                                        by_id[j.id+1].hudN==1 and
                                        by_id[j.id+1].hudHistory==1 for j in cand)
    return dict(game=len(games), world=counts['world'], candidate=counts['candidate'],
                edge=counts['edge'], gap=counts['gap'], ambiguous=counts['ambiguous'],
                selectedAfterEnd=sum(states[j.id]=='world' and worlds[j.id][1]>hi for j in games),
                candidatePoseCopies=sum(j.poses>0 for j in cand),
                candidatePoseTime=sum(j.id in pose for j in cand),
                candidateEither=sum(j.poses>0 or j.id in pose for j in cand),
                noRecordedActivity=sum(no_recorded_activity(j,pose) for j in cand),
                candidateHud=proof, asyncCounters=post)


PHASES = ((4,9), (9,15), (15,21), (21,27), (27,29))


def phase_values(rows, shown, found):
    # Each phase keeps only scene changes with prior samples in the same
    # phase. Pair overlap is binned by first display of that pair.
    phases = []
    for start,end in PHASES:
        part = [r for r in rows if start<=r.s<end]
        age = weighted_age(part)[0]
        intervals = [found[j.id]['candidateMs'] for j,r in shown if j.id in found and start<=r.s<end]
        need(intervals, 'Missing motion phase')
        phases.append([len(part), len(intervals), age, fmean(intervals),
                       1000*sum(a.scene!=b.scene for a,b in pairs(part))/(part[-1].submit-part[0].submit)])
    return phases


def analyze(folder, d, n, take, log):
    label = take['arm']
    pace = list(rows(blob(folder/f'pace-{n:02}.tsv', 12000000, take['sha256']), PACE))
    jobs = list(rows(blob(folder/f'copytime-{n:02}.tsv', 2000000, take['timing']['jobsSha256']),
                     COPY+(' '+HUD if d==96 else ''), ledger=True))
    games, display, workers = ledger(jobs)
    active = [r for r in pace if r.s>=0]
    need(0<=active[0].s<.1 and 29.9<=active[-1].s<31 and
         all(r.projected and r.thread and r.geometry and not r.failed and r.scene==r.sdScene>0
             and r.adTick>0 and r.w==r.h==3036 and r.requestedHz==90 for r in active)
         and all(a.s<b.s and a.submit<b.submit and a.scene<=b.scene for a,b in pairs(active)),
         'Missing, discontinuous or incompatible projections')
    base = [r for r in active if 4<=r.s<29]
    need(all(r.srOwnLoad and r.srGlance and r.srFenceClock and r.ease in (0,1,2) for r in base),
         'Focus, motion recipe or pressure unavailable')
    worlds, pose, states, links = source_index(active, games)
    shown, by_id = worker_index(active, workers, base[0].submit, base[-1].submit)
    for start,end,expected in ((4,5.5,0),(7,26,30 if d==92 and label=='B' else 0),(27.5,29,0)):
        marks = [r.submit for r in base if start<=r.s<end]
        need({g.limit for g in games if marks[0]<g.issued<marks[-1]}=={expected}, 'Desktop limiter exposure')
    need(all(r.hbEnable==int(d==96 and label=='B') for r in base), 'Blank switch mismatch')
    if d==96:
        expected = 1 if label=='A' else 2
        need(all(g.hudN in (0,1) and (not g.hudN or
                 (g.hudProgram==expected and g.hudW==g.hudSceneW==2560 and g.hudH==g.hudSceneH==1440
                  and g.hudHistory in (0,1) and int(g.hudLayout) in (0,1,2,3,5,6,9,10,13,14,17,18,21,22,25,26,29,30)))
                 for g in games if base[0].submit<g.issued<=base[-1].submit), 'Unexpected direct HUD evidence')
        need(base[-1].hbFallback==base[0].hbFallback, 'HUD fallback')
    windows = []
    for start,end in ([(4,29),(6,27)] if d==92 else [(4,29)]):
        scope = [r for r in base if start<=r.s<end]
        lo, hi = scope[0].submit, scope[-1].submit
        game = [j for j in games if lo<j.issued<=hi]
        rate, extra = measure(scope, display, game)
        if start == 4:
            for key,value in rounded(rate).items():
                need(value==take['timing'][key], 'Reference score mismatch on '+key)
        found, overlap = opportunity(workers, games, states, pose, by_id, lo, hi)
        gate = scheduling(shown, found, scope)
        consumer = coverage(scope, game, worlds, states, pose, games, hi)
        summary = dict(sec=[start,end], score=rate, age=extra, overlap=overlap,
                       schedule=gate, consumers=consumer, limit30=sum(g.limit==30 for g in game),
                       ease2Rows=sum(r.ease==2 for r in scope))
        if start == 4:
            summary['phases'] = phase_values(scope,shown,found)
        windows.append(summary)
    return rounded(dict(take=n, arm=label, logDeltas=log, allReceipts=links, jobs=len(jobs),
                        windows=windows))


def compare(control, variant):
    def change(group, name):
        return round(variant[group][name]-control[group][name],4)
    delta = {k:change('score',k) for k in (*CHANGED,'gpuLatePct','gpuSlack05','insidePct','outsidePct')}
    delta.update({k:change('age',k) for k in ('weightedMs','originMs','holdTermMs','publicationWait50','builtWait50',
                                              'actorGoalAge50','actorBlendAge50','actorGoalAge95','actorBlendAge95')})
    delta.update({k:change('overlap',k) for k in ('spanMs','candidateMs','candidateTrimMs','upperMs','noLinkedPoseMs')})
    delta.update({k:change('schedule',k) for k in ('cycleMs','floorMs','pendingMs','afterRequestAndBuildMs')})
    return dict(sec=control['sec'], change=delta)


def event(root, d):
    folder = root/f'delta{d}'
    run, comp, logs = receipt(folder, d)
    takes = [analyze(folder,d,i,t,logs[i]) for i,t in enumerate(run['takes'],1)]
    diffs = []
    for pair, (a,b) in enumerate(((0,1),(3,2))):
        for control, variant in zip(takes[a]['windows'],takes[b]['windows']):
            row = compare(control, variant)
            if row['sec']==[4,29]:
                for k in CHANGED:
                    need(abs(row['change'][k]-comp['pairs'][pair][k])<.00011, 'Stored comparison mismatch')
            diffs.append(dict(pair=pair+1, A=a+1, B=b+1, **row))
    return dict(id=f'U0{d}', recordType='analysis', title=TITLES[d]+' and uses of game jobs outside selected worlds',
                event=f'D0{d}', variant=PINS[d][0], questions=['Q-003','Q-004','Q-005','Q-006'],
                observer='GW2 with simulated OpenXR, strict 90 Hz, fixed, 3036 square, glance, map 1043, native source',
                method=METHOD, receiptSet=PINS[d][1], sourceRevision=run['revision'],
                matchedSeconds=comp['matchedSeconds'], original=comp['decision'],
                logScope='Differences of asynchronous session counters at two samples per take, no alignment to score windows.',
                phaseSeconds=list(map(list,PHASES)),
                phaseFields=['rows','spansByFirstDisplay','weightedMs','candidateMs','scenesHz'],
                limits='Overlap is elapsed, not saved GPU cost. Fixed first gate excludes feedback. Positive pose and HUD stamps are work, not proof of visible use. Pointer and name samples do not prove a particular job safe. No images or hardware display observations.',
                observations=takes, contrasts=diffs)


def validate(record, d):
    need(record['id']==f'U0{d}' and record['receiptSet']==PINS[d][1] and
         record['variant']==PINS[d][0] and len(record['observations'])==4, 'Wrong record identity')
    takes = record['observations']
    for n,t in enumerate(takes):
        need(t['take']==n+1 and t['arm']=='ABBA'[n] and
             [w['sec'] for w in t['windows']]==([[4,29],[6,27]] if d==92 else [[4,29]]), 'Order or scope changed')
        l = t['allReceipts']
        need(l['worlds']==l['joined']+l['edge']+l['ambiguous']+l['noJob'] and
             l['poseTimes']==l['poseSingle']+l['poseAmbiguous']+l['poseAbsent'], 'Join denominator mismatch')
        for w in t['windows']:
            o, g, c, age = w['overlap'], w['schedule'], w['consumers'], w['age']
            need(c['game']==sum(c[k] for k in ('world','candidate','edge','gap','ambiguous'))
                 and 0<=c['candidatePoseTime']<=c['candidateEither']<=c['candidate']
                 and 0<=c['noRecordedActivity']<=c['candidate']-c['candidateEither'], 'Candidate denominator mismatch')
            if d==96:
                h = c['candidateHud']
                need(h['accepted']+h['rejected']+h['noResult']==c['candidate']
                     and 0<=h['withLabels']<=h['accepted']<=h['dispatch']<=c['candidate']
                     and h['successorHistory']<=h['dispatch'], 'HUD denominator mismatch')
            else:
                need(c['candidateHud'] is None, 'Invented direct HUD evidence')
            need(0<=o['candidateTrimMs']<=o['candidateMs']<=o['upperMs']<=o['allGameMs']<=o['spanMs']
                 and 0<=o['noRecordedActivityMs']<=o['noLinkedPoseMs']<=o['candidateMs']
                 and 0<=o['cap1PerJobMs']<=o['upperMs'], 'Overlap order violation')
            need(g['readyBeforeFirst']+g['readyAfterFirst']<=g['n'] and
                 g['allReadyBeforeGate']<=g['advanced']<=g['n'] and 0<g['both']<=min(o['n'],g['n'])
                 and 0<=g['pass1PerJobMs']<=g['passFullUpperMs']
                 and (g['slackMinMs']<0 or g['passFullUpperMs']==0), 'Gate denominator mismatch')
            need(abs(age['weightedMs']-age['originMs']-age['holdTermMs'])<=.00011, 'Age sum mismatch')
    rebuilt = [dict(pair=i+1,A=a+1,B=b+1,**compare(x,y)) for i,(a,b) in enumerate(((0,1),(3,2)))
               for x,y in zip(takes[a]['windows'],takes[b]['windows'])]
    need(record['contrasts']==rebuilt, 'Contrast mismatch')
    need(digest(encode(record).encode('utf-8'))==PUBLISHED[d], 'Published output differs')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path, nargs='?')
    parser.add_argument('--only', type=int, nargs='+', choices=tuple(PINS), default=list(PINS))
    parser.add_argument('--check', type=Path, help='Compare retained JSONL or verify its digest and joins offline')
    args = parser.parse_args()
    need(args.archive or args.check, 'Supply archive or --check')
    need(len(set(args.only))==len(args.only), 'Duplicate selection')
    if args.archive:
        root = args.archive.absolute()
        for p in (root,*root.parents):
            ordinary(p, True)
    if args.check:
        data = blob(args.check, 192000).decode('utf-8').splitlines()
        stored = [json.loads(line) for line in data]
        index = {r['id']: r for r in stored}
        need(len(index)==len(stored) and set(index)<={f'U0{d}' for d in PINS}, 'Unexpected records')
    output = []
    for d in args.only:
        r = event(root,d) if args.archive else index[f'U0{d}']
        validate(r,d)
        if args.check:
            need(encode(r)==encode(index[f'U0{d}']), 'Archive and projection differ')
        output.append(encode(r))
    if args.check:
        print('Confirmed',len(output),'records,',len(output)*4,'takes,',
              'full raw recomputation' if args.archive else 'published digest and joins only')
    else:
        sys.stdout.buffer.write(('\n'.join(output)+'\n').encode('utf-8'))


if __name__=='__main__':
    try:
        main()
    except (KeyError,IndexError,OSError,UnicodeError,ValueError,TypeError) as exc:
        # Do not disclose private file paths, log contents or malformed input values.
        print('Refused:',str(exc) if type(exc) is ValueError and str(exc).isprintable() and
              len(str(exc))<90 and ':' not in str(exc) else 'incompatible or inaccessible evidence',
              file=sys.stderr)
        sys.exit(2)
