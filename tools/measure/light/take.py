# Reads one exact recording: colour, depth and the true eye of each pair.
import numpy as np, os
from pathlib import Path

# Keep this in step with the simulated headset in tests/rig/Rig.cpp.
# GW2VR_TAKES lets an analyst open a read-only archive without moving it
# or sending commands to the rig which recorded it.
RIG=Path(os.environ.get('GW2VR_RIG_DIR') or
         Path(os.environ.get('LOCALAPPDATA') or Path.home())/'GW2VR'/'DeskRig')
ROOT=Path(os.environ.get('GW2VR_TAKES') or RIG/'takes')

def result_dir():
    directory=RIG/'analysis'
    directory.mkdir(parents=True, exist_ok=True)
    return str(directory)+os.sep
def quat(q):
    x,y,z,w=q
    return np.array([[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],[2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],[2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]])
class Take:
    def __init__(s,name,folder=None):
        if not name or not all(c.isascii() and (c.isalnum() or c in '-_') for c in name):
            raise ValueError('Use the recording name without a path or extension')
        base=Path(folder) if folder is not None else ROOT
        s.meta_path=base/(name+'.txt')
        s.meta=np.loadtxt(s.meta_path,ndmin=2)
        m=s.meta; s.n=len(m)
        if not s.n or m.shape[1] not in (38,52,61,73,74):
            raise ValueError(f'{name} has an incomplete or unsupported recording header')
        s.format=2 if m.shape[1]==74 else 1
        if s.format==2 and np.any(m[:,73]!=2):
            raise ValueError(f'{name} has an unsupported scene format')
        integers=m[:,[0,*range(2,10)]]
        if (not np.isfinite(m).all() or np.any(integers<0) or
                np.any(integers!=np.floor(integers)) or np.any(m[:,9]>1)):
            raise ValueError(f'{name} has incomplete pose or crop data')
        if not np.all(m[:,3:10]==m[0,3:10]) or np.any(np.diff(m[:,0])<=0):
            raise ValueError(f'{name} changed crop, resolution, pixel format or frame order')
        s.frame=m[:,0].astype(np.int64); s.ms=m[:,1]
        s.reported_scene=m[:,2].astype(np.int64)
        # Older rigs sampled "shown" during the left eye, before the right
        # eye published the pair. Recover this scene only from an adjacent
        # frame. Never guess across a missing pair, pause or end of file.
        dt=np.diff(s.ms)
        s.adjacent=(np.diff(s.frame)==1)&(dt>0)&(dt<125)
        if s.format==2:
            s.scene=s.reported_scene.copy()
        else:
            s.scene=np.full(s.n,-1,dtype=np.int64)
            s.scene[:-1]=np.where(s.adjacent,s.reported_scene[1:],-1)
        s.scene[s.scene==0]=-1
        s.scene_count=len(np.unique(s.scene[s.scene>0]))
        known=s.adjacent&(s.scene[1:]>0)&(s.scene[:-1]>0)
        s.change=np.where(known,s.scene[1:]!=s.scene[:-1],-1)
        # The old fit could be a pending import. Only the new recorder
        # binds the fit to the world actually displayed.
        s.fit=m[:,38:52] if s.format==2 else None
        s.w,s.h=int(m[0,3]),int(m[0,4]); s.x,s.y=int(m[0,5]),int(m[0,6]); s.W,s.H=int(m[0,7]),int(m[0,8]); s.bgr=m[0,9]>0
        s.head=m[:,10:16]; s.eye=m[:,16:27]; s.cam=m[:,27:38]
        # Optional columns added by the adaptive capture rig. Keep the
        # earlier 38- and 52-column recordings usable for comparisons.
        s.depth_size=s.avatar=s.observer=s.tracked=None
        s.pose=None
        if m.shape[1]>=61:
            if (np.any(m[:,52:54]<1) or np.any(m[:,52:54]!=np.floor(m[:,52:54]))
                    or not np.isin(m[:,54],[0,1]).all()):
                raise ValueError(f'{name} has invalid depth or observer metadata')
            s.depth_size=m[:,52:54].astype(int)
            s.tracked=m[:,54]!=0
            s.avatar=m[:,55:58]
            s.observer=m[:,58:61]
        if m.shape[1]>=73:
            s.pose=m[:,61:73]
        if min(s.w,s.h)<=0 or min(s.x,s.y)<0 or s.x+s.w>s.W or s.y+s.h>s.H:
            raise ValueError(f'{name} has a crop outside the source eye')
        binary=base/(name+'.bin')
        expected=s.n*2*s.h*s.w*4
        if binary.stat().st_size!=expected:
            raise ValueError(f'{name} needs {expected} bytes for {s.n} pairs. Check for an interrupted recording')
        s.raw=np.memmap(binary,np.uint8,'r',shape=(s.n,2,s.h,s.w,4))
    def rgb(s,i):
        c=np.asarray(s.raw[i,0,:,:,:3]); return c[:,:,::-1] if s.bgr else c
    def z(s,i): return np.asarray(s.raw[i,1]).view(np.float32)[:,:,0]
    # Eye pose in the game world: rows right, up, front; position.
    def world(s,i):
        e,c=s.eye[i],s.cam[i]
        f=c[3:6]; u=c[6:9]; r=np.cross(u,f)          # left handed: right = up x front
        B=np.stack([r,u,f])                          # source view axes in the world
        R=quat(e[:4])                                # eye axes in XR: x right, y up, -z front
        flip=np.diag([1,1,-1.])
        E=flip@R@flip                                # columns: eye right, up, front in source axes
        axes=E.T@B
        pos=c[:3]+(e[4:7]*[1,1,-1])@B
        return axes,pos
    def tangents(s,i): return s.eye[i][7:11]
