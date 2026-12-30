"""Recompute/redact the eight measured day-zero timing sessions. Reads local files only.

No simulator, display, install, environment change or game launch. Never publish a raw receipt.
"""
from __future__ import annotations
import argparse
import hashlib
import json
import re
import sys
from pathlib import Path
from corpus import PINS, ROOT, HERE, jstr, texts, sha
from economy import reserve, regular

LABELS = {
    88:'Older player, ordinary clock, full then 60%',
    89:'Current player, ordinary clock, full then 60%',
    90:'Current player, one-slot stress clock',
    91:'Older player, one-slot stress clock',
    92:'Diagnostic desktop pacing, strict clock',
    93:'On-demand scene request, strict clock',
    94:'Revised on-demand request, strict clock',
    95:'Measured service charge, strict clock'
}
NUMBERS = ('displayHz gameHz pairsHz scenesHz redrawHz sceneAge50 predictedFirst50 first50 first90 first95 '
           'interval99 hold99 missed missedPct pressurePct slowPct readyQueue50 builtQueue50 posePct split '
           'actors skips pan95 outsidePct insidePct draws focusVerified unfocused traceUs95 calibrated '
           'displayIssue50 gpuLatePct gpuSlack05 gpuWait50 gpuWait95 desktopLimit').split()


def digest(path):
    m = hashlib.sha256()
    with path.open('rb') as f:
        for chunk in iter(lambda:f.read(262144),b''):
            m.update(chunk)
    return m.hexdigest()


def require(cond,msg):
    if not cond:raise ValueError(msg)


def obj(p):
    return json.loads(p.read_text('utf-8-sig'))


def finite(item):
    if isinstance(item,dict):
        return {k:finite(v) for k,v in item.items()}
    if isinstance(item,float):
        return round(item,6)
    if item is None or type(item) in (int,bool):
        return item
    raise ValueError('Only numeric observations can enter the receipt')


def one(lab,i):
    sys.path.insert(0,str(ROOT/'tools'))
    from BenchPlayerScore import score
    p = regular(lab/f'delta{i}')
    a = obj(p/'Run.json')
    plan = a['trial']
    restoration = obj(p/'restored.json')
    require(a==obj(p/'closed.json') and a['id']==p.name, 'Open or mismatched trial')
    require(restoration['player']==a['installedSha256'] and restoration['graphicsUnchanged'],'Restore mismatch')
    require(plan['requestedMap']==a['requestedMap']==1043 and plan['glance'] and not plan['orbit'],'Unexpected scenario')
    require(all(t['rig']=='frame' and t['hz']==90 and t['scale'] in (100,60) for t in plan['takes']),'Unexpected view')
    receipts = {f:digest(p/f) for f in ['Run.json','closed.json','restored.json','ThisSession.log']}
    key = f'D{i:03}'
    record = dict(id=key,title=LABELS[i],recordType='measurement',observer='GW2 with simulated OpenXR',
        recorded=a['startedUTC'],map=1043,requestedHz=90,mode='Fixed',source='2560x1440',
        motion='glance',windowSec=[4,29],strict=plan['strict'],variant=plan['variant'],playerProbe=bool(a.get('playerProbe')),
        revision=a['revision'],inputs=a['worktreeHash'],simulator=a['simSha256'],build=a['buildConfigSha256'],
        configGroup=sha(jstr(a['environment']).encode()),planDigest=sha(jstr(plan).encode()),
        restored=True,desktopUnchanged=restoration.get('desktopUnchanged'),
        receipts=receipts,observations=[])
    if i<=91:
        require(record['revision']==PINS['A' if i in (88,91) else 'P']['revision'],'Player revision changed')
        measured=score(p)['results']
        record['method']='B BenchPlayerScore.score · recomputed'
    else:
        s = obj(p/'score.json')
        receipts['score.json']=digest(p/'score.json')
        r,=s['runs']
        comparison, = s['comparison']
        require(r['map']==1043 and r['window']==[4,29] and r['binary']==a['simSha256'] and r['revision']==a['revision'],
                'Stored score differs from receipt')
        measured = r['takes']
        record['method']='Preserved matched comparison · pace and copytime hashes independently checked'
        record['decision']={k:comparison[k] for k in ('decision','flags','notes','matchedSeconds','gainHz',
                                     'ageChangeMs','submitChangeHz','lostChange','pairs','spreadHz')}
    require(len(measured)==len(plan['takes']),'Take count differs')
    for j,(take,m) in enumerate(zip(plan['takes'],measured),1):
        item=dict(take=j,arm=take['arm'],pair=take['pair'],eye=take['extent'],scale=take['scale'],
                  pace=digest(p/f'pace-{j:02}.tsv'))
        if i<=91:
            require(m['source']==record['source'],'Unexpected source')
            item['metrics']=finite({k:v for k,v in m.items() if k not in ('view','source','phases')})
            item['phases']=finite(m['phases'])
        else:
            x=m['timing']
            item['jobs']=digest(p/f'copytime-{j:02}.tsv')
            require(m['file']==f'pace-{j:02}.tsv' and m['arm']==take['arm'] and m['pair']==take['pair'] and
                    m['eyeSize']==take['extent'] and m['sourceAtStart']==record['source'] and
                    item['pace']==m['sha256'] and item['jobs']==x['jobsSha256'],'Take hash or condition mismatch')
            item['metrics']=finite({k:x[k] for k in NUMBERS if k in x and not isinstance(x[k],(list,dict))})
            item['phases']=finite(x['motion'])
            item['pose']=finite(x.get('poseClock',{}))
        record['observations'].append(item)
    require(not re.search(r'(?i)([a-z]:[\\/]|users[\\/]|@|\.ini\b|https?://)',jstr(record)),'Review redaction')
    return record


def generate(lab):
    for name in ('BenchPlayerScore','BenchPlan','MotionTiming','SessionEvidence'):
        p='tools/'+name+'.py'
        require((ROOT/p).read_bytes().replace(b'\r\n',b'\n')==texts('B')[p].replace(b'\r\n',b'\n'),
                f'Scoring module has drifted: {p}. Use the original scorer for this edition.')
    return ''.join(jstr(one(lab,i))+'\n' for i in LABELS)


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('lab',type=Path)
    ap.add_argument('--init',action='store_true',help='First ingest only. Will not overwrite prior evidence.')
    args=ap.parse_args()
    data=generate(regular(args.lab))
    name='events/baseline-timing.jsonl'
    if args.init:
        with reserve(source=len(data.encode())) as writer:
            if (HERE/name).exists():raise ValueError('Existing baseline. Use the default check.')
            writer.write('source',name,data)
    require(data==(HERE/name).read_text('utf-8'),'Recomputed evidence differs')
    print('Rechecked eight sessions',sha(data.encode()),len(data.encode()),'bytes')
