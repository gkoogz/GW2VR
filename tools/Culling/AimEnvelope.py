"""Ideal direction-only coverage using the simulator lens and measured primary ages.

Use on the 3.30 second constant-rate sweep in FASTWALK. No simulated
engine response, occlusion, translation, input delay, acceleration or
headset motion prediction. The 80 ms column is the steady-rate limit
in CameraAim, assuming at least two earlier valid samples.
"""
import csv
import math
import re
import sys
from pathlib import Path


def measure(root):
    data=(root/'trace.txt').read_text()
    vertical,horizontal=map(float,re.search(r'Camera FOV ([\d.]+) deg V, ([\d.]+) deg H',data).groups())
    with (root/'walk.csv').open(encoding='utf-8-sig') as f:
        rows={int(r['key']): r for r in csv.DictReader(f)}
    margin=horizontal/2 - math.degrees(.7328151)
    print(f'Horizontal margin per side {margin:.2f} degrees. Vertical margin per side {vertical/2-math.degrees(.6769149):.2f} degrees.')
    if margin<=0:
        raise ValueError('simulator wider than game')
    rate=360/3.30
    print(f'{rate:.2f} deg/s. Ideal maximum age without prediction {1000*margin/rate:.1f} ms')
    outside=[0,0]
    for k in range(101,113):
        r=rows[k]
        age=float(r['primary age ms'])
        t=float(r['elapsed ms'])
        if not 0<=age<=min(250,t-30) or abs(float(r['yaw']) - t*.001*rate)>2:
            raise ValueError('Invalid age or unexpected head motion')
        residual=[(age-lead)*rate*.001 for lead in (0,min(age,80))]
        for i,value in enumerate(residual):
            outside[i]+=int(value>margin)
        print('%3d %6.1f ms   lag %5.2f deg    with lead %5.2f deg'%(k,age,*residual))
    print('Horizontal margin exceeded in %d/12 poses without lead, %d/12 with ideal lead.'%tuple(outside))
    print('The initial pose used pre-walk geometry and is excluded. These are modeled angles only.')


if __name__=='__main__':
    for run in sys.argv[1:]:
        measure(Path(run))
