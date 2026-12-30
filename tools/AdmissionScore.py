"""Count observed and blocked two-successor openings. No timing decision.
python -I -B tools/AdmissionScore.py FOLDER --take 1 --size 3036
python -I -B tools/AdmissionScore.py --self-test
"""
import argparse
from bisect import bisect_left, bisect_right
from collections import Counter
from hashlib import sha256
import json
import math
from pathlib import Path

QA = 'qaRun qaAtUs qaAdopted qaCaptured qaImported qaConsumed qaFlags'.split()
SRC = 'sdBegan sdSealed sdRead sdPublished sdPicked sdUploaded sdBuilt sdJoined'.split()
PACE = 's submit scene sdScene adBegan adIssued adTick fresh projected geometry thread failed w h workerWidth requestedHz fixedPixels srDemand srSingleLead srSlotBudget srFenceClock srRig srGlance ease'.split()+SRC
JOBS = 'eye id issued finished limit'.split()+QA
OBS,ORD,DUE,WAIT,OPEN,SKIP,REQ,RACE,BUSY,SHADOW,FX = [1<<i for i in range(11)]
EPS = .002


def need(ok,why):
    if not ok:
        raise ValueError(why)


def table(data,keys,jobs=False):
    lines = data.splitlines()
    need(len(lines)>2,'short table')
    if jobs:
        need(lines.pop()==b'# dropped 0','missing zero-drop trailer')
    names = lines[0].decode('ascii').split()
    need(len(set(names))==len(names) and set(keys)<=set(names),'missing or duplicate columns')
    indexes = [(k,names.index(k)) for k in keys]
    for line in lines[1:]:
        cells = line.split()
        need(len(cells)==len(names),'incomplete row')
        row = {k:float(cells[n]) for k,n in indexes}
        need(all(map(math.isfinite,row.values())),'nonfinite row')
        yield row


def validate_job(r,take):
    need(r['eye'] in (0,1,2) and 0<r['issued']<=r['finished'] and
         r['id'].is_integer() and r['id']>0 and all(r[k].is_integer() and r[k]>=0 for k in QA),
         'invalid job')
    if r['eye'] or not r['qaRun']:
        need(not any(r[k] for k in QA),'orphan admission fields')
        return
    f = int(r['qaFlags'])
    t = r['qaAtUs']*.001
    need(r['qaRun']==take and r['issued']-EPS<=t<=r['finished']+EPS,'wrong take or clock')
    need(f&OBS and f<2*FX and (not f&OPEN or (f&WAIT and f&DUE)) and
         (not f&BUSY or (f&WAIT and f&DUE and f&ORD and not f&OPEN)) and
         not (f&ORD and f&REQ),'impossible admission flags')
    if f&ORD and not f&RACE:
        need(r['qaCaptured']>=8 and max(r[k] for k in ('qaAdopted','qaConsumed','qaImported'))<=r['qaCaptured'],
             'receipt ahead of captures')


