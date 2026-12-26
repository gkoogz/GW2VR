"""Estimate longitudinal error during a straight run. Gaps restart the sum."""
import sys
import numpy as np
from hop import Take, fit


def report(t,name):
    direction=(t.cam[-1,:3]-t.cam[0,:3])*[1,0,1]
    length=np.linalg.norm(direction)
    if length<.5:
        print(f'{name} has less than 0.5 m net horizontal camera movement. No reliable run axis.')
        return
    direction/=length
    position=(t.cam[:,:3]-t.cam[0,:3])@direction
    offset=0.
    print(f'{name} longitudinal shift across new worlds. Missing fits and gaps reset the cumulative shift.')
    for i in range(1,t.n):
        if t.change[i-1]<0:
            offset=0.
            print(f'  Pair {t.frame[i]} unknown transition')
            continue
        if not t.change[i-1]:
            continue
        result=fit(t,i,i-1)
        step=100*result[1]@direction if result is not None else np.nan
        offset=offset+step if np.isfinite(step) else 0.
        evidence=''
        if t.fit is not None:
            f=t.fit[i]
            evidence=f' inliers {f[0]:.0f} corrected {f[1]:.0f} refusal {f[2]:.0f}'
        print(f'  Pair {t.frame[i]} at {t.ms[i]-t.ms[0]:.1f} ms, scene {t.scene[i]}, '
              f'camera {position[i]:.2f} m, step {position[i]-position[i-1]:+.2f} m, '
              f'fit {step:+.1f} cm, sum {offset:+.1f} cm{evidence}')


if __name__=='__main__':
    for n in sys.argv[1:]:
        report(Take(n),n)
