"""Recount POP08 on its seven exact v2 inputs. This is not a general recording reader."""
from __future__ import annotations
import argparse, json
from collections import Counter
from hashlib import sha256
from pathlib import Path
from corpus import HERE
from topology import require

# Stride and texture extent. A viewport and a quad's own painted extent
# are different things. Deliberately call this a sequence, not a dialog.
MARK=(32,4,4)
FILL=(80,1024,1024)
GRID=(FILL,)+((56,512,512),)*9

def part(row,w,h):
    port=tuple(map(float,row[51:55]))
    cut=int(row[15])
    if (int(row[1])!=3 or int(row[2])!=6 or int(row[55])!=0 or int(row[56])<0 or
        any(abs(a-b)>=.5 for a,b in zip(port,(0,0,w,h))) or cut not in (0,1)):
        return None
    if cut:
        l,t,r,b=map(int,row[17:21])
        if l>0 or t>0 or r<w or b<h:return None
    return int(row[3]),int(row[8]),int(row[9])

def scan(data):
    lines=iter(data.decode('ascii').splitlines())
    require(next(lines)=='window-shapes-v2','Only the exact v2 order study is supported')
    totals=Counter({k:0 for k in 'frames unusable painted dimmers frames_with next_background next_grid grids_without'.split()})
    run=peak=first=last=0
    for line in lines:
        parts=line.split()
        if parts[0]=='end':
            saved,pending=map(int,parts[1:])
            require(saved==totals['frames']+pending and next(lines,None) is None,'Partial order study')
            return totals,dict(first=first,last=last,longest=peak)
        require(len(parts)==6 and parts[0]=='F','Unexpected sample')
        sequence,_,n,lost,closed=map(int,parts[1:])
        m=next(lines).split()
        require(m[0]=='M' and len(m)==9 and m[1:5]==m[5:] and int(m[1]) and not lost and closed==1,
                'An unowned or incomplete span cannot contribute to this recount')
        sig=[]
        for _ in range(n):
            draw=next(lines).split()
            require(len(draw)==57 and draw[0]=='D','Bad draw')
            if draw[12]==m[1] and int(draw[2])>0:
                sig.append(part(draw,int(m[2]),int(m[3])))
        hits=0
        for i,item in enumerate(sig):
            if item==MARK:
                hits+=1
                totals['next_background']+=i+1<len(sig) and sig[i+1]==FILL
            if item==FILL and tuple(sig[i:i+10])==GRID:
                totals['next_grid' if i and sig[i-1]==MARK else 'grids_without']+=1
        totals.update(frames=1,painted=bool(sig),dimmers=hits,frames_with=bool(hits))
        if hits:
            run+=1
            peak=max(peak,run)
            first=first or sequence
            last=sequence
        else:run=0
    raise ValueError('Missing terminal record')

def verify(root):
    records=HERE/'events/window-fractional.jsonl'
    article,=[r for r in map(json.loads,records.read_text('utf-8').splitlines()) if r['id']=='POP08']
    totals=Counter()
    received=set()
    for row in article['windows']:
        item=row['study'],row['take']
        require(item not in received and item in {(1,1),(1,2),(2,1),(3,1),(3,2),(4,1),(4,2)},'Unexpected sample population')
        received.add(item)
        source=root/('menus%02d'%item[0])/('shapes-%02d.tsv'%item[1])
        require(source.resolve().is_relative_to(root) and source.stat().st_size<64000000,'Bad input location or size')
        data=source.read_bytes()
        require(sha256(data).hexdigest()==row['sha256'],'Receipt mismatch, no substitution allowed')
        stats,span=scan(data)
        expect={k:v for k,v in row.items() if k not in {'study','take','sha256'}}
        require(all((dict(stats)|span)[k]==v for k,v in expect.items()),'Mismatch in recording '+str(item))
        totals.update(stats)
    require(len(received)==7 and dict(totals)==article['counts'],'Wrong population or order counts')
    print(json.dumps(dict(totals),sort_keys=True))

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root',type=Path)
    verify(parser.parse_args().root.resolve())
