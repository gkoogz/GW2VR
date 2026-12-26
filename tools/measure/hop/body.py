"""Measure coherent body jumps without identifying an outfit or reading player names.

Use a recording of a straight run. Track distinct height bands of the actual
visible depth around the reported player. This is a diagnostic, not a joint
tracker. Occluders and non-humanoid outfits need a visual cross-check.
"""
import argparse
import sys
from pathlib import Path
import numpy as np
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'light'))
from take import Take

BANDS=((.41,.55),(.61,.75),(.84,.98))
NAMES=('waist','chest','head')
MIN_SAMPLES=16


def cloud(t,i,radius,top):
    if not t.tracked[i]:
        return np.empty((0,3))
    axes,eye=t.world(i)
    l,r,d,u=t.tangents(i)
    if not (l<r and d<u):
        raise ValueError('Invalid signed eye tangents')
    # Bound work to the projected box. Keep the eye offset and the
    # asymmetric lens. The centre of the image need not be straight ahead.
    target=t.avatar[i]
    bounds=np.array([[x,y,z] for x in (-radius,radius) for y in (.24,top)
                     for z in (-radius,radius)])
    q=(bounds+target-eye)@axes.T
    if np.min(q[:,2])<=.08:
        return np.empty((0,3))
    fx=(q[:,0]/q[:,2]-l)/(r-l)*t.W-t.x
    fy=(q[:,1]/q[:,2]-u)/(d-u)*t.H-t.y
    x0,x1=max(0,int(np.floor(fx.min()))),min(t.w,int(np.ceil(fx.max())))
    y0,y1=max(0,int(np.floor(fy.min()))),min(t.h,int(np.ceil(fy.max())))
    if x0>=x1 or y0>=y1:
        return np.empty((0,3))
    z=t.z(i)[y0:y1,x0:x1]
    y,x=np.nonzero((z>1e-7)&(z<=1))
    dist=.08/z[y,x].astype(float)
    rays=np.stack([l+(r-l)*(x+x0+t.x+.5)/t.W,u+(d-u)*(y+y0+t.y+.5)/t.H,np.ones(len(y))],1)
    rel=eye-target+(rays*dist[:,None])@axes
    keep=(rel[:,1]>=.24)&(rel[:,1]<top)&(rel[:,0]**2+rel[:,2]**2<radius**2)
    return rel[keep]


def locate(points,height):
    bands=np.full((len(BANDS),3),np.nan)
    for idx,(low,high) in enumerate(BANDS):
        roi=points[(points[:,1]>=low*height)&(points[:,1]<high*height)]
        if len(roi)>=MIN_SAMPLES:
            bands[idx]=np.median(roi,axis=0)
    return bands


def compare(t,centres,direction,minimum=.10):
    # Work only with consecutive submissions. Never interpolate over missing
    # depth, tracking loss, pauses or a dropped capture.
    dt=np.diff(t.ms)
    valid=(np.diff(t.frame)==1)&(dt>0)&(dt<125)&t.tracked[1:]&t.tracked[:-1]
    delta=np.diff(centres@direction,axis=0)
    valid&=np.isfinite(delta).all(axis=1)
    if not valid.any():
        raise ValueError('No adjacent pairs have enough depth in all three bands')
    # A swinging jacket hem must not count as a jump of the whole character.
    common=(np.min(delta,axis=1)>minimum)|(np.max(delta,axis=1)<-minimum)
    return delta,valid,common&valid


def report(t,name,height=None,radius=.62):
    if t.tracked is None:
        raise ValueError('Record with observer metadata enabled')
    tracked=np.flatnonzero(t.tracked)
    if len(tracked)<3:
        raise ValueError('Too few valid tracking samples')
    direction=t.avatar[tracked[-1]]-t.avatar[tracked[0]]
    direction[1]=0
    distance=np.linalg.norm(direction)
    stationary=distance<.5
    if stationary:
        direction=t.avatar[tracked[0]]-t.observer[tracked[0]]
        direction[1]=0
    if np.linalg.norm(direction)<1.e-5:
        raise ValueError('No horizontal reference for the run')
    direction/=np.linalg.norm(direction)
    side=np.array([direction[2],0.,-direction[0]])
    if height is None:
        estimates=[]
        for i in tracked[::max(1,len(tracked)//16)]:
            pts=cloud(t,i,radius,3.1)
            if len(pts)>=100:
                estimates.append(np.quantile(pts[:,1],.988))
        if not estimates:
            raise ValueError('No player-sized foreground object inside this crop')
        height=float(np.median(estimates))
    centres=np.array([locate(cloud(t,i,radius,1.12*height),height) for i in range(t.n)])
    print(f'{name}: {t.n} pairs, net travel {distance:.2f} m, height {height:.2f} m, radius {radius:.2f} m')
    print('  axis        usable      p95 absolute step (cm)      coherent >10 cm')
    print('                          waist    chest     head     all three bands')
    results={}
    for axis,unit in (('forward',direction),('sideways',side)):
        delta,valid,jump=compare(t,centres,unit)
        p95=100*np.percentile(np.abs(delta[valid]),95,axis=0)
        results[axis]=(delta,valid,jump)
        print(f'  {axis:10s} {valid.sum():3d}/{len(valid):3d}   '+''.join(f'{p:9.2f}' for p in p95)+f'      {jump.sum():3d}')
        def rate(where):
            return f'{(jump&where).sum()}/{(valid&where).sum()}'
        print(f'    New world {rate(t.change==1)}, reused world {rate(t.change==0)}, unknown {rate(t.change<0)}')
        if t.pose is not None:
            step=t.pose[1:,4]>0
            held=np.abs(t.pose[1:,5])<1.e-4
            print(f'    New pose {rate(step&~held)}, repeated pose {rate(step&held)}, unknown {rate(~step)}')
        if jump.any():
            print('    First affected pairs:',', '.join(map(str,t.frame[1:][jump][:8])))
        if valid.sum()<.8*len(valid):
            print('    Low coverage. Inspect the crop before drawing conclusions.')
    if stationary:
        print('  Less than 0.5 m net movement. Treat as a stationary control only.')
    else:
        line=t.avatar[tracked]@side
        if np.ptp(line)>.5:
            print('  Path curved by over 0.5 m. Use a straighter section for a running comparison.')
    return results


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('takes',nargs='+')
    parser.add_argument('--height',type=float,help='Use one standing height in metres for a whole comparison')
    parser.add_argument('--radius',type=float,default=.62)
    args=parser.parse_args()
    for tag in args.takes:
        try:
            report(Take(tag),tag,args.height,args.radius)
        except ValueError as e:
            sys.exit(f'{tag}: {e}')
