"""Check how often the game and XR have both advanced at each callback.

This is an upper bound. It cannot predict the response time or authorize
movement. The controller still checks the world, focus and physical inputs.
"""
from pathlib import Path
from argparse import ArgumentParser
import numpy as np

NAMES = {1:'world', 2:'post', 3:'drive', 4:'tail'}


def load(session):
    rows=np.genfromtxt(Path(session)/'camera-phases.csv', names=True,
                       delimiter=',', ndmin=1, dtype=float)
    if not len(rows) or not np.isfinite(rows.view(float)).all() or np.any(rows['lost']):
        raise ValueError('Empty, nonfinite or dropped marks')
    if not np.isin(rows['phase'],list(NAMES)).all():
        raise ValueError('Unknown mark')
    return rows


def opportunities(rows,start,stop,phases):
    mask=(rows['at']>=start)&(rows['at']<stop)&np.isin(rows['phase'],phases)
    r=rows[mask]
    if len(r)<2 or not np.isfinite([start,stop]).all():
        raise ValueError('Insufficient timestamps')
    if (np.any(np.diff(r['at'])<0) or np.any(np.diff(r['tick'])<0) or
            np.any(np.diff(r['seq'])<0) or np.any(r['seq']<=0) or np.any(r['tick']<=0)):
        raise ValueError('Clock reset or invalid sample')
    new=np.nonzero(np.diff(r['tick'])>0)[0]+1
    reads=np.r_[0,new]
    fresh=reads[1:][np.diff(r['seq'][reads])>0]
    if len(fresh)<2:
        raise ValueError('No independent feedback')
    intervals=np.diff(r['at'][fresh])
    unobserved=r['tick'][-1]-r['tick'][0]-len(new)
    return dict(reads=len(r), duplicate=len(r)-1-len(new), skipped=int(unobserved),
                repeated=len(new)-len(fresh), opportunities=len(fresh),
                hz=len(fresh)*1000/(stop-start), mean=np.mean(intervals),
                p95=np.percentile(intervals,95), maximum=np.max(intervals),
                long=np.count_nonzero(intervals>=45.))


def main():
    p=ArgumentParser(description=__doc__)
    p.add_argument('session',type=Path)
    p.add_argument('sight',type=Path,nargs='+')
    p.add_argument('--skip-ms',type=float,default=950)
    p.add_argument('--duration-ms',type=float,default=11850)
    args=p.parse_args()
    data=load(args.session)
    header=True
    for path in args.sight:
        times=np.loadtxt(path,usecols=1,ndmin=1)
        start=times[0]+args.skip_ms
        stop=start+args.duration_ms
        if start<times[0] or stop>times[-1] or not np.all(np.diff(times)>0):
            raise ValueError('Invalid capture interval')
        for phases in [(1,),(2,),(3,),(4,),(1,3),(3,4)]:
            r=opportunities(data,start,stop,phases)
            if header:
                print('take','phase',*r)
                header=False
            print(path.stem,'+'.join(NAMES[i] for i in phases),*(round(v,2) for v in r.values()))


if __name__=='__main__':
    main()
