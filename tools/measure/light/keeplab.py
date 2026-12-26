# keeplab.py scenes [turns]: the kept picture on recorded scenes. ms of a first and a later pair, and how far a later pair is from full light, split into outlines and surfaces.
import subprocess,os,sys,numpy as np
from PIL import Image
from scipy.ndimage import maximum_filter,minimum_filter
if os.path.exists('D:/GW2VR/Claude/swarm/team/QUIET'): sys.exit('QUIET is set, not started')
A='D:/GW2VR/Claude/swarm/scratch/capture/cost/'; C={'lionsarch-turn':(A+'turn10',8),'jungle':(A+'jungle',8),'gate-night':('D:/GW2VR/Review49/lunch29/GateE/eyes/series/05',8),'lionsarch-dragon':(A+'dragon',10)}
S='<LOCAL-FOLDER>'; E=os.environ.get('LAB','D:/GW2VR/Claude/swarm/out/panes/k/LightingCost.exe'); low=lambda v:sorted(v)[len(v)//4] if v else 9e9
def run(n,on,rep,turn=0,k='8',dump=None):
    d,p=C[n]; e=dict(os.environ)
    if on: e['GW2VR_SWITCH_ON']='keep-picture'
    if rep: e['GW2VR_COST_REPEAT']='1'
    if turn: e['GW2VR_COST_TURN']=str(turn)
    if dump: e.update(GW2VR_COST_HASH='1',GW2VR_COST_DUMP=dump)
    q=subprocess.run([E,'--gpu',k,str(p)],cwd=d,env=e,capture_output=True,text=True,timeout=60)
    if q.returncode: print(n,on,turn,q.stderr[-200:]); return []
    return [sum(map(float,l.split(',')[5:7])) for l in q.stdout.splitlines()[1:]]
load=lambda f:np.fromfile(f,np.uint8).reshape(-1,4)[:,:3].astype(np.int16)
T=[float(x) for x in sys.argv[2].split(',')] if len(sys.argv)>2 else [0,1,3,6]
for n in sys.argv[1].split(','):
    R={}
    for rep in range(6):
        if os.path.exists('D:/GW2VR/Claude/swarm/team/QUIET'): sys.exit('QUIET is set, stopped')
        for key in [(0,0,0),(0,1,0),(1,0,0)]+[(1,1,t) for t in T]: R.setdefault(key,[]); R[key].append(run(n,*key))
    def say(key):
        runs=[r for r in R[key] if r]; m=[np.median(r) for r in runs]; a=np.concatenate(runs)
        return f'median {np.median(m):.2f} | six runs {min(m):.2f} to {max(m):.2f} | single pairs, middle half {np.percentile(a,25):.2f} to {np.percentile(a,75):.2f}, all {a.min():.2f} to {a.max():.2f} ({len(a)})'
    print(n+', light of both eyes, ms',flush=True)
    for name,key in [('now, first',(0,0,0)),('now, later',(0,1,0)),('kept, first',(1,0,0))]+[(f'kept, later, turned {t:g}',(1,1,t)) for t in T]: print(f'   {name:<24}{say(key)}',flush=True)
    run(n,0,1,0,'1',S+'k0.bin'); a=load(S+'k0.bin'); w=int(len(a)**.5); z=np.fromfile(f'{C[n][0]}/{C[n][1]:02d}-0-native-depth.f32',np.float32).reshape(w,w); zz=np.maximum(z,1e-6); edge=(maximum_filter(zz,3)/minimum_filter(zz,3)>1.04)
    for t in T:
        run(n,1,1,t,'1',S+'k1.bin'); b=load(S+'k1.bin'); d=np.abs(a-b).max(1).reshape(w,w); same=(d==0).mean()
        print(f'   turned {t:g}: identical {same*100:.0f}% | surfaces off by {d[~edge].mean():.2f}, over 8 {(d[~edge]>8).mean()*100:.2f}%, over 20 {(d[~edge]>20).mean()*100:.2f}% | outlines ({edge.mean()*100:.0f}%) {d[edge].mean():.2f}, over 8 {(d[edge]>8).mean()*100:.1f}%',flush=True)
        os.environ['GW2VR_KEEP_WHY']='1'; run(n,1,1,t,'1',S+'k2.bin'); del os.environ['GW2VR_KEEP_WHY']; y=load(S+'k2.bin').reshape(w,w,3); m=(y[...,2]==255)&(y[...,1]==0); lin=(y[...,0]/255.); lin=np.where(lin<=.04045,lin/12.92,((lin+.055)/1.055)**2.4); why=np.where(m,np.round(lin*8),0).astype(int)
        print('      lit anew '+f'{m.mean()*100:.1f}%: '+', '.join(f'{nm} {(why==k).mean()*100:.2f}%' for k,nm in((1,'filled gaps'),(2,'figures'),(3,'came into view'),(4,'outline or hidden then'),(5,'other material')))+f' | of the pixels over 8: {((d>8)&edge).sum()/max(1,(d>8).sum())*100:.0f}% on outlines, brightness of the rest {np.median(a.max(1).reshape(w,w)[(d>8)&~edge]) if ((d>8)&~edge).any() else 0:.0f} against {np.median(a.max(1)):.0f} on average',flush=True)
        if t==T[-1] or t==3:
            B=((d>8)&~edge)[:w//100*100,:w//100*100].reshape(w//100,100,w//100,100).sum((1,3)); j,i=np.unravel_index(B.argmax(),B.shape); y=max(0,min(w-400,j*100-150)); x=max(0,min(w-400,i*100-150)); c=lambda m:m.reshape(w,w,3)[y:y+400,x:x+400].astype(np.uint8); g=lambda m:np.repeat(np.clip(m*8,0,255).astype(np.uint8)[...,None],3,2)
            Image.fromarray(np.concatenate([np.asarray(Image.fromarray(g(d)).resize((400,400),Image.BOX)),c(a),c(b),g(d[y:y+400,x:x+400])],1)).save(f'{S}keep-{n}-{t:g}.png')
