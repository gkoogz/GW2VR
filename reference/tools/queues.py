"""Recompute what the headset draw waits behind and what the pacing charges, from kept timing recordings.

Reads local pace and copytime files only. No simulator, display, install, environment change or game launch.
Times are milliseconds. Card times are moved to the processor clock with the recorded shift of each row.
"""
from __future__ import annotations
import argparse
import bisect
import json
import re
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from corpus import HERE, jstr, sha
from economy import reserve, regular
from history import digest, require

WINDOW = (4., 26.)     # take seconds, after start-up and before the end of the prescribed motion
GUARD = 3.             # a draw counts as late when it finishes after the period minus this
PLAN = {80: 6, 81: 4, 83: 6, 92: 4, 93: 4, 95: 4}
TREATED = {('delta83', n) for n in (2, 3, 4, 5)} | {(f'delta{d}', n) for d in (92, 93, 95) for n in (2, 3)}


def q(a, f):
    a = sorted(a)
    return a[min(len(a)-1, int(f*len(a)))] if a else 0.


def mean(a):
    return sum(a)/len(a) if a else 0.


def table(path, names):
    with path.open(encoding='utf-8', errors='replace') as f:
        head = f.readline().split()
        at = [head.index(n) for n in names]
        for line in f:
            p = line.split()
            if len(p) < len(head):continue
            try:yield [float(p[i]) for i in at]
            except ValueError:continue


def overlap(a, b, s, e):
    return max(0., min(b, e)-max(a, s))


