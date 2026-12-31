"""Test the old sparse Geometry serial against denser measurements. All input stays local.

H026 is one already recorded headset interval. X014 uses three older strict-clock sessions.
No new game run. The two clocks overlap and their boundaries must remain independent.
"""
from __future__ import annotations
import argparse
import re
from bisect import bisect_left,bisect_right
from collections import Counter
from datetime import datetime,timedelta
from pathlib import Path
from corpus import HERE,jstr,sha
from economy import reserve,regular,plain
from history import digest,require

CUT = (83699,926871)
PREFIX = 'd495a48138aa5a29f49f1acc975dc423c4e0197ea2dd26ff113cbf4eea03d96b'
SESSION = '5ad4867c0a4a1e2430bd3eececb1b250b77863e128bd3512406bc604dd3ad18d'
SESSIONS = {83:6,92:4,93:4}
LOG = re.compile(r'^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3})\s+\[(?:GW2 VR|Host)\]\s+\[INFO\]\s+(.+)')
SERIAL = re.compile(r'Geometry (\d+)\. Eligible')
TOTAL = re.compile(r'XR totals at (\d+) ms\. Nonempty frames (\d+), projection pairs (\d+), both-eye pixels (\d+)\.')


def ms(a,b):
    return round((b-a).total_seconds()*1000)


def parse(b):
    for line in b.decode('utf-8','replace').splitlines():
        if m:=LOG.match(line):yield datetime.fromisoformat(m[1]),m[2]


def rate(n,millis):
    require(millis>0 and n>=0,'counter reset or invalid duration')
    return round(n*1000/millis,4)


def window(points,first,last):
    a,b=points[first],points[last]
    n=ms(a[0],b[0])
    steps=b[1]-a[1]
    return dict(indices=[first,last],wallMs=n,serialSteps=steps,serialHz=rate(steps,n))


def xrw(points,first,last):
    a,b=points[first],points[last]
    ticks,frames,pairs,pixels=[v-u for u,v in zip(a[1:],b[1:])]
    return dict(indices=[first,last],tickMs=ticks,wallMs=ms(a[0],b[0]),nonempty=frames,
                nonemptyHz=rate(frames,ticks),projectionPairs=pairs,pairHz=rate(pairs,ticks),
                pixels=pixels,meanPixelsPerPair=round(pixels/pairs,2))


def input_file(path):
    regular(path.parent)
    require(plain(path.lstat()) and path.is_file(),'Expected an ordinary evidence file')
    return path


