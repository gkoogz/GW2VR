"""Measure alignment across true world changes or reproduce the original camera-step selection."""
import argparse
import numpy as np
from hop import Take, fit


def report(t, name, camera_step=False):
    travel=np.linalg.norm(np.diff(t.cam[:,:3],axis=0),axis=1)
    elapsed=(t.ms[-1]-t.ms[0])/1000
    speed=np.linalg.norm((t.cam[-1]-t.cam[0])[[0,2]])/elapsed if elapsed>0 else np.nan
    if camera_step:
        selected=t.adjacent & (travel>.02)
        label="camera steps over 2 cm"
    else:
        selected=t.change==1
        label="known world changes"
    new=np.flatnonzero(selected)+1
    measured=[]
    for i in new:
        result=fit(t,i,i-1)
        if result is not None:
            measured.append(np.linalg.norm(result[1]))
    values=np.asarray(measured)
    print(f'{name} camera {speed:.1f} m/s, {len(new)} {label}, {len(values)} fits, '
          f'{sum(t.change<0)} transitions of unknown scene')
    if len(values):
        print(f'  Off by over 5 cm {sum(values>.05)}/{len(values)}, '
              f'largest {100*values.max():.1f} cm, median {100*np.median(values):.2f} cm')
    if t.fit is not None:
        checks=t.fit[new]
        good=checks[checks[:,0]>=12]
        print(f'  With 12+ inliers {len(good)}, corrected {sum(good[:,1]>0)}, '
              f'disputed {sum(good[:,5]>0)}')
    else:
        print('  Per-world registration unavailable on a legacy recording.')
    return values


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('takes',nargs='+')
    parser.add_argument('--camera-step', action='store_true',
                        help='Select consecutive source camera movements over 2 cm for historical comparisons')
    args=parser.parse_args()
    for name in args.takes:
        report(Take(name),name,args.camera_step)
