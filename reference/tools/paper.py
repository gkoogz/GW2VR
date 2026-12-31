"""Indexed print companion to a portable reference. Source evidence stays addressable."""
from __future__ import annotations
from dataclasses import dataclass
from functools import lru_cache
from io import BytesIO
from pathlib import Path
from reportlab.pdfgen import canvas
from reportlab.pdfbase import pdfmetrics as fm
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.lib.colors import HexColor
from topology import require
import os

W,H=744,1052
L,R,TOP,END=43,701,79,985
INK='#162F40'
DIM='#496273'
GREEN='#006657'
AQUA='#49BFA4'
BLUE='#225689'
RUST='#95491C'
RULE='#CDDBE0'
MUTE='#EDF4F5'
MINT='#E4F3ED'
WHITE='#FFFFFF'
ACCENT=dict(endpoint=BLUE,environment=BLUE,delivery=GREEN,evidence=RUST)
REG,BOLD,MONO='Body','Head','Code'

def fonts(folder=None):
    root=Path(folder) if folder else Path(os.environ.get('SystemRoot',''))/'Fonts'
    for role,stem in ((REG,'segoeui'),(BOLD,'segoeuib'),(MONO,'consola')):
        fm.registerFont(TTFont(role,str(root/(stem+'.ttf'))))
    width.cache_clear()
    wrap.cache_clear()

@lru_cache(maxsize=75000)
def width(text,font,size):
    return fm.stringWidth(text,font,size)

@lru_cache(maxsize=16000)
def wrap(text,font,size,limit):
    row=''
    out=[]
    for word in text.split():
        join=row+' '+word if row else word
        if width(join,font,size)<=limit:
            row=join
            continue
        if row:out.append(row)
        while width(word,font,size)>limit:
            lo,hi=0,len(word)
            while lo+1<hi:
                mid=(lo+hi)//2
                if width(word[:mid],font,size)>limit:hi=mid
                else:lo=mid
            if not lo:raise ValueError('Column too narrow')
            out.append(word[:lo])
            word=word[lo:]
        row=word
    if row:out.append(row)
    return out

def groups(seq,size):
    return [seq[i:i+size] for i in range(0,len(seq),size)]

def name(k):
    return k.split('*')[0].split('/')[0].split('@')[0]

@dataclass
class Sheet:
    method:str
    key:str
    title:str
    section:str
    color:str
    payload:object
    level:int=0

