"""Locate slow stereo submissions and background scene builds on one clock.

Read one session folder. No frame inference across a display gap or a change of
generation. The CPU spans can overlap. They are not accumulated GPU times.
"""
import argparse
import csv
import math
from pathlib import Path
import statistics as stats


def rows(path, required):
    with open(path, encoding='ascii', newline='') as source:
        reader = csv.DictReader(source)
        if not set(required.split()).issubset(reader.fieldnames or []):
            raise ValueError(f'Unexpected header in {path.name}')
        for raw in reader:
            if None in raw or None in raw.values():
                raise ValueError('Incomplete record. Retry after the capture closes.')
            row = {k: float(v) for k, v in raw.items()}
            if row['lost']:
                raise ValueError(f'Dropped timing records in {path.name}')
            yield row


def periods(samples):
    previous = None
    for p in samples:
        if previous and p['generation'] == previous['generation'] and p['frame'] == previous['frame']+1:
            step = p['end'] - previous['end']
            if step > 0:
                yield dict(p, step=step, since=previous['end'], changed=p['scene'] != previous['scene'])
        previous = p


def groups(samples, jobs):
    """Return slow pairs with strictly overlapping work, never just a nearby peak."""
    j = 0
    for p in samples:
        while j < len(jobs) and jobs[j]['end'] <= p['since']:
            j += 1
        k = j
        overlap = []
        while k < len(jobs) and jobs[k]['begin'] < p['end']:
            overlap.append(jobs[k])
            k += 1
        yield p, overlap


def describe(items, keys):
    if not items:
        return
    print('  milliseconds       mean     p50     p95     p99     max')
    for k in keys.split():
        values = sorted(s[k] for s in items)
        print(f'  {k:<16} {stats.mean(values):6.2f}', end='')
        for percentile in (.50, .95, .99, 1):
            print(f' {values[round(percentile*(len(values)-1))]:7.2f}', end='')
        print()


ADOPTION_PARTS = 'surface readers outline separate history casters swap'


def adoptions(path):
    """Contiguous splits of one foreground adoption, in milliseconds."""
    jobs = list(rows(path, 'scene start lost '+ADOPTION_PARTS))
    keys = ADOPTION_PARTS.split()
    for job in jobs:
        if (not all(math.isfinite(job[k]) and job[k] >= 0 for k in keys+['start'])
                or not math.isfinite(job['scene']) or job['scene'] <= 0):
            raise ValueError('Invalid adoption time or scene')
        job['elapsed'] = sum(job[k] for k in keys)
    if any(a['start']+a['elapsed'] > b['start']+.001 for a,b in zip(jobs, jobs[1:])):
        raise ValueError('Overlapping scene adoptions')
    return jobs


def scene_cost(path):
    if not path.is_file():
        return
    scenes = adoptions(path)
    if not scenes:
        print('No completed foreground adoptions.')
        return
    # Do not discard a cold start by rounding it out of a percentile.
    print(f'{len(scenes)} foreground adoptions. First 100 by order of adoption')
    first = scenes[:100]
    for key in ('elapsed','outline'):
        peak = max(first, key=lambda x: x[key])
        print(f"  highest {key} {peak[key]:.3f} ms, scene {peak['scene']:.0f}")
    print('All foreground adoptions')
    describe(scenes, 'elapsed '+ADOPTION_PARTS)


def report(path, threshold=22.22):
    jobs = list(rows(path/'builders.csv', 'begin end program image buffer block links lost'))
    pairs = list(rows(path/'pairs.csv', 'end generation age frame scene eyes flush lost'))
    if not jobs or len(pairs)<2:
        raise ValueError('Need both stereo submissions and completed builds.')
    for b in jobs:
        b['length'] = b['end']-b['begin']
        if b['length']<0:
            raise ValueError('Invalid builder interval')
    if any(a['end']>b['begin'] for a,b in zip(jobs,jobs[1:])):
        raise ValueError('Overlapping builders need separate capture sessions.')
    intervals = list(periods(pairs))
    if not intervals:
        raise ValueError('No continuous pair intervals')
    slow = [p for p in intervals if p['step']>threshold]
    print(f'{len(intervals)} comparable of {len(pairs)-1} intervals, {len(slow)} over {threshold:.2f} ms.')
    describe(intervals, 'step wait setup eyes flush acquire launch submit age')
    print(f"{len(jobs)} builds, {sum(b['links']>0 for b in jobs)} prepared new layouts.")
    if 'baked' in jobs[0]:
        baked = sum(b['baked'] for b in jobs)
        total = sum(b['links'] for b in jobs)
        if any(b['baked'] > b['links'] for b in jobs):
            raise ValueError('Built-in count exceeds total layout additions')
        if 'early' in jobs[0]:
            if any(b['baked']+b['early']>b['links'] for b in jobs):
                raise ValueError('Early and built-in counts exceed layout additions')
            early=sum(b['early'] for b in jobs)
            print(f"{baked:.0f} built-in, {early:.0f} prepared before use, "
                  f"{total-baked-early:.0f} added on demand.")
        else:
            print(f"{baked:.0f} built-in, {total-baked:.0f} dynamic additions to scene caches.")
    describe(jobs, 'length program prepare lookup gs vs ps buffer image block')
    scene_cost(path/'adoptions.csv')
    common = list(groups(slow, jobs))
    print(f"Overlapping a build {sum(bool(g) for _,g in common)}, "
          f"including new layouts {sum(any(b['links'] for b in g) for _,g in common)}.")
    print('  frame scene  gap  eyes flush launch age | overlapping builds (scene, ms, layouts)')
    for p,g in sorted(common, key=lambda entry:-entry[0]['step'])[:8]:
        near = ' '.join(f"{b['scene']:.0f},{b['length']:.1f},{b['links']:.0f}" for b in g)
        print(f"  {p['frame']:5.0f} {p['scene']:5.0f} {p['step']:5.1f} {p['eyes']:5.1f} "
              f"{p['flush']:5.1f} {p['launch']:5.1f} {p['age']:4.0f} | {near or '-'}")
    print('  slow builds   time    program prepare lookup GS-create buffer  image   block   new')
    for b in sorted(jobs, key=lambda entry:-entry['length'])[:6]:
        print(f"    {b['scene']:7.0f}  {b['length']:7.2f}  {b['program']:7.2f} {b['prepare']:7.2f} "
              f"{b['lookup']:6.2f}  {b['gs']:6.2f} {b['buffer']:7.2f} {b['image']:6.2f} "
              f"{b['block']:7.2f} {b['links']:4.0f}")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder',type=Path)
    parser.add_argument('--threshold',type=float,default=22.22)
    args = parser.parse_args()
    report(args.folder,args.threshold)
