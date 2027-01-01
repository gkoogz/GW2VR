"""Build a revision-resolved, agent-readable graph from the authored pages. No network."""
from __future__ import annotations
from collections import Counter, defaultdict
from dataclasses import dataclass
from functools import lru_cache
from pathlib import Path, PurePosixPath
from hashlib import sha256
import csv, json, re, subprocess

HERE = Path(__file__).resolve().parents[1]
ROOT = HERE.parent
DATA = HERE / 'data'
BASE = json.loads((DATA/'edition.json').read_text('utf-8'))
PINS = BASE['sources']
IDENT = json.loads((DATA/'identity.json').read_text('utf-8'))
KINDS = {
    'CODE':'Pinned implementation. Branch conditions and build flags apply.',
    'SPEC':'External contract or public interface. Check version and runtime support.',
    'RECORD':'What an artifact documents. Scope may predate the installed version.',
    'MEASURE':'Scoped result. Keep the rig, denominator, units and evidence.',
    'REPORT':'Reported experience or field observation. Causality is unresolved.',
    'INFER':'Inference. Read dependencies and failure cases.',
    'MATH':'Derived quantity or worked example with stated assumptions.',
    'LIMIT':'Coverage or applicability boundary.',
    'CHECK':'A discriminating test or review instruction. No pass implied.',
    'OPEN':'Unresolved question or missing observation.',
    'PROPOSE':'Candidate design. No shipped behavior implied.'
}
SCOPES = 'base player rig history mixed design operation'.split()
TOPIC = r'[A-Z][A-Z0-9]*-\d{2,3}'
KEY = r'[a-z][a-z0-9-]*'
def sha(b): return sha256(b).hexdigest()
def jstr(obj): return json.dumps(obj, ensure_ascii=False,sort_keys=True,separators=(',',':'),allow_nan=False)
def jsonfile(file):return json.loads(Path(file).read_text('utf-8-sig'))
def save(file, payload):
    p=Path(file)
    p.parent.mkdir(exist_ok=True,parents=True)
    if isinstance(payload,bytes): p.write_bytes(payload)
    else:p.write_text(payload,'utf-8',newline='\n')
def git(*args,input=None):
    return subprocess.run(['git','-C',str(ROOT),*args],check=True,input=input,stdout=subprocess.PIPE).stdout
def lines(file):
    return Path(file).read_text(encoding='utf-8-sig').splitlines()
def rows(file):
    with Path(file).open(encoding='utf-8-sig',newline='') as f:
        for i,row in enumerate(csv.DictReader(f,delimiter='|',quoting=csv.QUOTE_NONE),2):
            if None in row or None in row.values():raise ValueError(f'{file}:{i} invalid columns')
            yield {k:v.strip() for k,v in row.items()}
def keyed(seq):
    table={}
    for x in seq:
        if not x.get('id') or x['id'] in table:raise ValueError(f'Duplicate/empty ID {x.get("id")}')
        table[x['id']]=x
    return table
VOLUMES=keyed(rows(DATA/'volumes.psv'))

@lru_cache(None)
def tree(pin):
    rev=PINS.get(pin,{}).get('revision',pin)
    if not re.fullmatch('[0-9a-f]{40}',rev):raise ValueError(f'Use full revision or known pin {rev}')
    r={}
    for part in git('ls-tree','-r','-z',rev).split(b'\0'):
        if not part:continue
        meta,path=part.split(b'\t',1)
        mode,kind,obj=meta.decode().split()
        if kind=='blob' and mode in ('100644','100755'):r[path.decode('utf8')]=obj
    return r

