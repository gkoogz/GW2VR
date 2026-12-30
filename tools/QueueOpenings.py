"""Score a two-device or mixed three-device probe. Excludes software runs."""
from __future__ import annotations
import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import re
from statistics import fmean

POLICIES = 'UWFSB'
GROUPS = 12
COUNT = 24
SWEEPS = 4
WINDOW = 1000/90 - 3
FIELDS = ('sweep index offset policy waits peak waitMs slipMs issueMs handMs gpuMs finishMs retiredMs '
          'pairMs elapsedMs holesMs reached open gapMs errorMs issued seen shiftW shiftH').split()
FIELDS += ['blocked','released','drain']
FIELDS += [f'{side}{i}' for i in range(GROUPS) for side in ('a','b')]
FIELDS += [f'sent{i}' for i in range(GROUPS)]
MIXED = 'FSB'
EXTRA = 'thirdDraws thirdDue thirdIssued thirdHanded thirdSeen shiftT thirdError tA0 tB0 tA1 tB1'.split()


def need(ok, why):
    if not ok:
        raise ValueError(why)


def decode_third(d):
    need(0<abs(d['shiftT']) and
         max(abs(d['shiftT']-d[k]) for k in ('shiftW','shiftH'))<.30001,'third clock mismatch')
    due,issued,handed,seen=(d[k] for k in ('thirdDue','thirdIssued','thirdHanded','thirdSeen'))
    a,b,c,end=(d[k] for k in ('tA0','tB0','tA1','tB1'))
    need(abs(due-d['offset']+.35)<.00003 and due<=issued<=handed<=seen and seen-issued<=150,
         'invalid third release or completion')
    need(a<b<=c<end and 0<=d['thirdError']<=.3 and
         abs(max(issued-a,end-seen,0.)-d['thirdError'])<.00003,'invalid third timestamps')
    d['thirdSlipMs']=issued-due
    d['thirdIssueMs']=handed-issued
    d['thirdFromDueMs']=end-due
    d['thirdSpanMs']=end-a
    d['thirdFirstMs']=b-due
    d['allJointMs']=max(d['elapsedMs'],d['issued']+d['finishMs'],end)-min(0.,d['a0'],a)
    d['thirdPending']=d['during'] and handed<=d['issued'] and end>=d['issued']+.30
    d['thirdProgress']=d['a0']+.30<=b<=d['b11']-.30


