"""Validate the reference and preserve a checkable, version-specific content inventory."""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys
from corpus import HERE,DATA,BASE,git,jstr,load,sha
from economy import reserve
from topology import build,report,require


def artifacts():
    for p in sorted(HERE.rglob('*')):
        n=p.relative_to(HERE)
        if set(n.parts)&{'.local','.git','__pycache__','editions'}:continue
        if p.is_file():
            require(p.suffix in ('.psv','.md','.py','.json','.jsonl','.css','.js','.html','.toml','.txt','.svg')
                    or p.name in ('.gitignore','.gitattributes'),f'Unexpected reference material {n}')
            require(not p.is_symlink(), f'Unexpected reference link {n}')
            data=p.read_bytes().replace(b'\r\n',b'\n')
            data.decode('utf8')
            require(not re.search(rb'(?i)(?:[a-z]:[\\/]+users[\\/]|BEGIN (?:OPENSSH|RSA|EC) PRIVATE KEY|sk[_]live_|gh[pousr]_[a-z0-9]{30,})',data), f'Review private item {n}')
            yield {'path':n.as_posix(),'length':len(data),'sha256':sha(data)}


def validate(doc):
    reverse={}
    for k,v in doc['web'].items():
        require(all(v.values()),f'Missing source detail {k}')
        require(len(v['excerpt'].split())<=21,f'Quote too long {k}')
        url=v['url'].rstrip('/').lower()
        require(url not in reverse, f'Duplicate URL {k} {reverse.get(url)}')
        reverse[url]=k
    refs=[r for p in doc['pages'].values() for r in p['anchors'].values()]
    unused=set(doc['web'])-{r['id'] for r in refs if r['pin']=='W'}
    require(not unused,f'Unused external documents {sorted(unused)}')
    require(not doc['unresolved'],'Missing topic or relation')
    for name,p in doc['pages'].items():
        require(len(p['claims'])>=3 and len(p['anchors'])>=2, f'Insufficient evidence {name}')
    for event in doc['events'].values():
        require(event.get('title'), f'Missing event title {event["id"]}')
    return doc


def capture(doc):
    files=list(artifacts())
    pages={}
    for name,p in doc['pages'].items():
        ids=[c['key'] for c in p['claims']]
        data={k:v for k,v in p.items() if k not in ('line','incoming','interfaces','diagrams','questions')}
        data['claims']=[{k:v for k,v in c.items() if k!='line'} for c in data['claims']]
        pages[name]=dict(keys=ids,content=sha(jstr(data).encode()))
    result=dict(schema='reference-seal-1',version=BASE['document'],digest='sha256, UTF-8 LF, reference/ except editions/ and local state',
        summary=report(doc),files=files,topics=pages,
        events={x:sha(jstr(v).encode()) for x,v in doc['events'].items()},
        questions={x:sha(jstr(v).encode()) for x,v in doc['questions'].items()},
        interfaces=list(doc['interfaces']),diagrams=list(doc['diagrams']))
    require(re.fullmatch(r'\d+\.\d+\.\d+',BASE['document']),'Use a semantic document version')
    result['contentId']=sha(jstr(result).encode())
    return result


def continuity(current):
    for path in sorted((HERE/'editions').glob('*.json')):
        old=json.loads(path.read_text('utf8'))
        identifier=old.pop('contentId')
        require(sha(jstr(old).encode())==identifier,f'Historical inventory has changed {path.name}')
        require(old['version']==path.stem,'Edition filename mismatch')
        for topic,p in old['topics'].items():
            require(topic in current['topics'] and set(p['keys'])<=set(current['topics'][topic]['keys']),
                    f'Lost a persistent address under {topic}')
        for k,v in old['events'].items():
            require(current['events'].get(k)==v,f'Modified prior receipt {k}. Add a superseding record.')
        for field in ('questions','interfaces','diagrams'):
            require(set(old[field])<=set(current[field]), f'Lost IDs in {field}')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--create',action='store_true',help='Publish the first seal of this document version')
    parser.add_argument('--draft',action='store_true',help='Show reviewed change candidates before a version bump')
    args=parser.parse_args()
    require(not (args.create and args.draft),'Choose one review path')
    d=validate(build(load()))
    item=capture(d)
    continuity(item)
    name='editions/'+item['version']+'.json'
    out=HERE/name
    if args.create:
        blob=(json.dumps(item,ensure_ascii=False,sort_keys=True,indent=1,allow_nan=False)+'\n').encode()
        with reserve(source=len(blob)) as w:
            require(not out.exists(),'Never overwrite a past seal. Create a new version.')
            w.write('source',name,blob)
    if not args.draft:
        require(out.exists(),'No seal exists at this version. Check the draft before creating one.')
        reference=json.loads(out.read_text('utf8'))
        if reference!=item:
            before={r['path']:r['sha256'] for r in reference['files']}
            after={r['path']:r['sha256'] for r in item['files']}
            raise ValueError('Changed files '+', '.join(k for k in sorted(set(before)|set(after)) if before.get(k)!=after.get(k)))
    print(item['version'],item['contentId'],jstr(item['summary']))


if __name__=='__main__':
    try:main()
    except (ValueError,OSError) as e:sys.exit(f'No seal verified. {e}')
