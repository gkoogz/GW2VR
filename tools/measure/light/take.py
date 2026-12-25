# Reads one exact recording: colour, depth and the true eye of each pair.
import numpy as np, os
ROOT='D:/GW2VR/Claude/swarm/scratch/motion/takes/'
def quat(q):
    x,y,z,w=q
    return np.array([[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],[2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],[2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]])
class Take:
    def __init__(s,name):
        s.meta=np.atleast_2d(np.loadtxt(ROOT+name+'.txt'))
        m=s.meta; s.n=len(m)
        s.frame=m[:,0].astype(int); s.ms=m[:,1]; s.scene=m[:,2].astype(int)
        s.w,s.h=int(m[0,3]),int(m[0,4]); s.x,s.y=int(m[0,5]),int(m[0,6]); s.W,s.H=int(m[0,7]),int(m[0,8]); s.bgr=m[0,9]>0
        s.head=m[:,10:16]; s.eye=m[:,16:27]; s.cam=m[:,27:38]
        s.raw=np.memmap(ROOT+name+'.bin',np.uint8,'r').reshape(s.n,2,s.h,s.w,4)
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
