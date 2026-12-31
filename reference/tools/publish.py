"""Materialize one portable edition from a checked seal. Does not run the game."""
from __future__ import annotations
import argparse
import importlib.metadata
import json
from pathlib import Path
import re
import subprocess
from urllib.parse import urlsplit

import atlas
import paper
import relations
import seal
import topology
from topology import require
from economy import reserve,regular
from corpus import HERE,BASE,sha,jstr,load

TOOLS=HERE/'tools'
REPORT=145000000
TEMP=65000000
DATA='reference.json'

def filetext(key):
    return (TOOLS/key).read_text('utf8')

def viewer(doc):
    assets={'/* READER_SCRIPT */':filetext('reader.js'),
            '/* READER_STYLE */':filetext('reader.css'),
            'READER_JSON':json.dumps(doc,ensure_ascii=False,separators=(',',':'),allow_nan=False)
                         .replace('<',r'\u003c').replace('>',r'\u003e').replace('&',r'\u0026')}
    body=filetext('reader.html')
    for name,payload in assets.items():
        require(body.count(name)==1,'Invalid viewer slot')
        body=body.replace(name,payload)
    require(body.count('</script>')==2 and body.count('</style>')==1,'Unexpected active markup')
    return body

def validate_web(doc):
    for w in doc['web'].values():
        u=urlsplit(w['url'])
        require(u.scheme=='https' and u.hostname and not u.username and not u.password,'Invalid link')
    for a in (a for p in doc['pages'].values() for a in p['anchors'].values()):
        for s in a.get('spans',[]):
            require(s['url'].startswith(BASE['repository']+'/blob/'+a['revision']+'/'),'Invalid pin link')
    out=subprocess.run(['node',str(TOOLS/'checkreader.js')],input=jstr(doc).encode(),stdout=subprocess.PIPE,check=True)
    return json.loads(out.stdout)

def check_pdf(blob,stamp,doc):
    import pymupdf
    total=internal=0
    # Verify the real file: recovered searchable claim text, graphics pages,
    # every link target, the complete outline and physical text bounds.
    clean=lambda t:re.sub(r'\s+','',t)
    idx={n:k for k,n in stamp['locations'].items() if k in doc['pages']}
    with pymupdf.open(stream=blob,filetype='pdf') as pdf:
        require(len(pdf)==stamp['pages']==len(pdf.get_toc()) and len(pdf)>100,'Page count or outline')
        require(doc['publication']['contentId'] in pdf.metadata['subject'],'Wrong source identity')
        for i,p in enumerate(pdf,1):
            text=p.get_text()
            require(text.strip() and '\ufffd' not in text and '\x00' not in text,'Text missing on page '+str(i))
            if i in idx:
                t=doc['pages'][idx[i]]
                cooked=clean(text)
                require(clean(t['title']) in cooked and t['id'] in text,'Heading missing on '+idx[i])
                for c in t['claims']:
                    require(clean(c['text']) in cooked,'Missing claim '+c['id'])
                for k in t['anchors']:require('[*'+k+']' in cooked,'Missing proof '+t['id']+'*'+k)
            for x0,y0,x1,y1,*_ in p.get_text('words'):
                require(0<=x0<=x1<=p.rect.width and 0<=y0<=y1<=p.rect.height,'Overflow p'+str(i))
            for a in p.get_links():
                total+=1
                if a['kind']==pymupdf.LINK_GOTO:
                    internal+=1
                    require(0<=a['page']<len(pdf),'Unknown page link')
                else:
                    require(a['kind']==pymupdf.LINK_URI and a['uri'].startswith('https://'),'Invalid PDF link')
    require(total==stamp['links'] and total>internal>0,'Incomplete PDF links')
    return dict(pages=stamp['pages'],links=total,localLinks=internal,externalLinks=total-internal,
                smallestBody=min(stamp['bodyPoints'].values()))

def compile_doc(draft):
    doc=seal.validate(topology.build(load()))
    item=seal.capture(doc)
    seal.continuity(item)
    version=item['version']
    path=HERE/'editions'/(version+'.json')
    if not draft:
        require(path.exists() and json.loads(path.read_text('utf8'))==item,'The edition needs its exact source seal')
    doc=atlas.anatomy(doc)
    doc['publication']=dict(document=version,contentId=item['contentId'],sealed=not draft,
                            summary=item['summary'],baselinePin='P')
    return doc,item

def package(doc,item,writer,font_dir):
    web=validate_web(doc)
    db,census=relations.database(doc,atlas.map_player(),writer,TEMP)
    pdf,stamp=paper.Book(doc,font_dir).build()
    checked=check_pdf(pdf,stamp,doc)
    require(sum(census.values())+7==web['addresses'],'Browser and SQL address spaces differ')
    contents={
        DATA:json.dumps(doc,ensure_ascii=False,separators=(',',':'),allow_nan=False).encode(),
        'lookup.py':filetext('lookup.py').encode(),
        'check.py':filetext('portable_check.py').encode(),
        'index.html':viewer(doc).encode(),
        'GW2VR-Reference.pdf':pdf,
        'reference.sqlite':db,
        'pages.json':jstr(stamp).encode(),
        'source-seal.json':jstr(item).encode(),
        'READ-ME.md':(HERE/'PORTABLE.md').read_text('utf8').encode()
    }
    versions={k:importlib.metadata.version(k) for k in ('tree-sitter','tree-sitter-cpp','reportlab','pymupdf')}
    manifest=dict(schema='portable-1',document=item['version'],source=item['contentId'],
                  sealed=doc['publication']['sealed'],sql=census,web=web,pdf=checked,versions=versions,
                  files={name:{'bytes':len(data),'sha256':sha(data)} for name,data in contents.items()})
    contents['inventory.json']=(json.dumps(manifest,indent=2,sort_keys=True)+'\n').encode()
    return contents,manifest

def main():
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--draft',action='store_true',help='Build and validate without publishing')
    cli.add_argument('--fonts',type=Path,help='Folder with the typefaces listed in PORTABLE.md')
    args=cli.parse_args()
    doc,item=compile_doc(args.draft)
    directory='v'+item['version']
    with reserve(output=REPORT,scratch=TEMP) as writer:
        pack,report=package(doc,item,writer,args.fonts)
        total=sum(map(len,pack.values()))
        require(total<=REPORT,'Review storage before increasing the publication cap')
        # A changed checkout during typesetting must not leave a false receipt.
        require(seal.capture(topology.build(load()))==item,'Source changed during generation')
        if not args.draft:
            out=writer.paths['output']/directory
            if out.exists():
                regular(out)
                require(not (out/'inventory.json').exists(),'Edition already published. Verify with check.py.')
                # Resume only our own byte-identical interrupted writes.
                for child in out.iterdir():
                    require(child.name in pack and child.is_file() and not child.is_symlink()
                            and child.read_bytes()==pack[child.name],'Unrelated or different output in destination')
            for path,data in pack.items():
                writer.write('output',directory+'/'+path,data)
            for path,data in pack.items():
                require(sha((out/path).read_bytes())==sha(data),'Verification failed on '+path)
        print(jstr(dict(source=item['contentId'],version=directory,sealed=not args.draft,bytes=total,
                        web=report['web'],sql=report['sql'],pdf=report['pdf'])))
if __name__=='__main__':main()
