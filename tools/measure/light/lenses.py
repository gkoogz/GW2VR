# lenses.py: lasting-estimates through other lenses, after 20 cm forward and after 3 degrees, against full light. Errors only, no timing. Waits whenever somebody records.
import time
src=open('D:/GW2VR/Claude/swarm/scratch/motion/limitlab.py',encoding='utf-8').read().split("for n in C:\n    R={}")[0]; exec(src)
Q='D:/GW2VR/Claude/swarm/team/QUIET'
V=[('as recorded',None),('narrow','-1.0,0.8,-1.0,0.8'),('unequal','-1.376,0.84,-1.0,1.1'),('turned 8 deg out','-1.1,0.6,-1.1,0.9,8'),('turned 8 deg in','-0.7,0.9,-1.1,0.9,-8')]
def one(n,env,rep,t):
    k=0
    while k<4: k=0 if os.path.exists(Q) else k+1; time.sleep(1)
    os.environ.update(env); run(n,0,rep,t,'1',S+'v.bin')
    for q in env: del os.environ[q]
    return load(S+'v.bin')
L={'GW2VR_COST_LIMIT':'11,1'}
for n in C:
    for nm,l in V:
        e={'GW2VR_COST_LENS':l} if l else {}; a=one(n,e,0,0); o=[]
        for wn,t,mo in(('20 cm',0,{'GW2VR_COST_MOVE':'0.2'}),('3 deg',3,{})): d=np.abs(a-one(n,{**e,**L,**mo},1,t)).max(1); o.append(f'{wn}: off {d.mean():.2f}, >8 {(d>8).mean()*100:.2f}%, >20 {(d>20).mean()*100:.2f}%')
        print(f'{n}, {nm}: '+' | '.join(o),flush=True)
