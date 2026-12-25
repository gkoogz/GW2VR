import re,sys,numpy as np
t=lambda l:(lambda m:int(m[1])*3600+int(m[2])*60+float(m[3]) if m else None)(re.search(r'(\d\d):(\d\d):(\d\d\.\d+)',l[:30])); hh=lambda x:'%02d:%02d:%04.1f'%(x//3600,x%3600//60,x%60)
fail=None;n=0;W=[];bg=-1e9;st=0;ok=0
for l in open(sys.argv[1],errors='ignore'):
    x=t(l)
    if x is None: continue
    b=re.sub(r'^.*?\]\s+\[\w+\s*\]\s+','',l).strip()
    if b.startswith('Guild Wars 2 is in the background.'): bg=x
    if b.startswith('Starting world orbit'): st+=1
    if b.startswith('Camera cursor not captured'):
        if fail is None: fail=x;n=0
        n+=1
    if b.startswith('Game camera responding'):
        ok+=1
        if fail is not None: W.append((x-fail,n,fail,fail-bg));fail=None
if fail is not None: W.append((x-fail,n,fail,fail-bg))
d=np.array([w[0] for w in W]); print(sys.argv[1][-22:],'starts',st,'followed',ok,'| failures in',len(W),'runs; seconds until it followed again: median %.1f, longest %.1f, over 5 s: %d, more than 2 tries in a row: %d'%(np.median(d),d.max(),(d>5).sum(),sum(w[1]>2 for w in W)))
for w in sorted(W,reverse=True)[:6]: print('   from %s, %.1f s, %d failed tries, background line %s before'%(hh(w[2]),w[0],w[1],'%.0f s'%w[3] if w[3]<1e6 else 'none'))
