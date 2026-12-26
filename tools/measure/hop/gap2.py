# The four steps of our loop against the card span of the pair, per 5 s window of the owner's session.
import re,numpy as np
W={}
for l in open('../play-1402/p.log',errors='ignore'):
    m=re.search(r'(Stereo work|Stereo window|Frame steps|GPU parts quiet|GPU parts|Game posts) (\d+)\. (.*)',l)
    if m: W.setdefault(int(m[2]),{})[m[1]]=m[3]
N=r'(\d+(?:\.\d+)?)'; R=[]
for w in W.values():
    if not {'Stereo work','Stereo window','Frame steps','Game posts'}<=set(w): continue
    g=lambda p,k:(lambda m:float(m[1]) if m else np.nan)(re.search(p,w.get(k,'')))
    n=g('Intervals '+N,'Stereo window'); el=g('elapsed '+N,'Stereo window')
    R.append((el/n,g('begin '+N,'Frame steps'),g('prepare '+N,'Frame steps'),g('record eyes '+N,'Frame steps'),g('flush '+N,'Frame steps'),g('xrEndFrame '+N,'Frame steps'),g('mean '+N+r' peak','Stereo work'),g('sum '+N,'GPU parts quiet'),1000*g('Intervals '+N,'Game posts')/g(' in '+N,'Game posts'),g('waiting for display '+N,'Frame steps')))
R=np.array(R); R=R[np.isfinite(R).all(1)&(R[:,0]<45)]; T,B,P,E,F,S,G,Q,GP,WT=R.T
print(len(R),'windows, medians: interval %.1f = wait %.2f + begin %.1f + prepare %.1f + record %.1f (flush %.1f) + end %.1f; card span %.1f, quiet %.1f; game %.0f/s'%tuple(np.median(x) for x in(T,WT,B,P,E,F,S,G,Q,GP)))
c=lambda a,b:np.corrcoef(a,b)[0,1]
print('begin: 5/50/95%% %s'%np.percentile(B,[5,50,95]).round(1),'| correlation with end %.2f, with card span %.2f, record %.2f, interval %.2f'%(c(B,S),c(B,G),c(B,E),c(B,T)))
def fit(y,X,names):
    A=np.column_stack(X+[np.ones(len(y))]); b,*_=np.linalg.lstsq(A,y,rcond=None); e=y-A@b; se=np.sqrt(np.diag(e@e/(len(y)-A.shape[1])*np.linalg.inv(A.T@A))); print('   ',' '.join('%s %+.2f+-%.2f'%(n,v,2*s) for n,v,s in zip(names+['const'],b,se)),'R2 %.2f'%(1-e.var()/y.var()))
print('if the card had to wait for each recording, end = card span - recording after the first hand-over, and interval grows 1:1 with begin, prepare, record')
fit(T,[G,B,P+E],['span','begin','prep+record']); fit(S,[G,B,P+E],['span','begin','prep+record'])
d=np.diff; k=np.ones(len(T)-1,bool); print('neighbouring windows only:'); fit(d(T),[d(G),d(B),d(P+E)],['span','begin','prep+record']); fit(d(T),[d(G),d(B),d(P+E),d(GP)],['span','begin','prep+record','game/s'])
