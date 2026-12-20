"""Verify the center of the white hot spot against the source mouse ray,
including non-coincident capture cameras, arbitrary FOV and depth clears."""
from pathlib import Path
import sys
import numpy as np
from PIL import Image
from MeasureEffects import project

def axes(front,up):
    f=front/np.linalg.norm(front)
    x=np.cross(up,f)
    x=x/np.linalg.norm(x)
    return np.array([x,np.cross(f,x),f])

def predict(row,cam,src,size):
    a=axes(src[10:13],src[13:16])
    b=axes(cam[2:5],cam[5:8])
    ray=np.r_[(src[1:3]-.5)*[2,-2]*src[5:7],1]@a
    depth=src[3]*src[4]
    eye=row.copy()
    if .08<depth and src[3]<.998:
        p=src[7:10]+ray*depth-cam[[8,1,9]]
    else:
        p=ray
        eye[14:17]=0
    local=(b@p)*[1,1,-1]
    xy,z=project(local[None,:],eye,size)
    return xy[0],z[0]

def report(path):
    path=Path(path)
    source={int(k[0]):k for k in np.loadtxt(path/'contact.tsv',ndmin=2)}
    cameras={int(k[0]):k for k in np.loadtxt(path/'camera.tsv',ndmin=2)}
    errors=[]
    for row in np.loadtxt(path/'eyes.tsv',ndmin=2):
        n,i=map(int,row[:2])
        label='%02d-%d-'%(n,i)
        if n not in source or not (path/(label+'graded.ppm')).exists():
            continue
        src=source[n]
        with Image.open(path/(label+'final.ppm')) as f:
            tip,z=predict(row,cameras[n],src,f.size)
            if z<=.08 or min(*tip,*(np.array(f.size)-tip))<4:continue
            x,y=np.rint(tip).astype(int)
            area=(int(x)-3,int(y)-3,int(x)+4,int(y)+4)
            final=np.array(f.crop(area))
        with Image.open(path/(label+'graded.ppm')) as f:
            bg=np.array(f.crop(area))
        # The nearest pixel to the hot spot must be white or within
        # one antialiasing sample of white. Do not count white scenery.
        yy,xx=np.indices((7,7))
        dist=np.hypot(xx+x-3-tip[0],yy+y-3-tip[1])
        ink=(final!=bg).any(2)&(final.min(2)>=175)
        error=float(dist[ink].min()) if ink.any() else np.inf
        errors.append(error)
        print(label[:4], 'depth %7.2f  expected (%7.2f,%7.2f)  offset %.3f px'%(src[3]*src[4],*tip,error))
    if not errors: raise ValueError('No on-screen cursor evidence')
    print(path.name,'tested',len(errors),'within nearest pixel',sum(e<.71 for e in errors),
          'max %.3f px'%max(errors))
    return all(e<.71 for e in errors)

if __name__=='__main__':
    if not all(report(p) for p in sys.argv[1:]): sys.exit(1)