class Book:
    def __init__(self,doc,folder=None):
        fonts(folder)
        self.doc=doc
        self.pub=doc['publication']
        self.pages=[]
        self.loc={}
        self.keys=set()
        self.ink=[]
        self.sizes={}
        self.add('cover','index','System reference','Start',GREEN,[])
        self.add('guide','guide','Find the first broken handoff','Start',GREEN,[])
        self.add('contents','contents','Volume index','Navigation',GREEN,list(doc['volumes']))
        for key in ('questions','interfaces','diagrams','events','web'):
            method,title,count={
                'questions':('questions','Decision register',2),
                'interfaces':('interfaces','Interface register',2),
                'diagrams':('diagram','System diagrams',1),
                'events':('events','Experiment receipts',13),
                'web':('web','External evidence',8)}[key]
            keys=list(doc[key])
            if key=='questions':keys.sort(key=lambda k:doc[key][k]['priority'])
            entries=groups(keys,count)
            if key in ('questions','interfaces','diagrams'):
                for j,batch in enumerate(groups(keys,25)):
                    head=key if j==0 else key+str(j)
                    self.add('directory',head,title,title,INK,(key,batch),int(j!=0))
            for j,batch in enumerate(entries):
                outline=key in ('questions','interfaces','diagrams') or j>0
                titlekey=batch[0] if count==1 else batch[0]+' … '+batch[-1]
                label=(doc[key][batch[0]]['title'] if key=='diagrams' else title+'   /   '+titlekey)
                entry=self.add(method,batch[0],label,title,RUST if key in ('questions','events') else GREEN,batch,int(outline))
                if j==0 and key in ('events','web'):self.loc[key]=entry
                for k in batch:self.loc[k]=entry
        for j,batch in enumerate(groups(list(doc['edition']['sources']),15)):
            self.add('pins','pins' if j==0 else 'pins'+str(j),'Pinned revisions','Evidence',BLUE,batch,int(j!=0))
        for vol,v in doc['volumes'].items():
            members=[k for k,p in doc['pages'].items() if p['volume']==vol]
            color=ACCENT[doc['pages'][members[0]]['layer']]
            for i,k in enumerate(members):
                page=self.add('topic',k,doc['pages'][k]['title'],v['section'],color,doc['pages'][k],int(i!=0))
                if not i:self.loc[vol]=page
        self.destinations=set()
        self.links=0
        self.fragments=[]
    def add(self,method,key,title,group,color,payload,level=0):
        require(key not in self.keys,'Duplicate chapter key '+key)
        self.keys.add(key)
        self.pages.append(Sheet(method,key,title,group,color,payload,level))
        self.loc[key]=len(self.pages)
        return len(self.pages)
    def target(self,k):
        t=name(k)
        require(t in self.loc,'Unknown destination '+k)
        return self.loc[t]
    def rect(self,x,y,w,h,color):
        self.c.setFillColor(HexColor(color))
        self.c.rect(x,H-y-h,w,h,fill=1,stroke=0)
    def line(self,x,y,b,t,color=RULE,weight=.6):
        self.c.setStrokeColor(HexColor(color))
        self.c.setLineWidth(weight)
        self.c.line(x,H-y,b,H-t)
    def txt(self,x,y,s,size=11,font=REG,c=INK,to=None,align='left',maximum=None):
        s=str(s)
        if maximum:
            size=min(size,size*maximum/max(.01,width(s,font,size)))
        w=width(s,font,size)
        if align=='right':x-=w
        elif align=='center':x-=w/2
        require(size>=6.65 and x>=1 and x+w<=W-1 and y>=0 and y+size*1.25<H,
                f'Invalid text bounds on {self.page.key} p{self.i}: {x:g} {y:g} {w:g} {size:g} {s}')
        self.c.setFont(font,size)
        self.c.setFillColor(HexColor(c))
        self.c.drawString(x,H-y-size,s)
        self.ink.append((x,y,w,size))
        if to:
            box=(x,H-y-size*1.23,x+w,H-y+.5)
            if to.startswith('https://'):self.c.linkURL(to,box,relative=0,thickness=0)
            else:
                n=self.target(to)
                self.destinations.add(n)
                self.c.linkRect('',f'p{n}',box,relative=0,thickness=0)
            self.links+=1
        return x+w
    def para(self,x,y,w,text,size=11,c=INK,font=REG,to=None,lead=1.38,paint=True):
        for s in wrap(text,font,size,w):
            if paint:self.txt(x,y,s,size,font,c,to)
            y+=size*lead
        return y
    def flowlinks(self,x,y,span,items,size=9,c=GREEN,paint=True):
        pos=x
        for a in items:
            label=a+'  '+str(self.target(a))
            w=width(label,MONO,size)
            if pos+w>x+span:pos=x;y+=1.5*size
            if paint:self.txt(pos,y,label,size,MONO,c,a)
            pos+=w+16
        return y+size*1.5
    def running(self):
        p=self.page
        self.rect(0,0,W,6,p.color)
        self.txt(L,27,'GW2VR',13,BOLD,p.color,'index')
        self.txt(109,29,'SYSTEM REFERENCE   /   '+self.pub['document'],9.4,MONO,DIM,'contents')
        self.txt(R,27,p.section.upper(),10,BOLD,p.color,'contents','right',335)
        self.line(L,55,R,55)
        self.line(L,END+11,R,END+11)
        x=L
        for t,k in [('INDEX','contents'),('DECISIONS','questions'),('INTERFACES','interfaces'),
                    ('DIAGRAMS','diagrams'),('PINS','pins')]:
            x=self.txt(x,1008,t,9.3,MONO,DIM,k)+18
        self.txt(R,1006,f'{self.i:03}   /   {len(self.pages):03}',11,MONO,p.color,align='right')
        status='' if self.pub['sealed'] else 'DRAFT   ·   '
        self.txt(485,1008,status+self.pub['contentId'][:12],8.8,MONO,DIM,maximum=115)
    def heading(self,name,note=''):
        if note:self.txt(L,TOP,note.upper(),10.5,MONO,self.page.color,maximum=R-L)
        return self.para(L,TOP+22,R-L,name,22,INK,BOLD,lead=1.22)+16
    def cover(self,p):
        self.rect(0,0,W,H,INK)
        self.rect(0,0,W,9,AQUA)
        self.txt(L,43,'GW2VR',19,BOLD,WHITE)
        self.txt(R,47,'ENGINEERING    /    '+self.pub['document'],12,MONO,AQUA,align='right')
        self.line(L,88,R,88,'#486371')
        self.txt(L,147,'System reference',55,BOLD,WHITE)
        self.para(L,245,564,'From a game draw to two eyes. Trace the clocks, evidence and limits of each handoff.',22,'#D4E5E7')
        for y,start,stop,k,lab in [(393,'01','OUTSIDE','NAT','Game · Windows · graphics driver · runtime'),
                                    (506,'02','BOUNDARY','interfaces','Ownership · transfer · clock · observation'),
                                    (619,'03','INSIDE','PKG','Installation · capture · display · experience')]:
            self.line(L,y-16,R,y-16,'#486371')
            self.txt(L,y+6,start,13,MONO,AQUA,k)
            self.txt(95,y,stop,18,BOLD,WHITE,k)
            self.txt(263,y+4,lab,13,REG,'#D4E6E6',k)
            self.txt(R,y+4,'p. '+str(self.target(k)),11,MONO,AQUA,k,'right')
        self.line(L,714,R,714,'#486371')
        self.txt(L,757,'START WITH THE QUESTION',12,MONO,AQUA,'guide')
        self.para(L,785,605,'The same symptom can have different causes. Check the build, trace the affected interface and identify the missing observation before commissioning a new trial.',15,WHITE,to='guide')
        s=self.pub['summary']
        self.txt(L,918,'   /   '.join(f'{s[k]:,} {k}' for k in ['topics','claims','interfaces','diagrams','events']),12,MONO,AQUA)
        self.txt(L,959,('SHA-256   ' if self.pub['sealed'] else 'DRAFT   ')+self.pub['contentId'],10,MONO,'#B7CED5')
        self.txt(L,985,'P   0.9.51.26    ·    Z   0.9.51.27    ·    See installation receipts before applying a finding.',10,REG,'#B7CED5','pins')
    def guide(self,p):
        y=self.heading(p.title,'Navigation   /   stable addresses')
        y=self.para(L,y,R-L,'Use a single question, an owned interface and a small number of cited claims. A source pin selects a revision. An observation applies to its recorded conditions. A diagnostic fixture cannot establish comfort on a headset.',13)+14
        for a,b in [('Q-021','What is known about a raised panel, and what still needs a wearer?'),
                    ('IF-053','Identify which side owns the pixels, the contact and the native action.'),
                    ('RELIEF@3','Follow the third handoff. A row in a diagram need not be a frame.'),
                    ('HUD-18/busy','Jump to a topic and locate the key after the slash.'),
                    ('HUD-18*b','Read the local proof marked [*b] and open its pinned line range.'),
                    ('PKG27','Resolve installation identity separately from the source revision.')]:
            self.line(L,y,R,y)
            self.txt(L,y+8,a,11.4,MONO,GREEN,a)
            self.txt(L+138,y+8,b,11,REG,INK,a,maximum=R-L-180)
            self.txt(R,y+8,self.target(a),10.5,MONO,GREEN,a,'right')
            y+=34
        y+=24
        self.txt(L,y,'Evidence vocabulary',18,BOLD)
        y+=46
        for a,b in self.doc['kinds'].items():
            self.txt(L,y,a,10.7,MONO,RUST if a in ('OPEN','LIMIT','PROPOSE') else GREEN)
            self.txt(L+115,y,b,11,maximum=R-L-115)
            y+=28
        y+=10
        self.rect(L,y,R-L,116,MINT)
        self.txt(L+16,y+14,'Before spending another frame',14,BOLD,GREEN)
        self.para(L+16,y+42,R-L-36,'Look up the exact build and device, denominator, missing observations and the rule for stopping. Keep inconclusive and failed controls alongside the wins. Begin with FAST for existing evidence, CASE for symptoms or FAULT for failures.',11.4)
        self.flowlinks(L,y+137,R-L,['FAST','CASE','FAULT','pins','events','web'],10.4)
    def contents(self,p):
        y=self.heading('Volume index','Choose a surface')
        for k in p.payload:
            a=self.doc['volumes'][k]
            n=self.target(k)
            color=self.pages[n-1].color
            self.line(L,y,R,y)
            self.txt(L,y+7,k,11,MONO,color,k)
            self.txt(L+71,y+6,a['section'],11.5,BOLD,INK,k,maximum=R-L-166)
            self.txt(R,y+7,str(n),10.6,MONO,color,k,'right')
            y+=26
        y+=19
        self.txt(L,y,'Registers and paired interfaces',14,BOLD,INK)
        self.flowlinks(L,y+30,R-L,['questions','interfaces','diagrams','events','web','pins'],10.4)
    def directory(self,p):
        kind,items=p.payload
        s=self.doc[kind]
        y=self.heading(p.title,'Directory   /   '+items[0]+' … '+items[-1])
        for k in items:
            r=s[k]
            title=r.get('question') or r.get('name') or r.get('title')
            self.line(L,y,R,y)
            self.txt(L,y+6,k,10.2,MONO,GREEN,k,maximum=85)
            start=L+98
            size=10.8
            while len(wrap(title,REG,size,R-start-42))>2:size-=.3
            y=max(y+30,self.para(start,y+5,R-start-42,title,size,INK,to=k,lead=1.18)+5)
            self.txt(R,y-23,self.target(k),10.5,MONO,DIM,k,'right')
        require(y<=END,p.key+' directory overflow')
    def half(self,key,note,title,fields,y):
        self.rect(L,y,R-L,26,MUTE)
        self.txt(L+8,y+5,key,11.6,MONO,INK)
        self.txt(R-9,y+6,note.upper(),10,MONO,self.page.color,align='right',maximum=R-L-125)
        y=self.para(L,y+37,R-L,title,15,INK,BOLD,lead=1.2)+12
        def detail(size,paint):
            yy=y
            for label,text in fields:
                if paint:self.txt(L,yy+1,label.upper(),9.6,MONO,self.page.color)
                if isinstance(text,list):
                    stop=self.flowlinks(L+118,yy,R-L-118,text,size-.7,GREEN,paint)
                else:stop=self.para(L+118,yy,R-L-118,text,size,INK,REG,lead=1.32,paint=paint)
                yy=max(yy+14,stop)+8
            return yy
        return detail
    def halves(self,p,kind):
        y=TOP
        for k in p.payload:
            r=self.doc[kind][k]
            if kind=='questions':
                view=self.half(k,'P'+r['priority']+'   /   '+r['state']+'   /   minimum '+r['minimum'],r['question'],[
                  ('Evidence',r['answer']),('Avoid',r['avoid']),('Missing',r['gap']),('Decision',r['decision']),
                  ('Records',r['evidence']),('Topics',r['topics'])],y)
            else:
                view=self.half(k,'transfer   /   '+r['direction'],r['name'],[
                  ('Transfer',r['transfer']),('Owner',r['owner']),('Clock',r['clock']),('Observation',r['probe']),
                  ('Outside',r['outside']),('Inside',r['inside']),('Factors',r['factors']),('Diagrams',r['diagrams'])],y)
            size=11.5
            while size>8.2 and view(size,False)>y+437:size-=.2
            end=view(size,True)
            require(end<=y+437,'Oversize '+k)
            y+=465
    def questions(self,p):self.halves(p,'questions')
    def interfaces(self,p):self.halves(p,'interfaces')
    def pins(self,p):
        y=self.heading('Pinned revisions','Build identity   /   source locator')
        for k in p.payload:
            r=self.doc['edition']['sources'][k]
            link=self.doc['edition']['repository']+'/commit/'+r['revision']
            self.line(L,y,R,y)
            self.txt(L,y+7,k,11.7,MONO,BLUE,link)
            self.txt(L+52,y+6,r['label'],11.5,BOLD,INK,link,maximum=R-L-55)
            self.txt(L+52,y+24,r['revision'],10.6,MONO,BLUE,link)
            y+=51
        require(y<=END,'Pin page overflow')
    def events(self,p):
        y=self.heading('Experiment receipts','Evidence   /   exact data in reference.json')
        for k in p.payload:
            r=self.doc['events'][k]
            self.line(L,y,R,y)
            self.txt(L,y+8,k,11.2,MONO,RUST,maximum=90)
            y=self.para(L+101,y+7,R-L-102,r['title'],11.1,INK,BOLD,lead=1.22)+5
            rel=self.refs.get(k,[])
            if rel:
                self.txt(L+101,y,'CITED IN',9.3,MONO,DIM)
                self.flowlinks(L+156,y,R-L-160,rel[:5],8.7)
            else:self.txt(L+101,y,'Use lookup.py --json '+k,9.3,MONO,DIM)
            y+=29
        require(y<END,p.key+' events overflow')
    def web(self,p):
        y=self.heading('External evidence','Catalogue   /   links open the original publication')
        for k in p.payload:
            r=self.doc['web'][k]
            self.line(L,y,R,y)
            self.txt(L,y+8,k,10.5,MONO,GREEN,r['url'],maximum=166)
            self.txt(L,y+29,r['accessed'],9.6,MONO,DIM)
            x=L+182
            end=self.para(x,y+7,R-x,r['title'],11.3,INK,BOLD,r['url'],1.22)
            end=self.para(x,end+4,R-x,r['publisher'],9.6,GREEN,REG,r['url'],1.22)
            end=self.para(x,end+5,R-x,'“'+r['excerpt']+'”',10.4,INK,REG,r['url'],1.26)
            y=max(y+94,end+13)
        require(y<END,p.key+' web overflow')
    def diagram(self,p):
        d=self.doc['diagrams'][p.key]
        y=self.heading(p.title,p.key+'   /   '+d['scope'])
        y=self.para(L,y,R-L,d['reading'],11.6,DIM)+24
        lanes=d['lanes']
        col=min(46,340/len(lanes))
        edge=L+len(lanes)*col+16
        def point(key):return L+col*(lanes.index(key)+.5)
        start=y+30
        step=min(114,(END-start)/len(d['steps']))
        for key in lanes:
            x=point(key)
            self.txt(x,y,self.doc['lanes'][key],8.3,MONO,INK,align='center',maximum=col-3)
            self.line(x,y+17,x,start+len(d['steps'])*step,RULE,.7)
        for i,row in enumerate(d['steps']):
            here=start+i*step
            dest=row['proof'][0]
            self.line(L,here,R,here,RULE,.55)
            a,b=point(row['origin']),point(row['target'])
            middle=here+min(31,step*.52)
            color=RUST if row['edge'] in ('stop','retire','fallback','invalidate') else GREEN
            self.c.setFillColor(HexColor(color))
            self.c.circle(a,H-middle,2.7,fill=1,stroke=0)
            if a==b:
                self.line(a,middle,a+12,middle,color,1.2)
                self.line(a+12,middle,a+12,middle+9,color,1.2)
                a+=12
                middle+=9
            self.line(a,middle,b,middle,color,1.2)
            for delta in [-3.3,3.3]:self.line(b,middle,b+(6 if a>b else -6),middle+delta,color,1.2)
            self.txt((a+b)/2,here+4,row['edge'],8.2,MONO,color,dest,'center')
            title=str(i+1).zfill(2)+'  '+row['label']
            self.txt(edge,here+4,title,10.5,BOLD,INK,dest,maximum=R-edge)
            def annot(size,paint):
                pos=self.para(edge,here+19,R-edge,row['condition'],size,INK,REG,lead=1.18,paint=paint)
                return self.flowlinks(edge,pos+3,R-edge,row['proof']+row['interface'],max(7.2,size-1.45),GREEN,paint)
            size=10.6
            while size>7.3 and annot(size,False)>here+step-1:size-=.18
            end=annot(size,True)
            require(end<=here+step+1,f'{p.key} step {i+1} exceeds {step} at {size} by {end-here-step}')
    def topic(self,p):
        a=p.payload
        note=a['id']+'   /   '+a['side']+'   /   '+a['layer']+'   /   '+a['scope']
        y0=self.heading(a['title'],note)
        def fill(size,paint=False):
            y=y0
            cross=list(dict.fromkeys(a['questions']+a['interfaces']+a['diagrams']+a['links']))
            meta=9.3 if size>=10 else 8.75
            if paint:self.txt(L,y,'CONNECTIONS',9.3,MONO,DIM)
            y=self.flowlinks(L+109,y,R-L-109,cross,meta,p.color,paint)+9
            section=''
            for c in a['claims']:
                if c['section']!=section:
                    section=c['section']
                    if paint:
                        self.line(L,y,R,y)
                        self.txt(L,y+5,section,size+1.2,BOLD,INK,maximum=R-L)
                    y+=size*2.52
                label=c['kind']
                flag=RUST if label in ('OPEN','LIMIT','REPORT','PROPOSE') else p.color
                token=c['key']
                if paint:
                    self.txt(L,y+1,label,meta,MONO,flag)
                    self.txt(L,y+meta+3,token,meta,MONO,DIM,maximum=94)
                body=self.para(L+109,y,R-L-109,c['text'],size,INK,REG,lead=1.29,paint=paint)
                proof=' '.join('[*'+k+']' for k in c['keys'])
                keyY=self.para(L,y+2*meta+6,99,proof,meta-.4,p.color,MONO,lead=1.12,paint=paint)
                y=max(body,keyY)+.74*size
            y+=4
            if paint:
                self.line(L,y,R,y,p.color,1)
                self.txt(L,y+6,'LOCAL EVIDENCE    /    SELECT A RANGE OR RECORD',meta,MONO,p.color)
            y+=meta*2.75
            fs=max(8.2,size*.817)
            anchors=list(a['anchors'].items())
            def foot(pairs,start,span,pos,draw):
                yy=pos
                for token,r in pairs:
                    if 'path' in r:
                        text=r['pin']+'  '+r['path']+'  '+r['lines']
                        target=r['spans'][0]['url']
                    else:
                        target=r['id']
                        text=r['pin']+'  '+r['id']+'  ·  '+r['title']+'  /  p.'+str(self.target(target))
                    if draw:self.txt(start,yy,'[*'+token+']',fs,MONO,p.color,target)
                    yy=self.para(start+27,yy,span-27,text,fs,INK,MONO,target,1.21,draw)+fs*.5
                return yy
            half=(R-L-18)/2
            options=[]
            for m in range(1,len(anchors)):
                end=max(foot(anchors[:m],L,half,y,False),foot(anchors[m:],L+half+18,half,y,False))
                options.append((end,m))
            stop,j=min(options)
            if paint:
                foot(anchors[:j],L,half,y,True)
                foot(anchors[j:],L+half+18,half,y,True)
            return stop
        size=12.0
        while size>8.35 and fill(size)>END:size=round(size-.15,3)
        end=fill(size,True)
        require(end<=END,f'{p.key} topic overflow at {size} pt ends {end:.1f}')
        self.sizes[p.key]=size
    def build(self):
        out=BytesIO()
        self.c=canvas.Canvas(out,pagesize=(W,H),pageCompression=1,invariant=1)
        self.c.setAuthor('GW2VR')
        self.c.setTitle('GW2VR system reference '+self.pub['document'])
        self.c.setSubject('Evidence, clocks and interfaces · '+self.pub['contentId'])
        self.refs={}
        for k,p in self.doc['pages'].items():
            for r in p['anchors'].values():
                if 'id' in r:
                    ids=self.refs.setdefault(r['id'],[])
                    if k not in ids:ids.append(k)
        for i,p in enumerate(self.pages,1):
            self.i=i
            self.page=p
            self.ink=[]
            self.c.bookmarkPage('p'+str(i))
            lead=p.key+'   /   ' if p.method in ('topic','diagram') else ''
            title=lead+p.title
            if p.method=='topic' and not p.level:title=p.section+'   /   '+title
            self.c.addOutlineEntry(title,'p'+str(i),p.level,closed=True)
            if p.method!='cover':self.running()
            getattr(self,p.method)(p)
            self.fragments.append(len(self.ink))
            self.c.showPage()
        self.c.showOutline()
        self.c.save()
        return out.getvalue(),dict(pages=len(self.pages),links=self.links,locations=self.loc,
                    titles=[p.title for p in self.pages],sections=[p.method for p in self.pages],
                    bodyPoints=self.sizes,draws=self.fragments,contentId=self.pub['contentId'])