def count(rows,games):
    stats = Counter({k:0 for k in ('firstUses','redraws','nonAdjacent','previouslyAdopted','outsideWindow','windows',
        'fullBackoff','publishedAtEntry','postSeen','postBeforePickup','dueOrdinary','protected',
        'direct','directNextJob','busyProxy','duringUpload','otherBlocked','afterImport','capWouldClose')})
    clock = [g['qaAtUs']*.001 for g in games]
    need(clock==sorted(clock),'post clock reversed')
    grouped = []
    for before,r in zip(rows,rows[1:]):
        need(r['scene']>=before['scene'] and r['submit']>before['submit'],'reversed selection')
        if r['scene']==before['scene']:
            if r['fresh']:
                stats['redraws']+=1
            continue
        need(r['fresh'] and r['adTick']>before['adTick'] and
             all(r[x]<=r[y]+EPS for x,y in zip(SRC,SRC[1:])) and
             0<r['sdBegan'] and r['sdJoined']<=r['adIssued']+EPS<=r['submit']+2*EPS,
             'invalid source stamps')
        grouped.append(r)
    stats['firstUses']=len(grouped)
    for n,(x,y) in enumerate(zip(grouped,grouped[1:])):
        key=x['scene']
        if y['scene']!=key+1:
            stats['nonAdjacent']+=1
            continue
        # At small render sizes the first *visible* pair for a scene can
        # be a redraw of an earlier adoption that was never submitted.
        if any(a['sdJoined']<a['adBegan']-EPS for a in (x,y)):
            stats['previouslyAdopted']+=1
            continue
        if not (rows[0]['submit']<=x['sdJoined']<y['sdUploaded']<=rows[-1]['submit']):
            stats['outsideWindow']+=1
            continue
        stats['windows']+=1
        stats['fullBackoff']+=int(x['ease']==2)
        stats['publishedAtEntry']+=int(y['sdPublished']<x['sdJoined']-EPS)
        flags=set()
        # Match the actual adopted ID. Split before pickup from the
        # upload itself. Missing jobs or a racing sample never give credit.
        first=bisect_right(clock,x['sdJoined']+EPS)
        end=bisect_left(clock,y['sdUploaded']-EPS)
        for k in range(first,end):
            g=games[k]
            f=int(g['qaFlags'])
            if g['qaAdopted']!=key or f&RACE:
                continue
            flags.add('postSeen')
            if not (y['sdPublished']+EPS<clock[k] and g['qaImported']==key):
                continue
            earlier=clock[k]<y['sdPicked']-EPS
            if earlier:
                flags.add('postBeforePickup')
            if not (f&ORD and f&DUE and not f&(SKIP|REQ)):
                continue
            if f&(SHADOW|FX):
                flags.add('protected')
                continue
            if not earlier:
                if clock[k]>y['sdPicked']+EPS:
                    flags.add('duringUpload')
                continue
            flags.add('dueOrdinary')
            if g['qaCaptured']==key+1 and f&OPEN:
                flags.add('direct')
                if n+2<len(grouped) and k+1<len(games):
                    z,other=grouped[n+2],games[k+1]
                    if (z['scene']==key+2 and other['id']==g['id']+1 and
                        other['issued']-EPS<=z['sdBegan']<=z['sdSealed']<=other['finished']+EPS):
                        flags.add('directNextJob')
            elif g['qaCaptured']==key+2 and f&BUSY:
                flags.add('busyProxy')
            else:
                flags.add('otherBlocked')
        # A two-successor ceiling could close a real offer *after*
        # the next scene has been acknowledged and before its adoption.
        stop=bisect_left(clock,y['sdJoined']-EPS)
        for k in range(first,stop):
            g=games[k]
            f=int(g['qaFlags'])
            if g['qaAdopted']!=key or not(f&ORD and f&DUE) or f&(SKIP|REQ|RACE|SHADOW|FX):
                continue
            if not f&WAIT or f&OPEN:
                if g['qaCaptured']>=key+2:
                    flags.add('capWouldClose')
                if g['qaImported']>=key+1:
                    flags.add('afterImport')
        stats.update(flags)
    return dict(stats)

def inspect(pace,ledger,take,size,paced):
    source=list(table(pace,PACE))
    need(source[-1]['s']>=29.9,'not a complete take')
    lo,hi=(8,26) if paced else (4,29)
    rows=[r for r in source if lo<=r['s']<hi]
    need(len(rows)>2 and rows[0]['s']<lo+.1 and rows[-1]['s']>hi-.1,'incomplete window')
    for r in rows:
        need(r['scene']==r['sdScene']>0 and r['projected']==r['geometry']==r['thread']==1 and
             r['w']==r['h']==r['workerWidth']==size and r['requestedHz']==90 and
             r['fixedPixels']==r['srGlance']==r['srFenceClock']==1 and
             all(r[k]==0 for k in ('failed','srDemand','srSingleLead','srSlotBudget','srRig')),
             'unexpected host or workload')
    games=[]
    for g in table(ledger,JOBS,True):
        validate_job(g,take)
        if not g['eye'] and rows[0]['submit']<g['issued'] and g['finished']<=rows[-1]['submit']:
            games.append(g)
    games.sort(key=lambda g:g['id'])
    need(games and all(g['limit']==(30 if paced else 0) for g in games),'pacing mismatch')
    need(all(b['id']==a['id']+1 and a['finished']<=b['issued']+EPS
             for a,b in zip(games,games[1:])),'game job gap')
    posts=[g for g in games if g['qaRun']==take]
    need(posts,'no observed admission points')
    return dict(schema='admission-shadow-1',take=take,size=size,window=[lo,hi],paced=paced,
                diagnosticOnly=True,paceSHA=sha256(pace).hexdigest(),jobsSHA=sha256(ledger).hexdigest(),
                games=len(games),observed=len(posts),
                raced=sum(bool(int(g['qaFlags'])&RACE) for g in posts),counts=count(rows,posts))


