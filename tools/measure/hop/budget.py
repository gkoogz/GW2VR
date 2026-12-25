# Main's model: pictures/s = (1000-40-game work)/our pair. Where does card time freed by our eyes go? (owner's session)
from perf import *
F,G,Q,T,EY,PR=[C(k) for k in('fps','game','quiet','T','eyes','prep')]; ok=(C('over2')<45)&np.isfinite(F+G+Q)
F,G,Q=F[ok],G[ok],Q[ok]; own=F*Q; rest=1000-40-own; g=rest/G
print('windows',ok.sum(),'| our eyes %.0f ms/s, rest for the game %.0f ms/s, game %.1f pictures/s at %.1f ms'%tuple(map(np.median,(own,rest,G,g))))
print('model back on itself (circular: game work is defined as the rest): fine by construction, no proof')
o=np.argsort(Q); 
for k in np.array_split(o,5): print('  our eye %5.1f ms: pictures/s %5.1f, game/s %5.1f, our card share %4.0f ms/s, rest %4.0f ms/s, game ms per picture %5.1f'%tuple(np.median(x[k]) for x in(Q,F,G,own,rest,g)))
# local changes: neighbour windows (same place, nearly same game load), so that the place does not decide
d=lambda x:np.diff(x); dq,df,dg=d(Q),d(F),d(G); k=np.abs(dq)>.5
A=np.stack([dq[k],np.ones(k.sum())],1)
for n,y in(('our pictures/s',df),('game pictures/s',dg),('our card share ms/s',d(own))):
    b,r=np.linalg.lstsq(A,y[k],rcond=None)[:2]; e=y[k]-A@b; se=np.sqrt(e@e/(k.sum()-2)*np.linalg.inv(A.T@A)[0,0]); print('  neighbours, per ms less on our eyes: %-20s %+.2f +- %.2f (n %d)'%(n,-b[0],2*se,k.sum()))
print('  if all freed time became pictures, per ms less: %+.1f pictures/s'%np.median(F/Q))