def player(lab):
    file=input_file(lab/'pre-delta81-GW2VR.log')
    full=file.read_bytes()
    start,stop=CUT
    require(len(full)==stop and sha(full[:start])==PREFIX and sha(full[start:])==SESSION,'Unexpected recording')
    with input_file(lab/'delta81'/'GW2VR.log').open('rb') as f:
        require(f.read(stop)==full,'Source continuity is broken')
    rows=list(parse(full[start:]))
    require(sum('GW2VR 0.9.51.26 starts' in s for t,s in rows)==1,'Unexpected build count')
    require(sum('OpenXR stereo active at 3036 x 3036 per eye. Scale 100%' in s for t,s in rows)==1,'Unknown eye size')
    all_points=[(t,int(m[1])) for t,s in rows if (m:=SERIAL.match(s))]
    begin,=[j for j,(_,n) in enumerate(all_points) if n==90 and j+34<len(all_points) and all_points[j+34][1]==4106]
    points=all_points[begin:begin+35]
    a,z=points[0][0],points[-1][0]
    require(all(t<u and n<k for (t,n),(u,k) in zip(points,points[1:])),'Serial boundary')
    near=[(t,s) for t,s in rows if a<=t<=z+timedelta(seconds=2)]
    marks=[(t,*map(int,m.groups())) for t,s in near if (m:=TOTAL.match(s))]
    require(len(marks)==35,'XR window mismatch')
    maps=Counter(m[1] for t,s in near if s.startswith('Cone steering') and (m:=re.search(r'Map (\d+),',s)))
    require(maps=={'1043':34,'0':1},'Map samples changed')
    flags={'Focus returned':'focus-restored','Geometry suspended for the world map':'suspended',
           'Geometry resumed':'resumed','Geometry paused':'paused','OpenXR stereo active':'new-xr'}
    events=[(ms(a,t),kind) for t,s in near for prefix,kind in flags.items() if s.startswith(prefix)]
    require([k for _,k in events]==['focus-restored','focus-restored','suspended','resumed'],'Interruption changed')
    require(events[-1][0]<ms(a,points[9][0]),'Interruptions beyond segment')
    return dict(id='H026',title='Player 0.9.51.26 at 100% with 35 sparse observations and two submission counters',
        kind='real runtime, application log',method='reference/tools/serial.py',version='0.9.51.26',
        evidence=dict(prefixSha256=PREFIX,sessionSha256=SESSION,cut=CUT,fullSha256=sha(full),alsoPrefixOfNext=True),
        eye=[3036,3036],scalePct=100,maps=maps,modeReports=sum(s.startswith('Fixed Mode.') for t,s in near),
        columns=['wallMsFromStart','serial'],samples=[(ms(a,t),n) for t,n in points],
        serialWindows=[window(points,*p) for p in [(0,34),(0,8),(9,34),(9,21),(21,34)]],
        xrColumns=['wallMsFromStart','tickMsFromXrStart','nonempty','projectionPairs','bothEyePixels'],
        xrSamples=[(ms(a,t),tick-marks[0][1],n,p,px) for t,tick,n,p,px in marks],
        xrWindows=[xrw(marks,*p) for p in [(0,34),(0,8),(9,34),(9,21),(21,34)]],
        interruptions=events,limits='Application serial progression across sparse samples. Focus and world map interrupt the full interval. Neither successful new-world counts, per-frame latency, physical scanout nor other maps follow from this log.')

def changes(times,scenes,a,z):
    # Both rows must be inside the serial log interval. A scene visible on entry
    # is not a fresh transition. Do not compare through a dropped row of id 0.
    lo,hi=bisect_right(times,a),bisect_left(times,z)
    require(hi-lo>=2,'Insufficient frames')
    vals=scenes[lo:hi]
    require(all(n>0 for n in vals),'Gap in active range')
    steps=[v-u for u,v in zip(vals,vals[1:])]
    require(min(steps)>=0,'Sequence break')
    return sum(d>0 for d in steps),sum(max(0,d-1) for d in steps)


