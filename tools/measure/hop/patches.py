"""Measure coherent player motion from a test rig's # body samples.

Only identical tags of the same draw size in the same world are comparable.
These are the eye's submitted positions. They can be occluded or off screen.
Use body.py alongside this report to check the actual visible silhouette.
"""
import argparse
import sys
from pathlib import Path
import numpy as np
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'light'))
from take import Take


def positions(t,lines):
    if t.tracked is None or t.format<2:
        raise ValueError('A recording with same-pair scene and observer data is required')
    by_frame={f:i for i,f in enumerate(t.frame)}
    out=[{} for _ in t.frame]
    for line in lines:
        if not line.startswith('# body '):
            continue
        v=line.split()
        if len(v)!=11:
            raise ValueError('Incomplete body row')
        frame,tag,count=map(int,v[2:5])
        if frame not in by_frame or not 1<=tag<=255 or not 24<=count<=2048*192 or count%3:
            raise ValueError('Invalid body row')
        i=by_frame[frame]
        if tag in out[i]:
            raise ValueError('Duplicate draw tag')
        xyz=np.asarray(v[5:],float).reshape(2,3)
        if not np.isfinite(xyz).all() or np.any(xyz[:,2]<=.08):
            raise ValueError('Invalid body position')
        axes,eye=t.world(i)
        out[i][tag]=(count,xyz@axes+(eye-t.avatar[i]))
    return out


def measure(t,parts,direction,limit=.10):
    # Test for agreement across draws as well as within them. A swinging
    # sleeve or one moving accessory cannot decide for the entire player.
    n=len(parts)-1
    valid=t.adjacent&(t.change==0)&t.tracked[1:]&t.tracked[:-1]
    common=np.full(n,np.nan)
    jump=np.zeros(n,bool)
    matched=np.zeros(n,int)
    for i in np.flatnonzero(valid):
        a,b=parts[i:i+2]
        step=[]
        for tag in sorted(a.keys()&b.keys()):
            count,before=a[tag]
            size,after=b[tag]
            if count!=size:
                continue
            step.append((after-before)@direction)
        matched[i]=len(step)
        if len(step)<3:
            continue
        d=np.asarray(step)
        common[i]=np.median(d)
        pos=np.sum(np.min(d,axis=1)>limit)
        neg=np.sum(np.max(d,axis=1)<-limit)
        jump[i]=max(pos,neg)>=max(3,(2*len(step)+2)//3)
    return common,jump,matched


def report(name):
    t=Take(name)
    with t.meta_path.open(encoding='ascii') as lines:
        parts=positions(t,lines)
    if not any(parts):
        raise ValueError('No player draws in this take')
    ids=np.flatnonzero(t.tracked)
    if len(ids)<2:
        raise ValueError('Too few tracked samples')
    forward=t.avatar[ids[-1]]-t.avatar[ids[0]]
    forward[1]=0
    if np.linalg.norm(forward)<.5:
        forward=t.avatar[ids[0]]-t.observer[ids[0]]
        forward[1]=0
    if np.linalg.norm(forward)<.001:
        raise ValueError('No horizontal reference')
    forward/=np.linalg.norm(forward)
    print(f'{name}  {sum(map(bool,parts))}/{t.n} frames with measured draws, '
          f'{np.sum(t.change==1)} world changes excluded')
    for label,direction in [('forward',forward),('sideways',[forward[2],0.,-forward[0]])]:
        common,jump,matched=measure(t,parts,direction)
        usable=np.isfinite(common)
        if not usable.any():
            raise ValueError('Too few matching body draws within the same scenes')
        print(f'  {label}  comparable {usable.sum()}/{t.n-1}, median draws {np.median(matched[usable]):.0f}, '
              f'p95 absolute step {np.percentile(np.abs(common[usable]),95)*100:.2f} cm, '
              f'coherent >10 cm {jump.sum()}')
        if t.pose is not None:
            known=t.pose[1:,4]>0
            held=np.abs(t.pose[1:,5])<1.e-4
            for why,which in [('pose changed',known&~held),('repeated',known&held),('unknown',~known)]:
                print(f'    {why}: {np.sum(jump&which)}/{np.sum(usable&which)}')
        if jump.any():
            print('    First affected pairs:',', '.join(map(str,t.frame[1:][jump][:8])))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('takes',nargs='+')
    for tag in p.parse_args().takes:
        try:
            report(tag)
        except (ValueError,OSError) as e:
            sys.exit(f'{tag}: {e}')
