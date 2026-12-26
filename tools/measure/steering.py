"""Read game-camera feedback from a desk rig session alongside named turns.

Use the game control loop's time, separate from the XR submission times.
Do not add these intervals to rendering cost. All reported angles are in
degrees. A positive signed lag means the camera is behind the direction
of a fast head turn. This does not measure the physical headset.
"""
from pathlib import Path
from argparse import ArgumentParser
import numpy as np


def wrap(x):
    return (x+np.pi) % (2*np.pi)-np.pi


def load(path):
    columns = ('at inputTime stamp seq tick sample validRate yaw rate desk deskRate '
               'camera sweep packet packetYaw age filteredAge interval delay period '
               'coast secant lead horizon bound preparation allowance gain pending '
               'confirmed speed dx foreign failed lost').split()
    d = np.genfromtxt(path, delimiter=',', names=True, usecols=columns, ndmin=1)
    if (len(d)<2 or not all(np.isfinite(d[k]).all() for k in columns) or
            d['lost'].any() or (np.diff(d['at'])<0).any() or
            np.any(d['allowance'] < 0) or np.any(np.abs(d['dx'])>48)):
        raise ValueError('Invalid, incomplete or out-of-order steering samples')
    return d


def evaluate(d, start, end, minimum=180.):
    if not (0 < minimum <= 570 and np.isfinite(start) and start < end):
        raise ValueError('Invalid window or speed')
    rows = d[(d['at'] >= start) & (d['at'] < end)]
    if len(rows) < 2:
        raise ValueError('No camera updates inside this window')
    # Repeated poses can retire feedback. Do not count them again as new
    # decisions. Speed is set only on a tick which reached the controller.
    q = rows[(rows['speed']>0) & (rows['validRate']>0) & (rows['failed']==0)]
    if len(q)<2:
        raise ValueError('No independent tracked responses')
    fast = np.abs(q['rate']) >= np.radians(minimum)
    motion = q[fast]
    if len(motion)<2:
        raise ValueError('Insufficient samples above the requested speed')
    lag = np.sign(motion['rate'])
    current = motion['yaw']+motion['desk']+motion['sweep']
    age = motion['inputTime']-motion['packet']
    good = (motion['packet']>0) & (age >= 0) & (age <= 160)
    source = np.degrees(wrap(current-motion['camera']))*lag
    packet = np.degrees(wrap(current-motion['packetYaw']))*lag
    prior_bound = motion['bound']-motion['allowance']
    # There is already a short, separate predictor during calibration.
    # The main limit is zero while it runs. It never receives a reserve.
    reached = ((motion['allowance'] > 0) & (prior_bound > 0) &
               (np.abs(motion['lead']) > prior_bound+.000001))
    def median(x):
        return float(np.median(x)) if len(x) else None
    return dict(rows=len(rows), commands=np.count_nonzero(rows['dx']),
                failed=np.count_nonzero(rows['failed']), foreign=np.count_nonzero(rows['foreign']),
                unique=len(q), fast=len(motion), fresh=np.count_nonzero(good),
                extended=np.count_nonzero(reached), limit=np.count_nonzero(
                    (motion['bound']>0)&(np.abs(motion['lead'])>=motion['bound']-.00001)),
                saturated=np.count_nonzero(abs(motion['dx'])==48),
                dt=median(motion['interval']*1000), delay=median(motion['delay']),
                period=median(motion['period']*1000), age=median(motion['age']),
                prep=median(motion['preparation']*1000), horizon=median(motion['horizon']*1000),
                lead=median(np.degrees(abs(motion['lead']))),
                limit_deg=median(np.degrees(motion['bound'])),
                source=median(source), shown=median(packet[good]),
                packet95=float(np.percentile(abs(packet[good]),95)) if good.any() else None)


def main():
    ap=ArgumentParser(description=__doc__)
    ap.add_argument('steering', type=Path)
    ap.add_argument('takes', type=Path, nargs='+', help='paths of individual sight metadata .txt files')
    ap.add_argument('--speed', type=float, default=180., help='degrees per second')
    ap.add_argument('--skip-ms', type=float, default=0.)
    ap.add_argument('--duration-ms', type=float, default=np.inf)
    args=ap.parse_args()
    d=load(args.steering)
    for i,path in enumerate(args.takes):
        at=np.loadtxt(path,usecols=[1],ndmin=1)
        if len(at)<2 or (np.diff(at)<=0).any() or not args.skip_ms>=0 or not args.duration_ms>0:
            ap.error('Invalid take times or requested window')
        begin=at[0]+args.skip_ms
        result=evaluate(d,begin,min(at[-1],begin+args.duration_ms),args.speed)
        if not i:
            print('turn',*result.keys())
        print(path.stem,*(round(x,2) if isinstance(x,float) else x for x in result.values()))


if __name__=='__main__':
    main()
