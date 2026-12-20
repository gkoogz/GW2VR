"""Analyse the same visible surfaces after camera motion by projecting eye depth
through both source cameras. Separate occlusion, sampling, grading and light changes."""
import sys
from pathlib import Path
import numpy as np
from PIL import Image
from scipy.ndimage import map_coordinates,minimum_filter,maximum_filter
from MeasureEffects import project

def axes(front,up):
    f=front/np.linalg.norm(front)
    x=np.cross(up,f)
    x=x/np.linalg.norm(x)
    return np.array([x,np.cross(f,x),f])

class Arc:
    def __init__(self,p):
        self.path=Path(p)
        self.rows={int(k[0]):k for k in np.loadtxt(self.path/'eyes.tsv',ndmin=2) if not k[1]}
        self.cameras={int(k[0]):k for k in np.loadtxt(self.path/'camera.tsv',ndmin=2)}
        self.ids=sorted(self.rows)
        self.size=Image.open(self.path/('%02d-0-final.ppm'%self.ids[0])).size
    def z(self,n,layer='native-depth'):
        return np.fromfile(self.path/('%02d-0-%s.f32'%(n,layer)),np.float32).reshape(self.size[::-1])
    def rgb(self,n,layer):
        return np.array(Image.open(self.path/('%02d-0-%s.ppm'%(n,layer))),np.float32)
    def seed(self,n,stride=3,layer='native-depth'):
        z=self.z(n,layer)
        # Discard discontinuities next to an edge or very oblique samples.
        stable=(z>0)&(maximum_filter(z,3)-minimum_filter(z,3)<.03*z)
        self.y,self.x=np.where(stable[::stride,::stride])
        self.y*=stride;self.x*=stride
        row=self.rows[n]
        xy=(np.c_[self.x,self.y]+.5)/self.size*(row[[18,19]]-row[[17,20]])+row[[17,20]]
        local=np.c_[xy,-np.ones(len(xy))]
        q=row[10:13]
        p=(local+2*np.cross(q,np.cross(q,local)+row[13]*local))*(.08/z[self.y,self.x,None])+row[14:17]
        c=self.cameras[n]
        self.pts=(p*[1,1,-1])@axes(c[2:5],c[5:8])+c[[8,1,9]]
        self.z0=.08/z[self.y,self.x]
    def lookup(self,k,layer='native-depth'):
        c=self.cameras[k]
        local=((self.pts-c[[8,1,9]])@axes(c[2:5],c[5:8]).T)*[1,1,-1]
        px,metres=project(local,self.rows[k],self.size)
        good=((px>1)&(px<np.array(self.size)-2)).all(1)&(metres>.08)
        at=px[:,::-1].T
        z=self.z(k,layer)
        sample=map_coordinates(z,at,order=1)
        good&=(np.abs(metres*sample-.08)<.08*.002)
        good&=(map_coordinates(maximum_filter(z,3)-minimum_filter(z,3),at,order=0)<.03*sample)
        return at,good
    def difference(self,a,b,stride=3,comparisons=()):
        self.seed(a,stride)
        at,valid=self.lookup(b)
        requested=('native','recovered','refracted','fx','composed','graded')+tuple('recheck-'+k for k in comparisons)
        stages=[s for s in requested if (self.path/('%02d-0-%s.ppm'%(a,s))).exists() and (self.path/('%02d-0-%s.ppm'%(b,s))).exists()]
        if 'native' not in stages or any('recheck-'+k not in stages for k in comparisons):
            raise FileNotFoundError('Missing matching native or replay observations for %d, %d'%(a,b))
        samples={}
        gradient={}
        for s in stages:
            u=self.rgb(a,s)
            v=self.rgb(b,s)
            va=u[self.y,self.x]
            vb=np.stack([map_coordinates(vc,at,order=1) for vc in v.transpose(2,0,1)],1)
            samples[s]=(va,vb)
            gradient[s]=np.max((maximum_filter(u,(3,3,1))-minimum_filter(u,(3,3,1)))[self.y,self.x],axis=1)
        error={k:np.abs(x-y).max(1) for k,(x,y) in samples.items()}
        still=valid & (error[stages[0]]<6) & (gradient[stages[0]]<=16)
        quiet=valid & (gradient[stages[0]]<=16)
        print(a,b,len(self.pts),'visible %d  quiet %d  stable %d'%(sum(valid),sum(quiet),sum(still)))
        for typ,sample in [('all',valid),('smooth',quiet),('matching',still)]:
            print(typ,end=' ')
            for s in stages:
                d=error[s][sample]
                if d.size:print(s+' %.2f/%d/%.2f%%'%(d.mean(),np.percentile(d,95),100*np.mean(d>=16)),end=' ')
            print()
        return valid,still,error,gradient,samples

if __name__=='__main__':
    arc=Arc(sys.argv[1])
    for a,b in [(0,1),(0,2),(0,8),(0,14),(12,14)]:
        if a in arc.ids and b in arc.ids:arc.difference(a,b,comparisons=sys.argv[2:])
