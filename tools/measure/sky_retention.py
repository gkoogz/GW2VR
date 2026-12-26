"""Check remembered sky against an earlier native view of the same directions.

For a small rect in the later left eye, require sky at the earlier native
sample, empty depth in the later eye and no current native ray there. Ignore
camera translation at infinity. Compare relative feature retention, not
exposure calibration. Clouds and occluders can move between captures.
"""
import argparse
from pathlib import Path
import numpy as np
from sky_edges import directions, read_image


def basis(camera):
    front, up = camera[2:5], camera[5:8]
    m = np.array((np.cross(up,front),up,-front))
    if not np.allclose(m@m.T, np.eye(3), atol=.002):
        raise ValueError('Invalid sky camera')
    return m


def project(rays, axes, lens, width, height):
    p = rays@axes.T
    z = -p[:,2]
    # Stay clear of bilinear sample footprints on both edges.
    coords = p[:,:2] / (np.maximum(z[:,None],1.e-6)*lens)
    x, y = ((coords*(.5,-.5)+.5)*(width,height)).T
    valid = (z>0) & (x>=1.) & (x<width-1) & (y>=1.) & (y<height-1)
    return x,y,valid


def gather(path, eye, rect):
    if not all((root/'complete').is_file() for root in (path,eye)):
        raise ValueError('Need two complete geometry pairs')
    def meta(root):
        v = np.loadtxt(root/'eyes.tsv',ndmin=2)[0]
        c = np.loadtxt(root/'camera.tsv').ravel()
        if len(c)<11 or len(v)<21 or np.any(v[:2]!=0) or not np.isfinite(v).all():
            raise ValueError('Need a timed left eye')
        return v, c[-1], basis(c)
    a, t, first = meta(path)
    b, u, second = meta(eye)
    if not 0 < u-t < 240000:
        raise ValueError('Take the reference first, on the same map within four minutes')
    def buf(p, dims):
        return np.fromfile(p, np.float32).reshape(dims)
    bg = read_image(path/'00-0-world.ppm')
    h0, w0 = bg.shape[:2]
    if (w0,h0) != tuple(a[3:5]):
        raise ValueError('Native reference dimensions do not match')
    depth = buf(path/'00-0-depth.f32', (h0,w0))
    effects = buf(path/'00-0-effect-depth.f32', (h0,w0))
    final = read_image(eye/'00-0-final.ppm')
    h,w = final.shape[:2]
    empty = buf(eye/'00-0-native-depth.f32', (h,w))==0
    x0,y0,x1,y1 = rect
    if not (0<=x0<x1<=w and 0<=y0<y1<=h) or (x1-x0)*(y1-y0)>1048576:
        raise ValueError('Check crop bounds, up to 1 megapixel')
    y,x = np.nonzero(empty[y0:y1,x0:x1])
    x+=x0
    y+=y0
    rays,outside = directions(b,second,w,h,x+.5,y+.5)
    sx,sy,valid = project(rays,first,a[6:8],w0,h0)
    keep = valid & outside & (rays[:,1]>0)
    x,y,sx,sy = x[keep],y[keep],sx[keep],sy[keep]
    ix,iy = sx.astype(int),sy.astype(int)
    clear = (depth[iy,ix]>=.998) & (depth[iy,ix]<=1.01) & (effects[iy,ix]==1.)
    if clear.sum()<100:
        raise ValueError('Insufficient clear sky in common')
    return final,(y[clear],x[clear]),bg[iy[clear],ix[clear]]


def score(source, observed):
    weights = (.2126,.7152,.0722)
    a, b = source@weights, observed@weights
    tips = a>160
    dark = a<45
    if tips.sum()<20 or dark.sum()<100:
        raise ValueError('Select a bright shape and some dark sky around it')
    return (int((b[tips]>120).sum()),int(tips.sum()),
            int((b[dark]>55).sum()),int(dark.sum()),
            float(np.percentile(np.abs(a[dark]-b[dark]),95)))


def report(ref, later, rect, replay):
    final, where, native = gather(ref,later,rect)
    for item in [None]+replay:
        img = read_image(item) if item else final
        if img.shape != final.shape:
            raise ValueError('Replay dimensions do not match')
        print(item.name if item else 'captured', '%d/%d retained, %d/%d spill, p95 %.1f codes'%
              score(native,img[where]))


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference',type=Path)
    parser.add_argument('later',type=Path)
    parser.add_argument('--rect',nargs=4,type=int,required=True,metavar=('X0','Y0','X1','Y1'))
    parser.add_argument('--replay',type=Path,nargs='*',default=[])
    args=parser.parse_args()
    report(args.reference,args.later,args.rect,args.replay)
