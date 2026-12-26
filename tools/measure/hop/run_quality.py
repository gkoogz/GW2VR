"""Report actual camera response, submitted geometry and visible body on one line.

Use a straight clear path with a known outfit. Read both rates together.
Never count an unmatched draw, missing depth sample, or dropped frame as steady.
"""
import argparse
import contextlib
import io
import numpy as np
import body
import patches
from take import Take


def analyse(name, height=None):
    t=Take(name)
    if t.avatar is None or t.tracked is None or t.pose is None:
        raise ValueError('Missing player or camera tracking')
    ids=np.flatnonzero(t.tracked)
    if ids.size<3:
        raise ValueError('Too few tracked frames')
    p=t.avatar[ids]
    d=p[-1]-p[0]
    d[1]=0
    travel=np.linalg.norm(d)
    if travel<.5:
        d=p[0]-t.observer[ids[0]]
        d[1]=0
    if np.linalg.norm(d)<1.e-5:
        raise ValueError('No horizontal reference')
    d/=np.linalg.norm(d)
    lateral=np.array([d[2],0.,-d[0]])
    sideways=np.ptp(p@lateral)
    camera=t.cam[ids,3:6]
    yaw=np.degrees(np.unwrap(np.arctan2(camera[:,0],camera[:,2])))
    pitch=np.degrees(np.arcsin(np.clip(camera[:,1],-1,1)))
    # H is simulated head yaw, G is the game camera. The horizontal bearing
    # of the fixed observer towards the avatar measures the independent pan.
    # A zero-length arm has no direction. A pan is not proof of a mouse grip.
    arm=p-t.observer[ids]
    valid=np.isfinite(arm[:,[0,2]]).all() and np.all(np.hypot(arm[:,0],arm[:,2])>.05)
    pan=np.degrees(np.ptp(np.unwrap(np.arctan2(arm[:,0],arm[:,2])))) if valid else np.nan
    with t.meta_path.open(encoding='ascii') as lines:
        parts=patches.positions(t,lines)
    step,jump,_=patches.measure(t,parts,d)
    # Reuse the two independent measurements and all their validity checks.
    with contextlib.redirect_stdout(io.StringIO()):
        axis=body.report(t,name,height)
    _,depth,visible=axis['forward']
    matched=np.isfinite(step)
    age=t.pose[ids,2][t.pose[ids,4]>0]
    if not matched.any() or not age.size:
        raise ValueError('Missing pose timing or common draws')
    flags=[]
    if travel<.5:
        flags.append('still')
    if sideways>.5:
        flags.append('curved')
    if np.ptp(t.head[ids,0])>5 and np.ptp(yaw)<2:
        flags.append('camera-still')
    if depth.mean()<.8 or matched.mean()<.5:
        flags.append('limited')
    return (name,travel,np.ptp(t.head[ids,0]),np.ptp(yaw),pan,np.ptp(pitch),age.mean(),
            100*np.percentile(np.abs(step[matched]),95),jump.sum(),matched.sum(),
            visible.sum(),depth.sum(),axis['sideways'][2].sum(),','.join(flags))


def report(takes,height=None):
    print('take       net m    yaw H/G    pan  pitch G  age ms p95 cm  draws>10  depth>10 side  checks')
    for tag in takes:
        row=analyse(tag,height)
        print('%-10s %5.2f %5.1f/%4.1f %5.1f %7.1f %7.1f %6.2f  %3d/%-4d  %3d/%-4d %3d  %s'%row)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('takes',nargs='+')
    parser.add_argument('--height',type=float,help='Same known height in metres for all takes')
    args=parser.parse_args()
    report(args.takes,args.height)
