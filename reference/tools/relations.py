"""Generate a read-only, joinable snapshot. The source of truth is the sealed reference tree."""
from __future__ import annotations
from pathlib import Path
import sqlite3
import tempfile

from corpus import jstr
from topology import require

SCHEMA = """
PRAGMA foreign_keys=ON;
PRAGMA temp_store=MEMORY;
CREATE TABLE meta(key TEXT PRIMARY KEY,value TEXT NOT NULL);
CREATE TABLE node(id TEXT PRIMARY KEY,kind TEXT NOT NULL,title TEXT NOT NULL,body TEXT NOT NULL,
                  scope TEXT NOT NULL,volume TEXT NOT NULL,tag TEXT NOT NULL);
CREATE TABLE edge(src TEXT REFERENCES node,dst TEXT REFERENCES node,via TEXT,
                  PRIMARY KEY(src,dst,via)) WITHOUT ROWID;
CREATE INDEX incoming ON edge(dst,via,src);
CREATE TABLE pin(id TEXT PRIMARY KEY,git TEXT NOT NULL,label TEXT NOT NULL);
CREATE TABLE span(proof TEXT REFERENCES node,pin TEXT REFERENCES pin,path TEXT NOT NULL,first INTEGER,last INTEGER,
                  sha256 TEXT,git_blob TEXT,sample_at INTEGER,sample TEXT,url TEXT,
                  PRIMARY KEY(proof,first)) WITHOUT ROWID;
CREATE INDEX by_range ON span(path,pin,first,last);
CREATE TABLE receipt(id TEXT PRIMARY KEY REFERENCES node,record TEXT);
CREATE TABLE inquiry(id TEXT PRIMARY KEY REFERENCES node,priority INTEGER,state TEXT,minimum TEXT,
                     avoid TEXT,measurement TEXT,decision TEXT);
CREATE TABLE portal(id TEXT PRIMARY KEY REFERENCES node,direction TEXT,owner TEXT,clock TEXT,probe TEXT);
CREATE TABLE step(diagram TEXT REFERENCES node,seq INTEGER,origin TEXT,target TEXT,action TEXT,
                  join_key TEXT,label TEXT,condition TEXT,PRIMARY KEY(diagram,seq));
CREATE TABLE source(id TEXT PRIMARY KEY REFERENCES node,publisher TEXT,accessed TEXT,url TEXT);
CREATE TABLE inventory(pin TEXT REFERENCES pin,path TEXT,git_blob TEXT,lines INTEGER,bytes INTEGER,
                       PRIMARY KEY(pin,path)) WITHOUT ROWID;
CREATE TABLE symbol(pin TEXT,path TEXT,kind TEXT,name TEXT,first INTEGER,last INTEGER,
                    FOREIGN KEY(pin,path) REFERENCES inventory);
CREATE INDEX by_name ON symbol(name COLLATE NOCASE);
CREATE TABLE dependency(pin TEXT,path TEXT,line INTEGER,spelling TEXT,resolved TEXT,
                        FOREIGN KEY(pin,path) REFERENCES inventory);
CREATE INDEX by_inclusion ON dependency(resolved);
CREATE VIRTUAL TABLE search USING fts5(id,title,body,tag,tokenize='unicode61 remove_diacritics 2');
CREATE VIEW impact AS
 SELECT s.pin,s.path,s.first,s.last,s.proof,e.src AS claim,t.src AS topic,q.src AS question
 FROM span s JOIN edge e ON e.dst=s.proof AND e.via='supported_by'
 JOIN edge t ON t.dst=e.src AND t.via='claim'
 LEFT JOIN edge q ON q.dst=t.src AND q.via='topics';
"""

