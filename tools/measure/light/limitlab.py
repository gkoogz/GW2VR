# limitlab.py: today's later pair (keep-picture off): limit of the half-size estimates as now or loose and strip-estimates, ms (both eyes) and error against full light, at several turns.
import sys,os
src=open('D:/GW2VR/Claude/swarm/scratch/motion/keeplab.py',encoding='utf-8').read().split("load=lambda")[0]
src=src.replace("if os.path.exists('D:/GW2VR/Claude/swarm/team/QUIET'): sys.exit('QUIET is set, not started')",""); os.environ.setdefault('LAB','D:/GW2VR/Claude/swarm/out/panes/l/LightingCost.exe'); exec(src)
load=lambda f:np.fromfile(f,np.uint8).reshape(-1,4)[:,:3].astype(np.int16)
W=[('now',{}),('loose',{'GW2VR_COST_LIMIT':'11,1'}),('strip',{'GW2VR_SWITCH_ON':'strip-estimates'})] # a limit of L acts as "now" beyond L and as "loose" below it
T=[(f'forward {m*100:g} cm',0,{'GW2VR_COST_MOVE':str(m)}) for m in(.1,.2,.4)]+[('turned 1',1,{}),('turned 3',3,{}),('turned 6',6,{})]
def go(n,env,*a):
    os.environ.update(env); r=run(n,0,1,*a)
    for k in env: del os.environ[k]
    return r
def picture(n,nm,d,a,b):
    w=int(len(d)**.5); dd=d.reshape(w,w); q=(dd>8)[:w//100*100,:w//100*100].reshape(w//100,100,w//100,100).sum((1,3)); y,x=np.unravel_index(q.argmax(),q.shape); y=min(max(0,y*100-150),w-400); x=min(max(0,x*100-150),w-400)
    c=lambda p:p.reshape(w,w,3)[y:y+400,x:x+400].astype(np.uint8); g=lambda p:np.clip(p*8,0,255).astype(np.uint8); whole=np.asarray(Image.fromarray(g(dd)).resize((400,400),Image.BOX))
    Image.fromarray(np.concatenate([np.repeat(whole[...,None],3,2),c(a),c(b),np.repeat(g(dd[y:y+400,x:x+400])[...,None],3,2)],1)).save(f'{S}limit-{n}-{nm}.png')
for n in C:
    R={}
    for rep in range(5):
        for wn,t,mo in T:
            for nm,env in W: R.setdefault((nm,wn),[]).append(np.median(go(n,{**env,**mo},t)))
    run(n,0,0,0,'1',S+'f0.bin'); a=load(S+'f0.bin')
    zd=np.fromfile(f'{C[n][0]}/{C[n][1]:02d}-0-native-depth.f32',np.float32); m_=np.where(zd>0,.08/np.maximum(zd,1e-9),1e9); B=[('under 3 m',m_<3),('3-10 m',(m_>=3)&(m_<10)),('10-40 m',(m_>=10)&(m_<40)),('beyond',(m_>=40)&(m_<1e8))]
    print(n+' share of the eye: '+', '.join(f'{k} {v.mean()*100:.0f}%' for k,v in B))
    for wn,t,mo in T:
        o=[]
        for nm,env in W:
            go(n,{**env,**mo},t,'1',S+'f1.bin'); d=np.abs(a-load(S+'f1.bin')).max(1); r=R[nm,wn]
            o.append(f'{nm} {np.median(r):.2f} ({min(r):.2f}-{max(r):.2f}) off {d.mean():.2f}, >8 {(d>8).mean()*100:.2f}%, >20 {(d>20).mean()*100:.2f}%; over 8 by distance '+'/'.join(f'{(d[v]>8).mean()*100:.1f}' if v.any() else '-' for k,v in B))
            if nm!='now' and mo.get('GW2VR_COST_MOVE')=='0.2': picture(n,nm,d,a,load(S+'f1.bin'))
        print(f'{n} {wn}: '+' | '.join(o),flush=True)
