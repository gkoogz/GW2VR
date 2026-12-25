# spare.py [log] [from HH:MM:SS] [to HH:MM:SS]: the ceiling test of the spare pictures, one line per state.
# Windows of 5 s; the first after every change is left out.
import re,sys,numpy as np
from collections import OrderedDict
LOG=sys.argv[1] if len(sys.argv)>1 else r'C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2\addons\GW2VR\GW2VR.log'
a,b=(sys.argv[2:4]+['00:00:00','99'])[:2] if len(sys.argv)>3 else ('00:00:00','99')
W=OrderedDict()
def f(p,l,g=1):
    m=re.search(p,l);return float(m[g]) if m else np.nan
for l in open(LOG,errors='replace').read().replace('\0','').splitlines():
    if len(l)<30 or not a<=l[11:19]<=b: continue
    w=W.setdefault(l[11:23],{})
    if 'Spare pictures. Level' in l:
        w['level']=int(f(r'Level (\d)',l));n=f(r', (\d+) pictures:',l);w['n']=n
        w['spare']=f(r': spare (\d+)|, spare (\d+)',l) if ' spare ' in l.split('worlds')[0] else 0
        w['why']={k.strip():int(v) for k,v in re.findall(r'([a-z ]+?) (\d+),',l.split('pictures:')[1].split('worlds')[0]+',')}
        w['lost']=f(r'worlds lost (\d+)',l);w['held']=f(r'Held back (\d+) times',l);w['heldms']=f(r'times, mean (\d+(?:\.\d+)?)',l)
        m=re.search(r'full / spare pictures (\d+) (\d+) (\d+) (\d+) / (\d+) (\d+) (\d+) (\d+)',l);w['moments']=[int(x) for x in m.groups()]
        m=re.search(r'Shadow draws in a full picture (\d+) to (\d+) over (\d+)',l);w['shadow']=[int(x) for x in m.groups()]
        w['queries']=f(r'occlusion (\d+)',l)+f(r'occlusion predicates (\d+)',l)
    elif re.search(r'\] +Card \d+\.',l):
        w['game']=f(r'the game (\d+) ms',l);w['eyes']=f(r'eyes (\d+)',l);w['none']=f(r'neither (-?\d+)',l);w['gone']=f(r'Not measured (\d+)',l)
        m=re.search(r'Taken as a world (\d+) at (\d+(?:\.\d+)?), full (\d+) at (\d+(?:\.\d+)?), spared (\d+) at (\d+(?:\.\d+)?)',l)
        if m: w['card']=[float(x) for x in m.groups()]
        w['parts']=[f(k+r' (\d+(?:\.\d+)?)',l) for k in ('shadows and solid','light and effects','finishing','interface')]
    elif 'Stereo window' in l: w['pairs']=f(r'Intervals (\d+)',l);w['fresh']=f(r'fresh (\d+)',l);w['sec']=f(r'elapsed (\d+(?:\.\d+)?)',l)/1000;w['age']=f(r'World age mean (\d+(?:\.\d+)?)',l)
    elif 'Stereo work' in l: w['eye']=f(r'spans \d+, mean (\d+(?:\.\d+)?)',l)
    elif 'Game posts' in l: w['posts']=f(r'Intervals (\d+)',l);w['psec']=f(r'in (\d+(?:\.\d+)?) ms',l)/1000;w['longest']=f(r'Longest (\d+(?:\.\d+)?)',l)
    elif 'Scene pipeline' in l: w['armed']=f(r'armed (\d+)',l);w['pub']=f(r'published (\d+)',l);w['draw']=f(r'ms draw (\d+(?:\.\d+)?)',l)
    elif 'Player cadence' in l: w['poses']=f(r'changes \d+/(\d+)',l)
rows=[(t,w) for t,w in W.items() if 'level' in w and 'pairs' in w and 'posts' in w]
runs=[];last=None
for t,w in rows:
    k=(w['level'],w['held']>0)
    if k!=last: runs.append([k,t,t,[]]);last=k;continue      # the window of the change itself
    runs[-1][3].append(w);runs[-1][2]=t
def med(ws,g):
    v=[g(w) for w in ws];v=[x for x in v if x==x];return float(np.median(v)) if v else float('nan')
print('state      from-to            win | headset/s game/s world/s poses/s age ms | spare% lost | card ms per s: game eyes none (not measured) | card ms per picture: world full spared | eye ms | issue ms | longest gap')
for k,t0,t1,ws in runs:
    if not ws: continue
    c=lambda i:med(ws,lambda w:w.get('card',[np.nan]*6)[i] or np.nan)
    print('L%d %-6s %s-%s %3d | %6.1f %8.1f %6.1f %7.1f %6.0f | %5.0f %4d | %5.0f %5.0f %5.0f (%4.0f) | %6.2f %6.2f %6.2f | %5.2f | %5.2f | %4.0f'%(k[0],'cap' if k[1] else '',t0[:8],t1[:8],len(ws),
        med(ws,lambda w:w['pairs']/w['sec']),med(ws,lambda w:w['posts']/w['psec']),med(ws,lambda w:w['fresh']/w['sec']),med(ws,lambda w:w.get('poses',np.nan)/w['sec']),med(ws,lambda w:w['age']),
        100*sum(w['spare'] for w in ws)/max(1,sum(w['n'] for w in ws)),sum(w['lost'] for w in ws),
        med(ws,lambda w:w.get('game',np.nan)),med(ws,lambda w:w.get('eyes',np.nan)),med(ws,lambda w:w.get('none',np.nan)),med(ws,lambda w:w.get('gone',np.nan)),
        c(1),c(3),c(5),med(ws,lambda w:w.get('eye',np.nan)),med(ws,lambda w:w.get('draw',np.nan)),med(ws,lambda w:w['longest'])))
print('\nwhy a picture was not spared, moments (full / spare), shadow draws in full pictures, queries of the game:')
for k,t0,t1,ws in runs:
    if not ws: continue
    why={}
    for w in ws:
        for a_,n in w['why'].items(): why[a_]=why.get(a_,0)+n
    sh=[w['shadow'] for w in ws if w['shadow'][2]]
    print('L%d %-4s %s'%(k[0],'cap' if k[1] else '',t0[:8]),why,np.sum([w['moments'] for w in ws],0).tolist(),'shadow %s..%s'%(min(s[0] for s in sh),max(s[1] for s in sh)) if sh else '','queries %d'%sum(w['queries'] for w in ws),
          'held %.1f ms'%med(ws,lambda w:w['heldms']) if k[1] else '','parts (depth, light, finish, interface)',[round(med(ws,lambda w:w.get('parts',[np.nan]*4)[i]),2) for i in range(4)])