def decode(data,mixed=False):
    lines = data.decode('ascii').splitlines()
    need(len(lines)>=5,'truncated ledger')
    priority = re.fullmatch(r'priorities world 0x00000000 2 urgent 0x00000000 0x00000000 (\d+)', lines[0])
    need(priority and int(priority[1]) in (7,16,2**30+16),'refused, software or incorrect priority')
    calibration = re.fullmatch(r'calibration groups 12 draws 4 loops ([1-9]\d*) pictureDraws 20 worldMs (\d+\.\d+)',lines[1])
    need(calibration and int(calibration[1])<=300 and 6<=float(calibration[2])<=20,
         'calibration missing or outside producer limits')
    cost = float(calibration[2])
    fields=FIELDS
    n=len(POLICIES)*COUNT*SWEEPS
    signals=(n-2*SWEEPS*COUNT)*GROUPS
    if mixed:
        line=re.fullmatch(r'mixed groups 2 draws 4 8 loops ([1-9]\d*) leadMs 0\.350000 '
                          r'priority 0x00000000 0x00000000 0 isolatedMs (\d+\.\d+) (\d+\.\d+)',lines.pop(2))
        need(line and line[1]==calibration[1] and priority[1]=='7',
             'invalid third priority, loops or fixture')
        low,high=float(line[2]),float(line[3])
        need(.5<=low<=4 and 1<=high<=8 and 1.3*low-.000003<=high<=2.8*low+.000003,
             'unmatched third service')
        fields=FIELDS+EXTRA
        n=2*len(MIXED)*COUNT*SWEEPS
        signals=2*(len(MIXED)-1)*COUNT*SWEEPS*GROUPS
    need(len(lines)==n+4 and lines[2].split()==fields and lines[-1]==f'complete {n} {signals}',
         'incomplete or mixed job')
    samples = []
    for step,line in enumerate(lines[3:-1]):
        d = dict(zip(fields,line.split(),strict=True))
        for key in fields:
            if key!='policy':
                d[key] = float(d[key])
                need(math.isfinite(d[key]),'invalid value')
        if mixed:
            s,j=divmod(step,COUNT*6)
            j,k=divmod(j,6)
            i=(j*11+s*7)%COUNT
            policy=MIXED[(i+s//2+(2-k//2 if s%2 else k//2))%3]
            need(d['thirdDraws']==4*(1+(i+s+k)%2),'unexpected third load')
        else:
            block,j = divmod(step,COUNT)
            s,k = divmod(block,len(POLICIES))
            i = (j*11+s*7)%COUNT
            policy=POLICIES[len(POLICIES)-1-k if s%2 else k]
        need(d['sweep']==s and d['index']==i and d['policy']==policy,'unbalanced sample order')
        need(abs(d['offset']-(.45+i/3))<.00004,'wrong release point')
        need(d['drain'] in (0,1) and (d['policy'] not in 'UF' or not d['drain']),'invalid final fence wait')
        need(0 <= d['errorMs'] <= .3 and d['shiftW'] and d['shiftH'] and
             abs(d['shiftW']-d['shiftH'])<.30001,'incompatible clocks')
        # The same worker, world limits and integer fence counters apply in both modes.
        # Only CPU stamps are ordered here. GPU start may precede return from Flush.
        need(d['offset']<=d['issued'] and d['slipMs']>=0 and d['issueMs']>=0 and
             d['issued']+d['issueMs']<=d['seen']+.00003 and
             0<=d['retiredMs']<=150 and d['elapsedMs']<=150,'invalid worker stamps')
        need(d['peak'].is_integer() and d['waits'].is_integer() and
             (d['peak']==0 if d['policy'] in 'UF' else 1 <= d['peak'] <= (2 if d['policy']=='B' else GROUPS)) and
             0 <= d['waits'] <= (GROUPS-2 if d['policy']=='B' else 0),'placement outside budget')
        sent=[d[f'sent{m}'] for m in range(GROUPS)]
        need(sent==sorted(sent) and sent[0]>=0,'reversed submit stamps')
        need((d['peak']==2 and sent[1]<=d['blocked']<=d['released']<=sent[-1] and
              0<=d['waitMs']<=sent[-1]-d['blocked']+.00003 and
              d['released']-d['blocked']<=d['waitMs']+.00003) if d['waits'] else
             d['blocked']==d['released']==d['waitMs']==0,'invalid blocking stamps')
        if d['policy']=='B':
            # Group k+2 cannot be submitted until group k has retired. The first
            # wait releases no earlier than b0. Allow clock tolerance and rounding.
            need(all(d[f'b{k}']<=sent[k+2]+.30003 for k in range(GROUPS-2)) and
                 (not d['waits'] or d['b0']<=d['released']+.30003),'premature fence progress')
        times = [d[f'{ab}{m}'] for m in range(GROUPS) for ab in ('a','b')]
        need(times==sorted(times) and times[-1]-times[0]>0 and d['gpuMs']>0,'clock reversed')
        gaps = sum(b-a for a,b in zip(times[1:-1:2],times[2::2]))
        need(abs(gaps-d['holesMs'])<.0002 and abs(times[-1]-d['elapsedMs'])<.00003 and
             abs((times[-1]-times[0])-d['pairMs'])<.00003,'world stamps disagree')
        need(abs(d['seen']-d['issued']-d['retiredMs'])<.00003 and
             abs(d['issued']-d['offset']-d['slipMs'])<.00003 and
             abs(d['gpuMs']+d['handMs']+d['issueMs']-d['finishMs'])<.00003,'picture stamps disagree')
        need(0 <= d['open'] <= GROUPS and 0<=d['reached']<=GROUPS,'bad placement')
        handed=d['issued']+d['issueMs']
        began=handed+d['handMs']
        tol=.00005
        for label,stamp in (('open',began),('reached',handed)):
            need(d[label].is_integer() and sum(x<stamp-tol for x in times[1::2])<=d[label]<=
                 sum(x<=stamp+tol for x in times[1::2]),'impossible group position')
        error=max(-times[0],d['issued']-began,began+d['gpuMs']-d['seen'],0.)
        need(abs(min(abs(x-began) for x in times[1::2])-d['gapMs'])<tol and
             abs(error-d['errorMs'])<tol,'incorrect gap or error')
        d['during'] = times[0] <= d['issued'] <= times[-1]
        d['boundBefore'] = d['waits']>0 and d['blocked']<d['issued']
        d['early'] = d['during'] and d['issued']+d['finishMs'] < times[-1]
        d['pending'] = sum(t<d['issued'] for t in sent)
        d['serviceMs']=(d['pairMs']-gaps)/GROUPS
        d['jointMs'] = max(d['elapsedMs'],d['issued']+d['finishMs'])-min(0.,times[0])
        d['fromDueMs'] = d['finishMs']+d['slipMs']
        d['late'] = d['fromDueMs']>WINDOW
        if mixed:
            decode_third(d)
        samples.append(d)
    result=int(priority[1]),int(calibration[1]),cost,samples
    return (*result,low,high) if mixed else result

def q(xs,percent=95):
    xs=sorted(xs)
    return xs[max(0,math.ceil(percent*len(xs)/100)-1)]


def describe(rows):
    pick = lambda k:[r[k] for r in rows]
    marks = {k:dict(avg=fmean(pick(k)),p50=q(pick(k),50),p95=q(pick(k)),max=max(pick(k)))
             for k in ('slipMs','issueMs','handMs','finishMs','fromDueMs','gpuMs','retiredMs','pairMs',
                       'elapsedMs','jointMs','gapMs','waitMs','holesMs','errorMs','serviceMs')}
    return dict(count=len(rows),late=sum(pick('late')),issuedDuring=sum(pick('during')),
                early=sum(pick('early')),boundBefore=sum(pick('boundBefore')),drained=sum(pick('drain')),
                submittedAtIssue=sorted(Counter(pick('pending')).items()),
                waits=sum(pick('waits')),peak=max(pick('peak')),openings=sorted(Counter(pick('open')).items()),
                stamps=marks)


def score(samples,policies):
    by = {p:[x for x in samples if x['policy']==p] for p in policies}
    detail = {p:describe(rows) for p,rows in by.items()}
    def average(pair,phase,metric):
        return fmean(d[metric] for p in pair for d in by[p] if d['sweep']==phase)
    def compare(before,after):
        def deltas(which):
            return [average(before,s,which)-average(after,s,which) for s in range(SWEEPS)]
        def test_gain(field):
            def spans(p):
                return [q(x[field] for x in by[p] if x['sweep']==s) for s in range(SWEEPS)]
            base,test=spans(before),spans(after)
            return [x-y for x,y in zip(base,test)],max(.3,*(max(a)-min(a) for a in (base,test)))
        hand,hand_spread=test_gain('handMs')
        improvement,spread=test_gain('fromDueMs')
        delivery=deltas('jointMs')
        signal=min(improvement)>0 and fmean(improvement)>spread and min(hand)>0 and fmean(hand)>hand_spread
        cost=max(0.,-fmean(delivery))
        enough=min(detail[z]['issuedDuring'] for z in (before,after)) >= 80
        clean=max(detail[z]['stamps']['slipMs']['p95'] for z in (before,after))<=.35
        engaged=after!='B' or sum(d['boundBefore'] for d in by[after])>=72
        wins=sum(x['during'] and y['early'] and x['fromDueMs']-y['fromDueMs']>.3
                 for x,y in zip(by[before],by[after],strict=True))
        signal=signal and wins>=48
        veto=detail[after]['late']>detail[before]['late'] or cost>min(.50,max(0.,fmean(improvement))*.25)
        return dict(p95HandGainMs=hand,handFloorMs=hand_spread,p95DueGainMs=improvement,
                    repeatFloorMs=spread,jointGainMs=delivery,
                    signal=signal,matchedEarlyWins=wins,covered=enough,lowSlip=clean,engaged=engaged,adverse=veto,
                    decision=('unexposed' if not (engaged and enough and clean) else
                              'hold' if veto or not signal else 'screen for mixed load'))
    return detail,compare


def analyze(data):
    priority,loops,ms,samples=decode(data)
    detail,compare=score(samples,POLICIES)
    return dict(schema='openings-1',sha256=hashlib.sha256(data).hexdigest(),priority=priority,
        loops=loops,calibrationMs=ms,deadlineMs=WINDOW,details=detail,
        signal=compare('U','W'),split=compare('W','S'),depth=compare('S','B'),
        flush=compare('U','F'),addSignal=compare('F','S'))


def mixed_load(rows):
    detail,compare=score(rows,MIXED)
    for p in MIXED:
        jobs=[d for d in rows if d['policy']==p]
        need(len(jobs)==COUNT*SWEEPS,'incomplete load')
        detail[p].update(thirdPending=sum(d['thirdPending'] for d in jobs),
                         thirdProgress=sum(d['thirdProgress'] for d in jobs))
        for k in ('thirdSlipMs','thirdIssueMs','thirdFirstMs','thirdSpanMs','thirdFromDueMs',
                  'thirdError','allJointMs'):
            values=[d[k] for d in jobs]
            detail[p]['stamps'][k]=dict(avg=fmean(values),p50=q(values,50),p95=q(values),max=max(values))
    def check(base,trial):
        result=compare(base,trial)
        a,b=detail[base],detail[trial]
        def loss(field,key='avg'):
            return b['stamps'][field][key]-a['stamps'][field][key]
        limit=min(.50,.25*max(0.,fmean(result['p95DueGainMs'])))
        total=loss('allJointMs')
        third=loss('thirdFromDueMs')
        tail=loss('thirdFromDueMs','p95')
        penalty=max(total,third)>limit or tail>.30
        slip=max(d['stamps']['thirdSlipMs']['p95'] for d in (a,b))<=.35
        queued=min(d['thirdPending'] for d in (a,b))>=80
        progress=b['thirdProgress']>=48
        observed=result['decision']!='unexposed' and slip and queued and progress
        good=observed and result['signal'] and not result['adverse'] and not penalty
        result.update(maxMeanLossMs=limit,allJointLossMs=total,thirdDueLossMs=third,
                      thirdDueTailLossMs=tail,thirdOrTotalAdverse=penalty,thirdLowSlip=slip,
                      thirdQueued=queued,thirdProgressObserved=progress,
                      decision='unexposed' if not observed else 'pass' if good else 'hold')
        return result
    return dict(details=detail,addSignal=check('F','S'),bounded=check('F','B'),depth=check('S','B'))


def analyze_mixed(data):
    priority,loops,ms,samples,low,high=decode(data,mixed=True)
    loads={f'2x{count}':mixed_load([d for d in samples if d['thirdDraws']==count]) for count in (4,8)}
    def both(key):
        decisions=[d[key]['decision'] for d in loads.values()]
        if 'hold' in decisions:
            return 'hold'
        return 'unexposed' if 'unexposed' in decisions else 'screen for shaped load'
    decision={k:both(k) for k in ('addSignal','bounded')}
    depth=decision['bounded']=='screen for shaped load' and both('depth')=='screen for shaped load'
    return dict(schema='openings-mixed-1',sha256=hashlib.sha256(data).hexdigest(),
                priority=priority,thirdPriority=0,thirdLeadMs=.35,loops=loops,
                calibrationMs=ms,thirdIsolatedMs={'2x4':low,'2x8':high},deadlineMs=WINDOW,
                loads=loads,decision=decision,depthReplicated=depth)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('path',type=Path)
    parser.add_argument('--mixed',action='store_true',help='require a complete relative F/S/B third-device run')
    args=parser.parse_args()
    p=args.path
    need(p.is_file() and 0<p.stat().st_size<2**20,'wrong input')
    scorer=analyze_mixed if args.mixed else analyze
    print(json.dumps(scorer(p.read_bytes()),indent=2,allow_nan=False))
