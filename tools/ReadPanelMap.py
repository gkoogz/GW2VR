"""UI-43 local coverage maps. No desktop, pixels, names or runtime access."""
from __future__ import annotations
import argparse
from collections import Counter
import struct
from pathlib import Path
import json

HEADER=struct.Struct("<16I")
SHAPE=struct.Struct("<12H")
CAP=61937280
CHANNEL=('game','ui','after','window','base','late','name','noPanel',
         'solidBase','solidLate','gameMismatch','uiMismatch','edgeX','edgeY','light','dark')

def decode(raw,tail=False):
    if len(raw)>CAP:
        raise ValueError('Size limit')
    at=0
    frames=[]
    while at<len(raw):
        if at+HEADER.size>len(raw) and tail:break
        if at+HEADER.size>len(raw):raise ValueError('Truncated header')
        (magic,v,num,w,h,nx,ny,flags,n,elapsed,sw,sh,early,late,other,over)=HEADER.unpack_from(raw,at)
        if (magic!=0x314d5047 or v!=1 or num!=1+len(frames) or num>90 or
            not 0<w<=4096 or not 0<h<=2304 or nx!=(w+15)//16 or ny!=(h+15)//16 or
            flags>255 or n+other>4096 or early+late!=n or
            not 0<sw<=16384 or not 0<sh<=16384):
            raise ValueError('Unexpected record')
        at+=HEADER.size
        end=at+nx*ny*16+n*SHAPE.size
        if end>len(raw) and tail:break
        if end>len(raw):raise ValueError('Truncated payload')
        blocks=raw[at:at+nx*ny*16];at+=len(blocks)
        shapes=[]
        for fields in struct.iter_unpack(SHAPE.format,raw[at:end]):
            coords=tuple(d-8192 for d in fields[:8])
            if fields[10] not in (56,80) or fields[11]>1:
                raise ValueError('Bad control metadata')
            shapes.append((*coords,*fields[8:]))
        if sum(s[-1] for s in shapes)!=late:raise ValueError('Bad phase count')
        frames.append(dict(seq=num,ms=elapsed,width=w,height=h,nx=nx,ny=ny,world=[sw,sh],flags=flags,
                           early=early,late=late,rejected=other,over=over,blocks=blocks,shapes=shapes))
        at=end
    return frames

def stats(f,rect=None):
    blocks=f['blocks']
    if rect:
        x,y,r,b=rect
        if not (0<=x<r<=f['width'] and 0<=y<b<=f['height']):raise ValueError('Rectangle outside client')
        blocks=b''.join(blocks[16*(i*f['nx']+x//16):16*(i*f['nx']+(r+15)//16)]
                        for i in range(y//16,(b+15)//16))
    return {name:sum(blocks[i::16]) for i,name in enumerate(CHANNEL)}

def common(f):
    counts=Counter((d[2]-d[0],d[3]-d[1],d[8],d[9],d[11]) for d in f['shapes'])
    return sorted(counts.items(),key=lambda it:-it[1])

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('record',type=Path)
    p.add_argument('--tail',action='store_true')
    p.add_argument('--frame',type=int)
    p.add_argument('--box',nargs=4,type=int)
    opt=p.parse_args()
    if opt.record.stat().st_size>CAP:raise ValueError('Size limit')
    frames=decode(opt.record.read_bytes(),opt.tail)
    for f in frames:
        if opt.frame and opt.frame!=f['seq']:continue
        summary={k:v for k,v in f.items() if k not in ('blocks','shapes')}
        summary['coverage']=stats(f,opt.box)
        if opt.frame:summary['sizes']=common(f)[:40]
        print(json.dumps(summary,sort_keys=True))

if __name__=='__main__':
    main()