def run(folder,take,size):
    def marker(name):
        return (folder/f'{name}-{take:02d}').is_file()
    def blob(prefix,cap):
        path=folder/f'{prefix}-{take:02d}.tsv'
        need(0<path.stat().st_size<=cap*2**20,'trace size')
        return path.read_bytes()
    need((folder/'worker').is_file() and all(marker(x) for x in
         ('admittrace','copytime','fixedpx','actors','fenceclock','glance','ninety')),
         'missing observation marker')
    need(marker('scale100')==(size==3036) and marker('scale60')==(size==1821),'scale mismatch')
    need(not (marker('lightmarks') and marker('stagetime')),'ambiguous stage arm')
    result=inspect(blob('pace',20),blob('copytime',4),take,size,marker('pace30'))
    result['stageMarker']='lightmarks' if marker('lightmarks') else 'stagetime' if marker('stagetime') else 'none'
    return result


def self_test():
    def job(n,at,level,bits,ack):
        return dict(eye=0.,id=float(n),issued=at-2,finished=at+2,limit=0.,
                    qaRun=1.,qaAtUs=at*1000.,qaAdopted=10.,qaCaptured=float(level),
                    qaImported=float(ack),qaConsumed=9.,qaFlags=float(bits))
    def row(i):
        start=100.*(i-10)
        r={k:start+d for k,d in zip(SRC,(-130,-128,-120,-119,-90,-88,-81,0))}
        r.update(scene=i,adTick=i,adBegan=start,adIssued=start+10,submit=start+22,fresh=1,ease=2)
        return r
    rows=[row(i) for i in range(9,13)]
    for r in rows:
        for key in SRC+['adBegan','adIssued','submit']:
            r[key]+=1000
    # The direct successor begins on the following producer job.
    rows[3].update(sdBegan=1018,sdSealed=1019)
    base=OBS|ORD|DUE|WAIT
    direct=job(1,1006,11,base|OPEN,10)
    busy=job(1,1006,12,base|BUSY,10)
    closes=job(2,1018,12,base|OPEN,11)
    first=count(rows,[direct,closes])
    need(first['direct']==first['directNextJob']==first['capWouldClose']==1,'direct case')
    for post in (direct,busy,closes):
        validate_job(post,1)
    for bits,name in ((BUSY,'busyProxy'),(OPEN|RACE,None),(OPEN|FX,'protected'),
                      (OPEN|SHADOW,'protected'),(OPEN|SKIP,None)):
        sample=job(1,1006,12 if bits==BUSY else 11,base|bits,10)
        result=count(rows,[sample])
        need(not result['direct'] and (not name or result[name]==1),'false direct opening')
    old=[dict(r) for r in rows]
    old[1]['adBegan']+=1.
    need(count(old,[direct])['previouslyAdopted']==1,'prior unseen adoption')
    need(count(rows,[job(1,1011,11,base|OPEN,10)])['duringUpload']==1,'during upload')
    for edit in (dict(qaRun=2.),dict(qaAtUs=1.),dict(eye=1.),dict(qaFlags=float(OBS|OPEN)),
                 dict(qaFlags=float(base|OPEN|BUSY)),dict(qaCaptured=9.)):
        try:
            validate_job(dict(direct,**edit),1)
        except ValueError:
            continue
        raise ValueError('accepted a malformed observation')
    print('admission counts and refusals OK')


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('folder',nargs='?',type=Path)
    ap.add_argument('--take',type=int)
    ap.add_argument('--size',type=int,choices=(1821,3036))
    ap.add_argument('--self-test',action='store_true')
    args=ap.parse_args()
    try:
        if args.self_test:
            self_test()
        elif args.folder and args.take and args.size:
            print(json.dumps(run(args.folder,args.take,args.size),indent=2,sort_keys=True))
        else:
            ap.error('specify folder, --take and --size')
    except (OSError,ValueError) as exc:
        ap.error(str(exc))