def take(day,i,rows,path,base=None):
    b=input_file(path).read_bytes()
    table=b.splitlines()
    head=table[0].split()
    idx=[head.index(key) for key in (b's',b'submit',b'sdScene')]
    bound=[head.index(key) for key in (b'scene',b'projected',b'geometry',b'ease')]
    route=[]
    times,submits,scenes=[],[],[]
    for row in table[1:]:
        fields=row.split()
        require(len(fields)==len(head),'Short pace row')
        s,p,u=[fields[j] for j in idx]
        if float(s)<0:
            require(not times,'Unexpected return to warmup')
            continue
        times.append(float(s)*1000)
        submits.append(float(p))
        scenes.append(int(u))
        route.append(tuple(int(fields[j]) for j in bound))
    require(all(t<u for t,u in zip(times,times[1:])),'Rig clock discontinuity')
    require(29600<=times[-1]<=30800,'Not a complete take')
    # Use the recorded offset after first ingest. A faithful archive copy may
    # have different file metadata and the reader may live in another time zone.
    if base is not None:
        begin=rows[0][0]+timedelta(microseconds=base)
    else:
        begin=datetime.fromtimestamp(path.stat().st_mtime)-timedelta(milliseconds=times[-1])
    offset=round((begin-rows[0][0]).total_seconds()*1000000)
    l=[((t-begin).total_seconds()*1000,int(m[1])) for t,s in rows
       if (m:=SERIAL.match(s)) and begin<t<begin+timedelta(milliseconds=times[-1])]
    require(len(l)==2,f'Expected two marks in {day}/{i}, got {len(l)}')
    (a,start),(z,end)=l
    for j in range(bisect_right(times,a),bisect_left(times,z)):
        value,projected,geometry,ease=route[j]
        require(value==scenes[j] and projected==geometry==1 and ease in (1,2),'Selection identity or route')
    ticks=[(round((t-begin).total_seconds()*1000,3),int(m[1])) for t,s in rows
           if (m:=TOTAL.match(s)) and begin<t<begin+timedelta(milliseconds=times[-1])]
    require(len(ticks)>=2,'Missing XR anchor')
    # A second alignment estimates submit times relative to the reported
    # tick count. Quantization and clock drift mean these are sensitivity cases.
    submitToS=sorted(u-t for t,u in zip(times,submits))[len(times)//2]
    offsets=[round(n-t-submitToS,3) for t,n in ticks]
    sweep=(-33.333,-22.222,-11.111,0,11.111,22.222,33.333)
    sampled=[changes(times,scenes,a+d,z+d) for d in sweep]
    variants=[changes(times,scenes,a+d,z+d) for d in offsets]
    exact,skipped=sampled[3]
    return dict(delta=day,take=i,paceSha256=sha(b),startUsSinceLog=offset,boundsMs=[round(a,3),round(z,3)],
                serial=[start,end],serialSteps=end-start,changes=exact,skips=skipped,
                errorHz=round((end-start-exact)*1000/(z-a),5),
                sweepCounts=[p[0] for p in sampled],tickOffsetsMs=offsets,tickCounts=[p[0] for p in variants],
                maxSkipsAcrossOffsets=max(p[1] for p in sampled+variants))


def compare(lab,known=None):
    files=[]
    results=[]
    prior={(t['delta'],t['take']):t['startUsSinceLog'] for t in (known or {}).get('observations',[])}
    for d,n in SESSIONS.items():
        root=regular(lab/f'delta{d}')
        log=input_file(root/'GW2VR.log')
        files.append(dict(delta=d,logSha256=digest(log)))
        rows=list(parse(log.read_bytes()))
        for i in range(1,n+1):
            results.append(take(d,i,rows,root/f'pace-{i:02}.tsv',prior.get((d,i))))
    return dict(id='X014',title='Old log serial versus selected pair changes across fourteen strict-clock windows',
        kind='derived from simulator',method='reference/tools/serial.py',
        scope='3036 square, one ten-second interval per take. No test of relaxed backoff, actual headset delivery or other hardware.',
        firstAlignment='Retained pace last-write minus final s anchored to first parsed session row. Times stored relative to that origin.',
        sensitivity='Repeat the relative window with the seven shifts in sweepMs and separately with offsets from nearby XR tick reports. The latter are checks of clock compatibility only.',
        sweepMs=[-33.333,-22.222,-11.111,0,11.111,22.222,33.333],
        logs=files,observations=results)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('lab',type=Path)
    p.add_argument('--init',action='store_true',help='First ingest with original file timestamps and local zone only')
    args=p.parse_args()
    lab=regular(args.lab)
    sub='events/serial-crosscheck.jsonl'
    record=HERE/sub
    if args.init:
        require(not record.exists(),'Already recorded')
        prior=None
    else:
        import json
        prior=json.loads(record.read_text('utf-8').splitlines()[1])
    h=player(lab)
    x=compare(lab,prior)
    data=jstr(h)+'\n'+jstr(x)+'\n'
    if args.init:
        with reserve(source=len(data.encode())) as writer:
            require(not record.exists(),'Would replace evidence')
            writer.write('source',sub,data)
    require(record.read_text('utf-8')==data,'Comparison differs')
    print('H026',h['serialWindows'][2],h['xrWindows'][2])
    print('X014',Counter(t['serialSteps']-t['changes'] for t in x['observations']),sha(data.encode()))


if __name__=='__main__':main()
