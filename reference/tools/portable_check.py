"""Read the local package without running any of its scripts or accessing the network."""
import hashlib
import json
from pathlib import Path
import sqlite3

NAMES={'reference.json','reference.sqlite','pages.json','source-seal.json','index.html',
       'GW2VR-Reference.pdf','lookup.py','check.py','READ-ME.md'}

def verify(root):
    digest=lambda data:hashlib.sha256(data).hexdigest()
    read=lambda name:json.loads((root/name).read_text('utf-8'))
    item=read('inventory.json')
    if item['schema']!='portable-1' or not item['sealed'] or set(item['files'])!=NAMES:
        raise ValueError('Incomplete edition')
    for name,row in item['files'].items():
        path=root/name
        if (path.is_symlink() or not path.is_file() or path.stat().st_size!=row['bytes'] or
                digest(path.read_bytes())!=row['sha256']):
            raise ValueError('Changed '+name)
    src=read('source-seal.json')
    seal=src.pop('contentId')
    payload=json.dumps(src,ensure_ascii=False,sort_keys=True,separators=(',',':'),allow_nan=False).encode()
    if seal!=digest(payload) or seal!=item['source'] or read('pages.json')['contentId']!=seal:
        raise ValueError('Seal mismatch')
    doc=read('reference.json')
    if not doc['publication']['sealed'] or doc['publication']['contentId']!=seal:
        raise ValueError('Working copy in the sealed package')
    db=sqlite3.connect((root/'reference.sqlite').as_uri()+'?mode=ro&immutable=1',uri=True)
    try:
        db.execute('PRAGMA query_only=ON')
        db.execute('PRAGMA temp_store=MEMORY')
        db.execute('PRAGMA trusted_schema=OFF')
        if db.execute("SELECT value FROM meta WHERE key='contentId'").fetchone()!=(seal,):
            raise ValueError('Different edition in SQL')
        if db.execute('PRAGMA integrity_check').fetchone()!=('ok',) or db.execute('PRAGMA foreign_key_check').fetchone():
            raise ValueError('Database integrity failure')
        if dict(db.execute('SELECT kind,count(*) FROM node GROUP BY kind'))!=item['sql']:
            raise ValueError('Different address population')
        if not db.execute('SELECT id FROM search WHERE search MATCH ? LIMIT 1',('camera',)).fetchone():
            raise ValueError('Empty search index')
    finally:
        db.close()
    return item

if __name__=='__main__':
    manifest=verify(Path(__file__).resolve().parent)
    print('Verified local edition',manifest['document'],manifest['source'])
