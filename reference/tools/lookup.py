"""Fast, read-only GW2VR reference lookup. Local Git checkout or a sealed portable index."""
from __future__ import annotations
import argparse
from collections import Counter
from itertools import chain
import json
import math
from pathlib import Path
import re
import sys


def local():
    here=Path(__file__).resolve().parent
    archive=here/'reference.json'
    if archive.is_file():return json.loads(archive.read_text('utf-8'))
    from topology import build
    from corpus import load
    return build(load())


def terms(s):
    words=re.findall(r'[\w]+(?:[.-]\d+)?',s.casefold())
    skip=set('what who where which is was why when and in or for are have can the a an of do did use with by it my its'.split())
    return set(words)-skip or set(words)


def item(doc,k):
    for name in ('pages','interfaces','diagrams','questions','events','web','volumes'):
        if k in doc[name]:return name,doc[name][k]
    if '@' in k:
        t,_,n=k.partition('@')
        if t in doc['diagrams']:
            for s in doc['diagrams'][t]['steps']:
                if str(s['sequence'])==n:return 'step',s
    if '/' in k:
        t,part=k.split('/',1)
        if t in doc['pages']:
            p=doc['pages'][t]
            for c in p['claims']:
                if c['key']==part:
                    return 'claim',dict(c,proof=[p['anchors'][key] for key in c['keys']])
    if '*' in k:
        t,letter=k.split('*',1)
        if t in doc['pages'] and letter in doc['pages'][t]['anchors']:
            return 'proof',doc['pages'][t]['anchors'][letter]
    return '',{}


def documents(doc):
    for k,p in doc['pages'].items():
        header=p['title']+' '+' '.join(p['tags'])
        sources=' '.join(x.get('path','')+' '+' '.join(x.get('symbols',[])) for x in p['anchors'].values())
        body=' '.join(c['text'] for c in p['claims'])+' '+sources
        yield k,p['title'],header,body,1
    for k,r in doc['questions'].items():
        yield k,r['question'],r['terms']+' '+r['question'],' '.join([r['answer'],r['avoid'],r['gap']]),1.4
    for k,r in doc['interfaces'].items():
        yield k,r['name'],r['name'],' '.join([r['transfer'],r['probe'],r['clock'],r['owner']]),1.15
    for k,d in doc['diagrams'].items():
        yield k,d['title'],d['title'],d['reading']+' '.join(a['label'] for a in d['steps']),1.1
    for k,w in doc['web'].items():
        yield k,w['title'],w['title'],w['excerpt'],.85
    for k,v in doc['events'].items():
        yield k,v['title'],v['title'],v.get('variant',''),.95


def search(doc,s,n):
    query=terms(s)
    if not query:return []
    corpus=[]
    df=Counter()
    for k,title,a,b,gain in documents(doc):
        header,body=terms(a),terms(b)
        phrase=s.casefold() in a.casefold()
        hits=(body|header)&query
        if not hits:continue
        df.update(hits)
        corpus.append((k,title,hits,header&query,phrase,gain))
    out=[]
    N=max(1,len(doc['pages']))
    for k,title,hits,tags,phrase,weight in corpus:
        score=sum((1+math.log1p(N/df[h]))*(2.2 if h in tags else 1) for h in hits)
        score=(score+4*phrase)*weight*(len(hits)/len(query))
        out.append(dict(id=k,title=title,score=round(score,4),matched=sorted(hits)))
    return sorted(out,key=lambda x:(-x['score'],x['id']))[:n]


def affected(doc,path):
    file,_,row=path.replace('\\','/').partition(':')
    names=sorted({ref['path'] for p in doc['pages'].values() for ref in p['anchors'].values()
                if ref.get('path','').casefold().endswith(file.casefold())})
    for p in doc['pages'].values():
        for key,ref in p['anchors'].items():
            if ref.get('path') not in names:continue
            if row and not any(x['first']<=int(row)<=x['last'] for x in ref['spans']):continue
            yield dict(id=p['id']+'*'+key,title=p['title'],pin=ref['pin'],file=ref['path'],lines=ref['lines'],
                    claims=[c['id'] for c in p['claims'] if key in c['keys']],questions=p['questions'])


