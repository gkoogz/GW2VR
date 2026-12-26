"""Find lost surfaces after moving the previous eye into the next eye.

The overlap number in player logs is geometric coverage at a fixed distance.
Here each point has its measured depth. Surfaces outside the game camera may
be supplied from history. A missing surface is a candidate for inspection.
"""
import argparse
from collections import defaultdict
import math
import numpy as np
from take import Take


def usable(t, i):
    return (0 <= i < t.n-1 and t.frame[i+1] == t.frame[i]+1
            and 0 < t.ms[i+1]-t.ms[i] < 125)


def unproject(t, i, stride=10, margin=2):
    z = t.z(i)
    yy, xx = np.mgrid[margin:t.h-margin:stride, margin:t.w-margin:stride]
    y, x = yy.ravel(), xx.ravel()
    depth = z[y,x].astype(float)
    valid = (depth > .08/200) & (depth < .08/.35)
    # Reject silhouettes, sharp depth edges and isolated pixels. Distances
    # use reversed-Z with the same near plane as the eye renderer.
    for dy, dx in [(-2,0), (2,0), (0,-2), (0,2)]:
        valid &= np.abs(z[y+dy,x+dx]-depth) < .025*depth
    y,x = y[valid],x[valid]
    l,r,d,u = t.tangents(i)
    rays = np.column_stack((l+(r-l)*(x+t.x+.5)/t.W, u+(d-u)*(y+t.y+.5)/t.H, np.ones(len(x))))
    basis, pos = t.world(i)
    return pos+(rays*(.08/depth[valid])[:,None])@basis


def inspect(t, j, world):
    # Where would this exact point be in the new eye?
    basis, pos = t.world(j)
    p = (world-pos)@basis.T
    z = p[:,2]
    l,r,d,u = t.tangents(j)
    xy = p[:,:2]/np.maximum(.001,z[:,None])
    x = np.floor((xy[:,0]-l)*t.W/(r-l)-t.x).astype(int)
    y = np.floor((xy[:,1]-u)*t.H/(d-u)-t.y).astype(int)
    in_view = (z>.35)&(x>=2)&(y>=2)&(x<t.w-2)&(y<t.h-2)
    x,y,z = x[in_view],y[in_view],z[in_view]
    # Count a loss only if *all* neighbours are farther away. New foreground
    # objects and ordinary disocclusion in a head turn cannot win this test.
    buf = t.z(j)
    near = np.zeros(len(z),np.float32)
    match = np.zeros(len(z),bool)
    tolerance = np.maximum(.08,.035*z)
    lo,hi = .08/(z+tolerance), .08/(z-tolerance)
    for dy in (-2,-1,0,1,2):
        for dx in (-2,-1,0,1,2):
            sample = buf[y+dy,x+dx]
            np.maximum(near,sample,out=near)
            match |= (sample >= lo)&(sample <= hi)
    # Use the source camera for the world shown in this pair. A mouse
    # movement or a newer game report does not move that source image.
    c = t.cam[j]
    f,up = c[3:6],c[6:9]
    q = (world[in_view]-c[:3])@np.stack((np.cross(up,f),up,f)).T
    v = np.tan(.5*c[9])
    outside = (q[:,2] <= 0)|(np.abs(q[:,0])>q[:,2]*v*c[10])|(np.abs(q[:,1])>q[:,2]*v)
    centre = np.max(np.abs(xy[in_view]),axis=1)<=math.tan(math.radians(20))
    known = np.isfinite(near)&(near<=1)&(near>=0)
    return in_view,dict(x=x,y=y,centre=centre,outside=outside,known=known,
                        absent=known&(near<lo),sky=known&(near<=1e-7),match=match)


def compare(t,i,stride=10):
    if not usable(t,i):
        raise ValueError('Need consecutive eye pairs within 125 ms')
    points = unproject(t,i,stride)
    visible, values = inspect(t,i+1,points)
    # A previously visible surface disappearing for one pair, then returning
    # to exactly that world point, is stronger evidence than a two-frame loss.
    checked = np.zeros(len(values['absent']),bool)
    blink = checked.copy()
    if usable(t,i+1) and values['absent'].any():
        indices = np.flatnonzero(values['absent'])
        keep, later = inspect(t,i+2,points[visible][indices])
        checked[indices[keep]] = later['known']
        blink[indices[keep]] = later['match']&later['known']
    values.update(checked=checked,blink=blink)
    return values


def summary(t,stride=10):
    groups = defaultdict(lambda: np.zeros(5,dtype=np.int64))
    worst = []
    for i in range(t.n-1):
        if not usable(t,i):
            continue
        v = compare(t,i,stride)
        changed = {-1:'unknown', 0:'held', 1:'new'}[t.change[i]]
        for centre in (False,True):
            for outside in (False,True):
                mask = v['known']&(v['centre']==centre)&(v['outside']==outside)
                if mask.any():
                    groups[changed,centre,outside] += [int((v[k]&mask).sum()) for k in
                                                      ('known','absent','sky','checked','blink')]
        n = int(v['known'].sum())
        if n:
            worst.append((100*v['absent'].sum()/n,i+1,n))
    return groups,sorted(worst, reverse=True)


def report(t,stride):
    groups,worst = summary(t,stride)
    print('  scene   eye       GW camera    samples   farther   empty   checked   returned')
    for (kind,centre,outside),(n,lost,sky,checked,blink) in sorted(groups.items()):
        print(f'  {kind:6}  {"centre" if centre else "outer":7}   {"outside" if outside else "inside":8}  '
              f'{n:9}   {100*lost/n:6.3f}% {100*sky/n:6.3f}% {checked:8} {blink:9}')
    print(f'  {len(worst)} usable steps of {t.n-1}. Worst losses by destination frame')
    print('  '+', '.join(f'{t.frame[i]} ({p:.2f}% of {n})' for p,i,n in worst[:5]))
    return groups


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('takes',nargs='+')
    parser.add_argument('--stride',type=int,default=10)
    args=parser.parse_args()
    if args.stride<1:
        parser.error('Use a positive stride')
    for name in args.takes:
        print(name)
        report(Take(name),args.stride)
    print('Only the recorded crop was measured. Check changes in actors, foliage, deformation and LOD by eye.')