@lru_cache(None)
def texts(pin):
    # Read only first-party text, contracts and vendored headers. No binaries or working tree.
    wanted={k:v for k,v in tree(pin).items() if PurePosixPath(k).suffix.lower() in {
        '.cpp','.h','.hpp','.inl','.hlsli','.hlsl','.in','.c','.cs','.ps1','.psm1','.manifest',
        '.py','.txt','.md','.csv','.cmake','.cmd','.yml','.yaml','.json','.toml','.mjs','.ts',
        '.js','.cjs','.def','.config','.xml','.svg','.html','.rc','.bat','.sh','.jsonc','.csproj','.tsx','.sql',
        '.asm','.cxx','.hh','.inc','.iss','.hxx','.cmd','.psd1','.ps1','.cfg'
    } and not k.startswith('reference/')}
    keys=list(dict.fromkeys(wanted.values()))
    raw=git('cat-file','--batch',input=('\n'.join(keys)+'\n').encode())
    off=0
    for obj in keys:
        split=raw.index(b'\n',off)
        key,kind,n=raw[off:split].split()
        assert key.decode()==obj and kind==b'blob'
        off=split+1
        b=raw[off:off+int(n)]
        off+=int(n)+1
        if b'\0' not in b:
            blob_cache.setdefault(obj,b)
    return {p:blob_cache[v] for p,v in wanted.items() if v in blob_cache}
blob_cache={}
def source(pin,path):
    return texts(pin)[path].decode('utf-8-sig','replace').splitlines()
def link(pin,path,ranges):
    from urllib.parse import quote
    return BASE['repository']+'/blob/'+PINS[pin]['revision']+'/'+quote(path)+'#L'+ranges.replace('-','-L')

def split_ranges(s,maximum):
    spans=[]
    for el in s.split(','):
        if not re.fullmatch(r'[1-9]\d*(?:-[1-9]\d*)?',el):raise ValueError(f'invalid interval {el}')
        v=list(map(int,el.split('-')))
        a,b=v[0],v[-1]
        if not (0<a<=b<=maximum and b-a<180):raise ValueError(f'interval {el} beyond 180 lines or end of file ({maximum})')
        if any(a<=y and x<=b for x,y in spans):raise ValueError('overlapping intervals')
        spans.append((a,b))
    if not 1<=len(spans)<=4:raise ValueError('use one to four ranges per key')
    return spans

def resolve(q,web,events):
    k,pin,*rest=q.split()
    if not re.fullmatch('@[a-z]',k):raise ValueError('expected a single lowercase anchor letter')
    ref={'key':k[1:],'pin':pin}
    if pin in ('E','W'):
        value,=rest
        item=(web if pin=='W' else events)[value]
        return dict(ref,id=value,hash=sha(jstr(item).encode()),title=item.get('title',value),
                    url=item.get('url',''))
    path,where=rest
    seq=source(pin,path)
    spans=split_ranges(where,len(seq))
    anchors=[]
    for a,b in spans:
        tag=str(a)+(f'-{b}' if b!=a else '')
        portion='\n'.join(seq[a-1:b])
        if not portion.strip():raise ValueError(f'blank range {where}')
        anchors.append(dict(first=a,last=b,hash=sha(portion.encode()),url=link(pin,path,tag)))
    return dict(ref,path=path,revision=PINS[pin]['revision'],blob=tree(pin)[path],
                lines=where,spans=anchors)

