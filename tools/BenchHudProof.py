"""HUD equality on live inputs. A proof can never earn a performance verdict."""
from pathlib import Path
import re
from BenchLab import plain, sha
from BenchEvidence import diagnostic
from MotionTiming import read
from SessionEvidence import RIGS, starts, source_sizes

FLAGS = 'Scaled Mask Windows Names Resume Compass Letters History'.split()
COUNTERS = ('Issued Done Failed InkBad CellBad ProofBad ' + ' '.join(FLAGS) +
            ' Active InkSeen CellsSeen ProofSeen InkNonzero Witness Skipped'
            ' Contradictions WindowCells NameCells VeilCells').split()
LIMIT = 128


def require(value, reason):
    if not value:
        raise ValueError(reason)


def shape(w, h):
    """Mirror HudExtract::resize. The letter page lives below the layer strips."""
    require(64 <= w <= 8192 and 64 <= h <= 8192 and w*h <= 12*1024*1024, 'Unexpected HUD extent')
    extra = h if 3*h <= 16384 else (h+2)//3
    names = 2*h+extra <= 16384
    letters = 256 if min(w,h) >= 256 and names and 2*h+extra+256 <= 16384 else 0
    blocks = ((w+3)//4)*((h+3)//4)
    return w*((2 if names else 1)*h+extra+letters), blocks*(1+int(names)), blocks


def totals(rows, plan):
    take, = plan['takes']
    eye_w,eye_h = map(int,take['extent'].split('x'))
    fixed = dict(hpEnable=1,hbEnable=0,hbUsed=0,hbFallback=0)
    scene = dict(projected=1,geometry=1,stage=0,thread=1,failed=0,srOwnLoad=1,
                 requestedHz=take['hz'],w=eye_w,h=eye_h,srRig=RIGS[take['rig']][0],
                 srGlance=int(plan.get('glance',False)),srFenceClock=int(plan['strict']))
    prev = dict.fromkeys(COUNTERS,0)
    size = None
    last = -1
    lo = hi = None
    first = drained = None
    for row in rows:
        t = row['s']
        require(all(row.get(k)==v for k,v in fixed.items()),'Missing or mixed proof trial')
        require(all(k in row and 0 <= row[k] < 2**53 and int(row[k]) == row[k]
                    for k in ('hp'+name for name in COUNTERS+['Width','Height'])),
                'Missing or malformed HUD proof data')
        cur = {k:int(row['hp'+k]) for k in COUNTERS}
        require(all(cur[k]>=prev[k] for k in COUNTERS),'HUD counters moved backwards')
        require(not cur['Failed'],f"HUD proof fault bits {cur['Failed']}")
        for k in ('InkBad','CellBad','ProofBad','Contradictions'):
            require(cur[k]==0, f"Different HUD output {k} at {t:g} s")
        n = cur['Done']
        require(n <= cur['Issued'] <= LIMIT,'Incorrect comparison count')
        if t >= 0:
            require(t>last,'Reversed proof clock')
            last = t
        if 4 <= t < 29:
            if lo is None:
                lo = t
            hi = t
            require(all(row.get(k)==v for k,v in scene.items()) and row.get('scene',0)>0,
                    'Changed view, lost focus or missing projection')
        if t<10:
            require(not cur['Issued'],'Premature verification')
        elif cur['Issued'] and first is None:
            first = t
        if cur['Issued']:
            pair = int(row['hpWidth']),int(row['hpHeight'])
            if size is None:
                size = pair
                ink, cells, blocks = shape(*size)
            require(size==pair,'HUD extent changed')
        if n:
            require(all(cur[k]-prev[k] <= n-prev['Done'] for k in FLAGS),'Impossible class count')
            require(cur['InkSeen']==ink*n and cur['CellsSeen']==cells*n and
                    cur['Active']<=blocks*n and cur['ProofSeen']==blocks*n+2*cur['Active'] and
                    cur['InkNonzero']<=ink*n,'Missing or duplicate texels')
            require(all(cur[c]<=blocks*n for c in ('WindowCells','NameCells','VeilCells')),
                    'Impossible HUD contents')
            require(cur['Witness']==(n+31)//32 and cur['Skipped']<=cur['Witness']*blocks,
                    'Missing branch witness or impossible skip count')
            if n==LIMIT and drained is None:
                drained = t
        else:
            require(all(cur[k]==0 for k in COUNTERS if k!='Issued'),'Results before completion')
        prev = cur
    require(lo is not None and lo<=4.2 and hi>=28.8 and last>=29.9,'Incomplete live interval')
    require(first is not None and first<24 and drained is not None and drained<=28.2,
            'Missing or late comparison results')
    require(prev['History']==LIMIT-1,'History discontinuity')
    require(0<prev['Skipped']<blocks*prev['Witness'] and
            0<prev['InkNonzero']<prev['InkSeen'] and 0<prev['Active']<LIMIT*blocks,
            'No useful HUD, history or branch coverage')
    return dict(compared=LIMIT,extent=list(size),firstIssuedBy=first,completedBy=drained,
                counts=prev,branchSampledCells=prev['Witness']*blocks,
                unobservedFlags=[k for k in FLAGS if not prev[k]],
                unobservedContent=[k for k in ('WindowCells','NameCells','VeilCells') if not prev[k]])


def score(folder):
    path = Path(folder)
    run, data, identity = diagnostic(path)
    plan = run['trial']
    require(plan['variant']=='hudproof','Not a HUD proof')
    target = plan['requestedMap']
    ends = re.findall(rb"VR capture stopped\.[^\n]*?errors (\d+), captures (\d+), failed (\d+)\.",data)
    require(b'[ERROR]' not in data and len(starts(data,target))==len(ends)==1 and
            ends[0][0]==ends[0][2]==b'0' and int(ends[0][1])>0,'Wrong or failed game run')
    source, = source_sizes(data,target,1)
    require(source and len(list(path.glob('pace-*.tsv')))==1,'Missing or extra HUD sample')
    pace = plain(path/'pace-01.tsv')
    return dict(model='hud-same-frame-1', scope='equality only', source=source,
                trace=sha(pace), **identity, **totals(read(pace),plan))
