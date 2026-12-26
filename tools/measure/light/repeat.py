# repeat.py [pictures]: with exact earlier pictures. Times and errors of today, kept estimates, kept picture; what the fine texture costs. "pictures": errors only, no timing, and the old place in Lion's Arch.
src=open('D:/GW2VR/Claude/swarm/scratch/motion/limitlab.py',encoding='utf-8').read().split("for n in C:\n    R={}")[0]; exec(src)
quick='pictures' in sys.argv
if quick: # beside the game: every single run waits until nobody records
    import time; plain=run; Q='D:/GW2VR/Claude/swarm/team/QUIET'
    def run(*a):
        n=0
        while n<4: n=0 if os.path.exists(Q) else n+1; time.sleep(2 if n<4 else 0)
        return plain(*a)
def one(n,env,rep,t=0,k='8',dump=None):
    os.environ.update(env); r=run(n,0,rep,t,k,dump)
    for q in env: del os.environ[q]
    return r
L={'GW2VR_COST_LIMIT':'11,1'}; K={**L,'GW2VR_SWITCH_ON':'keep-picture'}; W=(('now',{}),('lasting',L),('kept picture',K)); P=[('20 cm',0,{'GW2VR_COST_MOVE':'0.2'}),('40 cm',0,{'GW2VR_COST_MOVE':'0.4'}),('80 cm',0,{'GW2VR_COST_MOVE':'0.8'}),('1 deg',1,{}),('3 deg',3,{}),('6 deg',6,{})]
f=lambda v:f'{np.median(v):.2f} ({min(v):.2f}-{max(v):.2f}) ms, ' if v else ''
off=lambda d:f'off {d.mean():.2f}, >8 {(d>8).mean()*100:.2f}%, >20 {(d>20).mean()*100:.2f}%'
for n in C:
    R={}
    if not quick:
        for rep in range(5):
            for nm,e in(('with',{}),('without',{'GW2VR_COST_NOFINE':'1'})): R.setdefault(nm,[]).append(np.median(one(n,e,1)))
            for wn,t,mo in P:
                for nm,e in W: R.setdefault((wn,nm),[]).append(np.median(one(n,{**e,**mo},1,t)))
        print(f'{n}: later pair, head still, both eyes: with fine texture {f(R["with"])}without {f(R["without"])}')
    run(n,0,0,0,'1',S+'f0.bin'); a=load(S+'f0.bin'); print(n)
    for wn,t,mo in P:
        o=[]
        for nm,e in W: one(n,{**e,**mo},1,t,'1',S+'f1.bin'); d=np.abs(a-load(S+'f1.bin')).max(1); o.append(f'{nm} {f(R.get((wn,nm)))}{off(d)}')
        print(f'   {wn}: '+' | '.join(o),flush=True)
    if quick:
        ims=[]
        for e in({'GW2VR_COST_ROUGH':'1'},{}): one(n,{**K,**e},1,3,'1',S+'f1.bin'); ims.append(load(S+'f1.bin'))
        w=int(len(a)**.5); z=np.fromfile(f'{C[n][0]}/{C[n][1]:02d}-0-native-depth.f32',np.float32).reshape(w,w); zz=np.maximum(z,1e-6); edge=maximum_filter(zz,3)/minimum_filter(zz,3)>1.04
        d=[np.abs(a-b).max(1).reshape(w,w) for b in ims]; q=((d[0]>8)&~edge)[:w//100*100,:w//100*100].reshape(w//100,100,w//100,100).sum((1,3)); y,x=np.unravel_index(q.argmax(),q.shape); y=max(0,min(w-400,y*100-150)); x=max(0,min(w-400,x*100-150)); c=lambda p:p.reshape(w,w,3)[y:y+400,x:x+400].astype(np.uint8)
        print(f'   the old worst place at 3 deg, x {x} y {y}: over 8 at {(d[0][y:y+400,x:x+400]>8).mean()*100:.1f}% before, {(d[1][y:y+400,x:x+400]>8).mean()*100:.1f}% with exact pictures',flush=True); Image.fromarray(np.concatenate([c(a),c(ims[0]),c(ims[1])],1)).save(f'{S}place-{n}.png')