def one(job):
    folder, n = job
    folder = Path(folder)
    pace, jobs = folder/f'pace-{n:02}.tsv', folder/f'copytime-{n:02}.tsv'
    period = 1000/90 if list(folder.glob(f'ninety-{n:02}*')) else 0.
    require(period > 0, 'Only the 90 Hz takes are covered')
    game, shown, pairs = [], [], []
    for eye, issued, handed, start, end, shift, done in table(jobs, 'eye issued handed start end shift finished'.split()):
        if end > start > 0 and shift:       # shift 0 means that the clocks could not be compared
            (game, shown, pairs)[int(eye)].append((start-shift, end-shift, issued, handed, done))
    for rows in (game, shown, pairs):rows.sort()
    rows = list(table(pace, 's submit predict gpu sdScene sdBegan adBegan adIssued sdDue ease w'.split()))
    inside = [r for r in rows if WINDOW[0] <= r[0] <= WINDOW[1]]
    submits = [r[1] for r in rows]
    starts, begun, asked = [p[0] for p in pairs], [g[0] for g in game], [g[2] for g in game]
    captures = {bisect.bisect_right(asked, t)-1 for t in {r[5] for r in inside if r[5] > 0}}
    draws, openings, late_only = [], [0]*12, 0
    for start, end, issued, handed, _ in shown:
        k = bisect.bisect_left(submits, issued)
        if k == len(rows) or rows[k][1]-issued > 3 or not WINDOW[0] <= rows[k][0] <= WINDOW[1]:continue
        wake = rows[k][2]-period
        j = bisect.bisect_right(starts, handed)
        pair = next((pairs[i] for i in range(j-1, max(-1, j-5), -1) if pairs[i][1] > handed), None)
        j = bisect.bisect_right(begun, handed)
        flat = any(game[i][1] > handed for i in range(max(0, j-6), j))
        draws.append((start-handed, end-start, handed-wake, end-wake, bool(pair), flat))
        if pair and start-handed > .3:
            if start >= pair[1]-.05:late_only += 1
            else:openings[min(11, max(0, int(12*(start-pair[0])/(pair[1]-pair[0]))))] += 1
    limit = period-GUARD
    share = lambda sel, f:round(100*mean([f(d) for d in draws if sel(d)]), 2)
    groups = {'neither': (False, False), 'pairOnly': (True, False), 'gameOnly': (False, True), 'both': (True, True)}
    span0, span1 = min(d[1] for d in shown), max(d[1] for d in shown)
    lo, hi = inside[0][1], inside[-1][1]
    own = [p for p in pairs if lo <= p[0] <= hi]
    spans = [p[1]-p[0] for p in own]
    begins = [b[0]-a[0] for a, b in zip(own, own[1:]) if b[0]-a[0] < 200]
    capture = plain = frames = 0.
    for s, e, *_ in own:
        for i in range(max(0, bisect.bisect_left(begun, s)-6), bisect.bisect_right(begun, e)):
            v = overlap(game[i][0], game[i][1], s, e)
            if i in captures:capture += v
            else:plain += v
            frames += s <= game[i][0] <= e
    # The raw samples of the pacing appear once in the pace file. Match each to the pair it measured.
    sampled, seen, last = set(), 0, 0.
    for r in inside:
        if r[3] > 0 and r[3] != last:
            seen += 1
            j = bisect.bisect_right(starts, r[1])
            i = min(range(max(0, j-6), j), key=lambda x:abs(pairs[x][1]-pairs[x][0]-r[3]), default=None)
            if i is not None and abs(pairs[i][1]-pairs[i][0]-r[3]) < .15:sampled.add(i)
        if r[3] > 0:last = r[3]
    picked = [pairs[i][1]-pairs[i][0] for i in sampled if lo <= pairs[i][0] <= hi]
    rest = [p[1]-p[0] for i, p in enumerate(pairs) if lo <= p[0] <= hi and i not in sampled]
    matched = seen and len(sampled) >= .6*seen
    # A sound shift lets nothing begin on the card before the processor asked for it.
    delays = [g[0]-g[2] for rows in (game, shown, pairs) for g in rows]
    ids = [int(r[4]) for r in inside if r[4] > 0]
    changes = sum(a != b for a, b in zip(ids, ids[1:]))
    seconds = (hi-lo)/1000
    # The player's own rule for a missed interval, a step of the predicted display time.
    steps = [b[2]-a[2] for a, b in zip(inside, inside[1:])]
    missed = sum(int(min(20., v/period-.5)) for v in steps if 1.5*period < v < 500)
    return dict(run=folder.name, take=n, arm='treated' if (folder.name, n) in TREATED else 'control',
        eye=int(inside[len(inside)//2][10]), periodMs=round(period, 3), pressure=round(mean([r[9] for r in inside]), 2),
        clock=dict(rows=len(delays), beganBeforeIssue=sum(d < 0 for d in delays), shortestDisplayDelay=round(min(g[0]-g[2] for g in shown), 3)),
        pace=digest(pace), jobs=digest(jobs),
        missedPct=round(100*missed/(missed+len(inside)), 2), scenesHz=round(changes/seconds, 2), skippedIds=ids[-1]-ids[0]-changes,
        draw=dict(count=len(draws), handed50=round(q([d[2] for d in draws], .5), 2), wait50=round(q([d[0] for d in draws], .5), 2),
            wait90=round(q([d[0] for d in draws], .9), 2), wait99=round(q([d[0] for d in draws], .99), 2),
            alone10=round(q([d[1] for d in draws], .1), 2), latePct=share(lambda d:True, lambda d:d[3] > limit),
            latePctIfWaitCappedAt1=share(lambda d:True, lambda d:d[2]+min(d[0], 1)+d[1] > limit)),
        met={k:dict(sharePct=round(100*mean([d[4:] == v for d in draws]), 1), latePct=share(lambda d:d[4:] == v, lambda d:d[3] > limit))
             for k, v in groups.items()},
        openings=dict(twelfths=openings, afterPair=late_only),
        pair=dict(count=len(own), span=round(mean(spans), 2), handedOver50=round(q([p[4]-p[2] for p in own], .5), 2),
            startToStart50=round(q(begins, .5), 2), onCardPct=round(100*sum(spans)/(hi-lo), 1),
            capture=round(capture/len(own), 2), otherGame=round(plain/len(own), 2), gameFramesBegun=round(frames/len(own), 2)),
        sample=dict(oneIn=round(len(rest+picked)/len(picked), 2), sampledSpan=round(mean(picked), 2), otherSpan=round(mean(rest), 2)) if matched and picked else None)


def stages(folder):
    """Cheapest time of each stage per logged window, only from windows inside the takes of one session."""
    ends = [p.stat().st_mtime for p in sorted(folder.glob('pace-*.tsv'))]
    found = {}
    for line in (folder/'GW2VR.log').open(encoding='utf-8', errors='replace'):
        m = re.match(r'(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d)\.\d+ .*GPU parts quiet \d+\..*Per pair, by how often each ran, ([0-9.]+) ms\. (.*)', line)
        if not m:continue
        at = time.mktime(time.strptime(m[1], '%Y-%m-%d %H:%M:%S'))
        n = next((i for i, e in enumerate(ends, 1) if e-20 <= at <= e), 0)
        if not n:continue
        row = {k.strip():float(v) for k, v in re.findall(r'([a-z][a-z0-9 ]*?) ([0-9]+\.[0-9]+)', m[3])}
        found.setdefault(n, []).append(dict(row, total=float(m[2])))
    names = sorted({k for rows in found.values() for r in rows for k in r})
    return [dict(run=folder.name, take=n, arm='treated' if (folder.name, n) in TREATED else 'control', windows=len(rows),
                 ms={k:round(q([r.get(k, 0.) for r in rows], .5), 2) for k in names}) for n, rows in sorted(found.items())]


def generate(lab):
    work = [(str(regular(lab/f'delta{d}')), n) for d, count in PLAN.items() for n in range(1, count+1)]
    with ProcessPoolExecutor(6) as pool:takes = list(pool.map(one, work))
    record = dict(id='A001', title='Headset draw waits, world pair spans and cost samples in 28 rig takes', recordType='analysis',
        observer='GW2 with simulated OpenXR', method='reference/tools/queues.py', windowSec=list(WINDOW), lateAfter='period minus 3 ms',
        clock='card times moved by the shift stored in each row, rows without a shift left out',
        limits='One station, one map in most takes, simulated display. A late draw is not the same as a missed interval in the pacing.',
        observations=takes)
    work = dict(id='A002', title='Quiet stage work of one world pair at full size', recordType='analysis', observer=record['observer'],
        method='reference/tools/queues.py', windowSec='last 20 s of each take',
        limits='Each stage is the minimum over a window of 16 timed pairs, so the stages of one row can come from different pairs. A stage name covers all its draws in both eyes.',
        observations=[row for d in (92, 93, 95) for row in stages(regular(lab/f'delta{d}'))])
    return jstr(record)+'\n'+jstr(work)+'\n'


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('lab', type=Path)
    ap.add_argument('--init', action='store_true', help='First ingest only. Will not overwrite prior evidence.')
    ap.add_argument('--show', action='store_true', help='Print one line per take and write nothing.')
    args = ap.parse_args()
    data = generate(regular(args.lab))
    name = 'events/queue-analysis.jsonl'
    if args.show:
        first, second = map(json.loads, data.splitlines())
        for t in second['observations']:
            print(t['run'], t['take'], t['arm'], t['windows'], t['ms'])
        for t in first['observations']:
            d, p, s = t['draw'], t['pair'], t['sample'] or {}
            print(f"{t['run']:8} {t['take']} {t['arm']:7} {t['eye']} ease {t['pressure']:.1f} scenes {t['scenesHz']:5.2f} skipped {t['skippedIds']:2} missed {t['missedPct']:4.1f}% | late {d['latePct']:5.1f}% "
                  f"capped {d['latePctIfWaitCappedAt1']:.1f}% wait90 {d['wait90']:5.2f} | pair span {p['span']:5.2f} on card {p['onCardPct']:4.1f}% start {p['startToStart50']:5.1f} "
                  f"flat begun {p['gameFramesBegun']:.2f} | late with pair {t['met']['both']['latePct']:4.1f} game only {t['met']['gameOnly']['latePct']:4.1f} | "
                  f"sampled {s.get('sampledSpan', 0):5.2f} others {s.get('otherSpan', 0):5.2f}")
    else:
        if args.init:
            with reserve(source=len(data.encode())) as writer:
                if (HERE/name).exists():raise ValueError('Existing analysis. Use the default check.')
                writer.write('source', name, data)
        require(data == (HERE/name).read_text('utf-8'), 'Recomputed analysis differs')
        print('Rechecked', len(json.loads(data.splitlines()[0])['observations']), 'takes', sha(data.encode()), len(data.encode()), 'bytes')