def proof(doc,r):
    s='[*'+r['key']+'] '+r['pin']+' '
    if 'path' in r:
        return s+r['path']+':'+r['lines']+' '+' '.join(r.get('symbols',[])[:4])
    if r['pin']=='W':
        v=doc['web'][r['id']]
        return s+r['id']+' · '+v['publisher']+' · '+v['title']+' · “'+v['excerpt']+'” '+v['url']
    return s+r['id']+' · '+r['title']


def show(doc,kind,v):
    if kind in ('pages','claim'):
        p=v if kind=='pages' else doc['pages'][v['topic']]
        print(p['id'],p['title'],'·',p['side'],'·',p['scope'])
        print(' | '.join(x for x in (' '.join(p[k]) for k in ('questions','interfaces','diagrams','links')) if x))
        section=''
        for c in p['claims'] if kind=='pages' else [v]:
            if c['section']!=section:
                section=c['section']
                print('\n##',section)
            print(c['id'],c['kind'],c['text'],' '.join('[*'+a+']' for a in c['keys']))
        print()
        for r in p['anchors'].values() if kind=='pages' else v['proof']:
            print(proof(doc,r))
    elif kind=='proof':
        print(proof(doc,v))
        for s in v.get('spans',[]):
            print(s['url'],'sha256',s['hash'])
            if 'sample' in s:print('line',s['at'],s['sample'])
    elif kind in ('diagrams','step'):
        diagram=doc['diagrams'][v['diagram']] if kind=='step' else v
        print(diagram['id'],diagram['title'])
        print(diagram['reading'])
        for s in ([v] if kind=='step' else v['steps']):
            print(diagram['id']+'@'+str(s['sequence']),s['origin'],'->',s['target'],'·',s['label'],'·',
                  s['condition'],' '.join(s['proof']),' '.join(s['interface']))
    elif kind=='volumes':
        for k,p in doc['pages'].items():
            if p['volume']==v['id']:print(k,p['title'])
    elif kind in ('interfaces','questions','web'):
        for k,d in v.items():print(f'{k:>10}', ' '.join(d) if isinstance(d,list) else d)
    else:print(json.dumps(v,ensure_ascii=False,indent=2))


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('address',nargs='*',help='Exact ID, topic/claim, topic*letter, volume or free terms')
    ap.add_argument('--impact',help='source file name or path, optional :line')
    ap.add_argument('--json',action='store_true')
    ap.add_argument('--limit',type=int,default=10,choices=range(1,501),metavar='1..500')
    ap.add_argument('--questions',action='store_true')
    ap.add_argument('--draft',action='store_true',help='Checkout only. Permit draft dependencies during editing.')
    a=ap.parse_args()
    if a.draft:
        from topology import build
        from corpus import load
        doc=build(load(True),True)
    else:
        doc=local()
    key=' '.join(a.address).strip()
    kind,v=item(doc,key)
    if not kind:
        parts=re.match(r'^([a-zA-Z]+(?:-\d+)?)(.*)$',key)
        if parts:kind,v=item(doc,parts[1].upper()+parts[2])
    if a.impact:
        found=list(affected(doc,a.impact))[:a.limit]
    elif a.questions:
        filtered={x['id'] for x in search(doc,key,500)} if key else set(doc['questions'])
        found=[dict(id=k,title=q['question'],state=q['state'],priority=q['priority'])
               for k,q in sorted(doc['questions'].items(),key=lambda t:(t[1]['priority'],t[0])) if k in filtered][:a.limit]
    elif kind:
        if a.json:print(json.dumps(v,ensure_ascii=False,allow_nan=False))
        else:show(doc,kind,v)
        return
    elif not key:
        found=[dict(id=k,title=d['section']) for k,d in doc['volumes'].items()]
    else:found=search(doc,key,a.limit)
    if a.json:print(json.dumps(found,ensure_ascii=False))
    else:
        for r in found:
            print(r['id'],r.get('state',''),r['title'],r.get('lines',''))
        if not found:print('No match here. Check aliases and the prior registry before proposing a new trial.')
    if not found:sys.exit(1)

if __name__=='__main__':
    if hasattr(sys.stdout,'reconfigure'):sys.stdout.reconfigure(encoding='utf-8')
    main()