def topics(file,web,events):
    section=''
    page=None
    for i,row in enumerate(lines(file),1):
        row=row.strip()
        if not row or row.startswith('<!--') and row.endswith('-->'):continue
        try:
            if row.startswith('# '):
                if page:yield page
                id,title=map(str.strip,row[2:].split('|'))
                group=id.split('-')[0]
                if not re.fullmatch(TOPIC,id) or group!=file.stem or group not in VOLUMES or not title:
                    raise ValueError('topic number, volume or title')
                page=dict(id=id,volume=group,title=title,anchors={},claims=[],line=i,
                          file=file.relative_to(HERE).as_posix())
                section=''
            elif row.startswith('> '):
                scope,tags,related=map(str.strip,row[2:].split('|'))
                if scope not in SCOPES or 'scope' in page or not tags:raise ValueError('scope/tags')
                page.update(scope=scope,tags=tags.split(),links=related.split())
            elif row.startswith('@'):
                ref=resolve(row,web,events)
                if ref['key'] in page['anchors']:raise ValueError('duplicate source key')
                page['anchors'][ref['key']]=ref
            elif row.startswith('## '):section=row[3:].strip()
            else:
                m=re.fullmatch(r'([A-Z]+)\.('+KEY+r')\[([a-z](?:, *[a-z])*)\] +(.+)',row)
                if not m or not section:raise ValueError('claim syntax or missing heading')
                role,slug,keys,body=m.groups()
                refs=keys.replace(' ','').split(',')
                pins={page['anchors'][k]['pin'] for k in refs}
                if role not in KINDS or len(set(refs))!=len(refs):raise ValueError('kind or repeated citation')
                if role=='SPEC' and 'W' not in pins:raise ValueError('SPEC requires a public contract')
                if role=='CODE' and not pins.intersection(PINS):raise ValueError('CODE requires source')
                page['claims'].append(dict(id=page['id']+'/'+slug,kind=role,section=section,
                     key=slug,keys=refs,text=body,line=i))
        except Exception as ex:
            raise ValueError(f'{file.name}:{i} {ex} -- {row[:125]}') from ex
    if page:yield page

def check_pages(pages,draft=False):
    by_id=keyed(pages)
    claims=keyed(c for p in pages for c in p['claims'])
    for p in pages:
        id=p['id']
        if not p.get('scope') or not p['claims']:raise ValueError(f'{id} incomplete')
        uses={k for c in p['claims'] for k in c['keys']}
        if set(p['anchors'])!=uses:raise ValueError(f'{id} unused sources {set(p["anchors"])-uses}')
        missing=set(p['links'])-set(by_id)
        if not draft and missing:raise ValueError(f'{id} missing links {missing}')
        if id in p['links'] or len(set(p['links']))!=len(p['links']):raise ValueError(f'{id} repeated/self link')
        if not draft and not p['links']:raise ValueError(f'{id} isolated')
    if not draft:
        missing=set(VOLUMES)-{p['volume'] for p in pages}
        if missing:raise ValueError(f'unwritten volumes {missing}')
    return by_id,claims
def catalog():
    if BASE['format']!=1:raise ValueError('format')
    if IDENT['build']['revision']!=PINS['P']['revision'] or IDENT['build']['version']!=BASE['player']:
        raise ValueError('player identity mismatch')
    if IDENT['lastTrial']['restored']!=IDENT['build']['standaloneSha256']:
        raise ValueError('player restoration mismatch')
    web=keyed(row for path in sorted(DATA.glob('web*.psv')) for row in rows(path))
    for k,w in web.items():
        if not w['url'].startswith('https://') or not w['title']:raise ValueError(f'web reference {k}')
    logs=[dict(id=IDENT['id'],title='Installed player receipt',data=IDENT)]
    for log in sorted((HERE/'events').glob('*.jsonl')):
        logs.extend(json.loads(s) for s in lines(log) if s.strip())
    return web,keyed(logs)
def load(draft=False,only=''):
    web,events=catalog()
    pp=[]
    for vol in VOLUMES:
        if only and vol not in only.split(','):continue
        path=HERE/'chapters'/f'{vol}.md'
        if path.exists():pp.extend(topics(path,web,events))
    by_id,cc=check_pages(pp,draft)
    return dict(edition=BASE,volumes=VOLUMES,kinds=KINDS,pages=by_id,web=web,events=events)
def stats(doc):
    pages=doc['pages']
    facts=[c for p in pages.values() for c in p['claims']]
    refs=[r for p in pages.values() for r in p['anchors'].values()]
    return dict(topics=len(pages),claims=len(facts),words=sum(len(c['text'].split()) for c in facts),
                sources=len(refs),spans=sum(len(r.get('spans',())) for r in refs),
                files=len({r['path'] for r in refs if 'path' in r}),events=len(doc['events']),
                web=len(doc['web']),kinds=dict(Counter(c['kind'] for c in facts)))
if __name__=='__main__':
    import sys
    doc=load(draft=True,only=sys.argv[1] if len(sys.argv)>1 else '')
    print(jstr(stats(doc)))