def construct(doc,catalog):
    con=sqlite3.connect(':memory:')
    con.executescript(SCHEMA)
    for k in ('contentId','document','baselinePin','sealed'):
        con.execute('INSERT INTO meta VALUES(?,?)',(k,str(doc['publication'][k])))
    for k,p in doc['edition']['sources'].items():
        con.execute('INSERT INTO pin VALUES(?,?,?)',(k,p['revision'],p['label']))
    edges=set()
    def links(src,field,dests):
        for dst in dests:edges.add((src,dst,field))
    def node(k,kind,title,text,scope='',vol='',tag=''):
        con.execute('INSERT INTO node VALUES(?,?,?,?,?,?,?)',(k,kind,title,text,scope,vol,tag))
    for k,v in doc['volumes'].items():node(k,'volume',v['section'],v['focus'],vol=k)
    for k,p in doc['pages'].items():
        v=p['volume']
        node(k,'topic',p['title'],' '.join(p['tags']),p['scope'],v,p['side']+' '+p['layer'])
        links(v,'topic',[k])
        links(k,'related',p['links'])
        for c in p['claims']:
            node(c['id'],'claim',c['section'],c['text'],p['scope'],v,c['kind'])
            links(k,'claim',[c['id']])
            links(c['id'],'supported_by',[k+'*'+t for t in c['keys']])
        for key,a in p['anchors'].items():
            address=k+'*'+key
            links(k,'proof',[address])
            if 'path' in a:
                node(address,'proof',a['path']+':'+a['lines'],' '.join(a.get('symbols',[])),p['scope'],v,a['pin'])
                for x in a['spans']:
                    con.execute('INSERT INTO span VALUES(?,?,?,?,?,?,?,?,?,?)',
                        (address,a['pin'],a['path'],x['first'],x['last'],x['hash'],a['blob'],
                         x.get('at'),x.get('sample'),x['url']))
            else:
                node(address,'proof',a['title'],a['id'],p['scope'],v,a['pin'])
                links(address,'refers_to',[a['id']])
    for k,r in doc['questions'].items():
        node(k,'question',r['question'],' '.join(r[z] for z in ('answer','avoid','gap','decision')),r['state'],'',r['terms'])
        con.execute('INSERT INTO inquiry VALUES(?,?,?,?,?,?,?)',
                    (k,int(r['priority']),r['state'],r['minimum'],r['avoid'],r['gap'],r['decision']))
        for field in ('topics','evidence'):links(k,field,r[field])
    for k,r in doc['interfaces'].items():
        node(k,'interface',r['name'],' '.join(r[f] for f in ('transfer','owner','clock','probe')),r['direction'])
        con.execute('INSERT INTO portal VALUES(?,?,?,?,?)',(k,r['direction'],r['owner'],r['clock'],r['probe']))
        for field in ('outside','inside','factors'):links(k,field,r[field])
    for k,r in doc['diagrams'].items():
        node(k,'diagram',r['title'],r['reading'],r['scope'])
        for st in r['steps']:
            n=int(st['sequence'])
            name=k+'@'+str(n)
            node(name,'step',st['label'],st['condition'],r['scope'],'',st['join'])
            links(k,'step',[name])
            for field in ('proof','interface'):links(name,field,st[field])
            con.execute('INSERT INTO step VALUES(?,?,?,?,?,?,?,?)',
                        (k,n,st['origin'],st['target'],st['edge'],st['join'],st['label'],st['condition']))
    for k,r in doc['events'].items():
        node(k,'receipt',r['title'],jstr(r))
        con.execute('INSERT INTO receipt VALUES(?,?)',(k,jstr(r)))
    for k,r in doc['web'].items():
        node(k,'source',r['title'],r['excerpt'],tag=r['publisher'])
        con.execute('INSERT INTO source VALUES(?,?,?,?)',(k,r['publisher'],r['accessed'],r['url']))
    con.executemany('INSERT INTO edge VALUES(?,?,?)',sorted(edges))
    for r in catalog:
        path=r['path']
        con.execute('INSERT INTO inventory VALUES(?,?,?,?,?)',('P',path,r['blob'],r['lines'],r['length']))
        for field,sql in [('symbols','INSERT INTO symbol VALUES(?,?,?,?,?,?)'),
                          ('includes','INSERT INTO dependency VALUES(?,?,?,?,?)')]:
            con.executemany(sql,(('P',path,*entry) for entry in r[field]))
    con.execute('INSERT INTO search SELECT id,title,body,tag FROM node ORDER BY id')
    con.execute("INSERT INTO search(search) VALUES('optimize')")
    con.commit()
    return con

def verify(con,doc):
    q=con.execute
    require(q('PRAGMA integrity_check').fetchone()==('ok',),'Damaged SQLite')
    require(not q('PRAGMA foreign_key_check').fetchall(),'Broken relationship')
    require(q("SELECT value FROM meta WHERE key='contentId'").fetchone()==(doc['publication']['contentId'],),'Wrong edition')
    n=sum(len(p['claims']) for p in doc['pages'].values())
    require(q("SELECT COUNT(DISTINCT src) FROM edge WHERE via='supported_by'").fetchone()[0]==n,'Missing claim proofs')
    for tab,key in [('source','web'),('portal','interfaces'),('inquiry','questions'),('receipt','events')]:
        require(q('SELECT count(*) FROM '+tab).fetchone()[0]==len(doc[key]),'Incomplete '+tab)
    require(q('SELECT count(*) FROM node').fetchone()==q('SELECT count(*) FROM search').fetchone(),'Search coverage')
    require(q("""SELECT count(*) FROM node WHERE kind='claim' AND id NOT IN
              (SELECT src FROM edge WHERE via='supported_by')""").fetchone()[0]==0,'Orphan claim')
    return dict(q('SELECT kind,count(*) FROM node GROUP BY kind'))

def database(doc,catalog,writer,budget):
    # Some Windows Python packages omit Connection.serialize. Build in
    # memory and use a bounded backup to the registered scratch root.
    con=construct(doc,catalog)
    try:
        counts=verify(con,doc)
        size=con.execute('PRAGMA page_count').fetchone()[0]*con.execute('PRAGMA page_size').fetchone()[0]
        require(size<=budget,'SQLite exceeds reserved scratch')
        if hasattr(con,'serialize'):
            return con.serialize(),counts
        writer.debit('scratch',size)
        with tempfile.TemporaryDirectory(prefix='index-',dir=writer.paths['scratch']) as tmp:
            path=Path(tmp)/'reader.db'
            dest=sqlite3.connect(path)
            try:
                dest.execute('PRAGMA journal_mode=OFF')
                dest.execute('PRAGMA temp_store=MEMORY')
                con.backup(dest)
                require(path.stat().st_size<=size,'SQLite exceeded expected size')
                verify(dest,doc)
            finally:
                dest.close()
            return path.read_bytes(),counts
    finally:
        con.close()
