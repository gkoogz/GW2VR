"""Deterministic joins for both sides, outer factors, questions and typed diagrams."""
from __future__ import annotations
from collections import defaultdict,Counter
from itertools import chain
import re
from corpus import HERE, DATA, load, rows, keyed, stats, jstr
from atlas import INTERFACE, ENVELOPE, layer, side

LANES = dict(game='Game',tap='Capture',driver='Driver',gpu='GPU',display='Desktop',transfer='Transfer',
    world='World',head='Display',runtime='Runtime',headset='Headset',control='Controls',installer='Setup',
    storage='Storage',windows='Windows',host='Host',ui='UI',shader='Shader',player='Player',service='Service',
    input='Input',worker='Worker',label='Labels',history='History',light='Lighting',pose='Pose',source='Source',
    guard='Gate',ledger='Ledger',trial='Trial',tools='Tools',author='Editor')
EDGES = {'issue','schedule','observe','copy','request','proof','publish','wake','external','acquire','release',
         'retire','stop','invalidate','branch','check','join','sample','update','cancel','fallback','respond'}
STATUS = {'bounded','disputed','rejected','open','superseded','unobservable','supported','inconclusive'}
TIERS = ('archive','model','fixture','replay','simulator','headset')
def require(cond,msg):
    if not cond:raise ValueError(msg)

def split(row,fields):
    for name in fields.split():
        values=row[name].split()
        require(values and len(values)==len(set(values)),f'{row.get("id",row.get("diagram"))} invalid {name}')
        row[name]=values
    return row

def read_parts(folder,glob):
    for f in sorted(folder.glob(glob)):
        yield from rows(f)

def build(doc,partial=False):
    pages=doc['pages']
    facts={c['id']:c for p in pages.values() for c in p['claims']}
    questions=keyed(read_parts(DATA,'questions*.psv'))
    ports=keyed(rows(DATA/'interfaces.psv'))
    diagrams=keyed(rows(DATA/'diagrams.psv'))
    unresolved=[]
    for ident,p in pages.items():
        p.update(side=side(p['volume']),layer=layer(p['volume']),incoming=[],questions=[],interfaces=[],diagrams=[])
        for c in p['claims']:c.update(topic=ident)
    def visit(key,topic,field,record):
        arr=pages.get(topic)
        if arr is None:
            unresolved.append((key,topic))
            if not partial:raise ValueError(f'{key} refers to missing {topic}')
        elif record not in arr[field]:arr[field].append(record)
    for k,p in pages.items():
        for dest in p['links']:visit(k,dest,'incoming',k)
    for k,q in questions.items():
        require(re.fullmatch(r'Q-\d{3,}',k) and all(q.values()),f'{k} invalid question record')
        require(q['state'] in STATUS and q['priority'] in '0123' and len(q['priority'])==1,k)
        require(q['minimum'] in TIERS,k)
        split(q,'topics evidence')
        for topic in q['topics']:visit(k,topic,'questions',k)
        for ev in q['evidence']:
            require(ev in doc['events'] or ev in facts or ev in doc['web'],f'{k} bad evidence {ev}')
    for k,i in ports.items():
        require(re.fullmatch(r'IF-\d{3,}',k) and all(i.values()) and i['direction'] in ('in','out','both'),f'{k} interface')
        split(i,'outside inside factors')
        for field in ('outside','inside','factors'):
            for topic in i[field]:
                v=topic.split('-')[0]
                require((v in INTERFACE if field=='outside' else v in ENVELOPE if field=='factors' else
                         v not in INTERFACE|ENVELOPE),f'{k} {topic} wrong side')
                visit(k,topic,'interfaces',k)
        i['diagrams']=[]
    for k,d in diagrams.items():
        split(d,'lanes')
        require(set(d['lanes']) <= set(LANES) and len(d['lanes'])<=10,f'{k} lanes')
        d['steps']=[]
    for row in read_parts(HERE/'schematics','*.psv'):
        key=row['diagram']
        d=diagrams[key]
        n=int(row['sequence'])
        require(n==len(d['steps'])+1 and row['origin'] in d['lanes'] and row['target'] in d['lanes'],
                f'{key}/{n} check sequence and endpoints')
        require(row['edge'] in EDGES and all(row.values()),f'{key}/{n} invalid edge')
        split(row,'proof interface')
        for claim in row['proof']:
            require(claim in facts,f'{key}/{n} missing claim {claim}')
            visit(key,facts[claim]['topic'],'diagrams',key)
        for port in row['interface']:
            if key not in ports[port]['diagrams']:ports[port]['diagrams'].append(key)
        d['steps'].append(row)
    for d in diagrams.values():
        require(3<=len(d['steps'])<=16,d['id']+' size')
        require(set(d['lanes'])=={s[e] for s in d['steps'] for e in ('origin','target')},d['id']+' unused lane')
    if not partial:
        for k,p in pages.items():
            if p['volume'] in INTERFACE|ENVELOPE:
                require(p['interfaces'],f'{k} needs a matching interface')
    doc.update(interfaces=ports,questions=questions,diagrams=diagrams,lanes=LANES,unresolved=unresolved)
    return doc


def report(doc):
    s=stats(doc)
    return dict(**s, interfaces=len(doc['interfaces']),questions=len(doc['questions']),
         diagrams=len(doc['diagrams']),steps=sum(len(d['steps']) for d in doc['diagrams'].values()),
         missing=sorted({k[1] for k in doc['unresolved']}))

if __name__=='__main__':
    import sys
    partial='--draft' in sys.argv
    print(jstr(report(build(load(draft=partial),partial))))
