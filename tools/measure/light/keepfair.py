# keepfair.py [turns]: today's later pair at the same head turns as the kept one, ms and error against full light.
import sys,os; T=[float(x) for x in (sys.argv[1] if len(sys.argv)>1 else '0,1,2,3,6').split(',')]
src=open('D:/GW2VR/Claude/swarm/scratch/motion/keeplab.py',encoding='utf-8').read().split("load=lambda")[0]; exec(src)
load=lambda f:np.fromfile(f,np.uint8).reshape(-1,4)[:,:3].astype(np.int16)
for n in C:
    R={}
    for rep in range(6):
        if os.path.exists('D:/GW2VR/Claude/swarm/team/QUIET'): sys.exit('QUIET')
        for t in T:
            for on in (0,1): R.setdefault((on,t),[]).append(np.median(run(n,on,1,t)))
    run(n,0,0,0,'1',S+'f0.bin'); a=load(S+'f0.bin')
    for t in T:
        e=[]
        for on in (0,1): run(n,on,1,t,'1',S+'f1.bin'); d=np.abs(a-load(S+'f1.bin')).max(1); e.append(f'{d.mean():.2f}, over 8 {(d>8).mean()*100:.2f}%')
        o,k=R[0,t],R[1,t]; print(f'{n} turned {t:g}: now {np.median(o):.2f} ({min(o):.2f}-{max(o):.2f}) kept {np.median(k):.2f} ({min(k):.2f}-{max(k):.2f}) saves {np.median(np.array(o)-k):.2f} ms | off from full light: now {e[0]} | kept {e[1]}',flush=True)
