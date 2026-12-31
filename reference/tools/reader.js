'use strict';
// The JSON is local to this file. No stylesheet, script, telemetry or query leaves it.
function openReference(d) {
    const entries=Object.entries, list=Object.values, pub=d.publication;
    const esc=s=>String(s??'').replace(/[&<>"']/g,x=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'})[x]);
    const enc=encodeURIComponent, hash=k=>'#'+enc(k);
    const link=(k,label,cl='')=>'<a href="'+hash(k)+'" class="'+cl+'">'+esc(label)+'</a>';
    const out=(href,name)=>/^https:\/\//.test(href)
        ?'<a target="_blank" rel="noopener noreferrer" href="'+esc(href)+'">'+esc(name)+'</a>':esc(name);
    const tab=Object.create(null), idx=new Map, groups=new Map;
    const register=(k,route,t,kind,text='')=>{
        if(tab[k]) throw Error('Duplicate '+k);
        tab[k]={k,route,t,kind};
        const title=(k+' '+t).toLowerCase(), body=String(text).toLowerCase();
        idx.set(k,{title,body});
    };
    const related=new Map;
    function use(a,b){if(!related.has(b))related.set(b,new Set);related.get(b).add(a)}
    const sections=[['start','Overview'],['issues','Question register'],['flows','Diagrams'],
        ['interfaces','Interfaces'],['log','Experiment records'],['pins','Revisions'],['sources','Source catalogue']];
    for(const [k,t] of sections) register(k,k,t,'Index');
    for(const [k,v] of entries(d.volumes))register(k,k,v.section,'Volume',v.focus);
    for(const [k,p] of entries(d.pages)){
        register(k,k,p.title,'Topic',p.tags.join(' '));
        if(!groups.has(p.volume))groups.set(p.volume,[]);
        groups.get(p.volume).push(k);
        for(const c of p.claims)register(c.id,k,c.section,c.kind,c.text);
        for(const [key,a] of entries(p.anchors)){
            register(k+'*'+key,k,a.path?a.path+':'+a.lines:a.title,'Proof',a.path?
                (a.symbols||[]).join(' ')+' '+a.spans.map(s=>s.sample||'').join(' '):a.id);
            if(a.id)use(k+'*'+key,a.id);
        }
    }
    for(const [k,q] of entries(d.questions)){
        register(k,k,q.question,'Question',[q.terms,q.answer,q.avoid,q.gap,q.decision].join(' '));
        for(const a of q.evidence)use(k,a);
    }
    for(const [k,x] of entries(d.interfaces)) register(k,k,x.name,'Interface',[x.transfer,x.owner,x.clock,x.probe].join(' '));
    for(const [k,v] of entries(d.diagrams)){
        register(k,k,v.title,'Diagram',v.reading);
        for(const x of v.steps){
            const label=k+'@'+x.sequence;
            register(label,k,x.label,'Step',[x.origin,x.target,x.condition,x.join].join(' '));
            for(const a of x.proof)use(label,a);
        }
    }
    for(const [k,r] of entries(d.events))register(k,k,r.title,'Receipt',JSON.stringify(r));
    for(const [k,r] of entries(d.web))register(k,k,r.title,'Source',r.publisher+' '+r.excerpt+' '+r.url);
    const words=term=>term.toLowerCase().trim().split(/\s+/).filter(Boolean);
    function search(term,limit=22){
        const parts=words(term).slice(0,12);
        if(!parts.length)return [];
        const query=parts.join(' '), result=[];
        for(const [k,x] of idx) {
            const r=tab[k], exact=k.toLowerCase()===query;
            let score=exact?500:0,ok=true;
            for(const part of parts){
                if(x.title.includes(part))score+=5;
                else if(x.body.includes(part))score++;
                else {ok=false;break}
            }
            if(!ok)continue;
            if(x.title.includes(query))score+=6;
            if(r.kind==='Question')score+=3;
            if(r.kind==='Topic')score+=2;
            result.push([score,k]);
        }
        return result.sort((a,b)=>b[0]-a[0]||a[1].localeCompare(b[1])).slice(0,limit).map(r=>r[1]);
    }
    const heading=x=>'<h2>'+esc(x)+'</h2>', micro=x=>'<div class="micro">'+esc(x)+'</div>';
    const para=(x,cl='')=>'<p class="'+cl+'">'+esc(x)+'</p>';
    const jumps=keys=>keys.map(x=>link(x,x,'jump')).join(' ');
    const band=(title,keys)=>keys.length?heading(title)+jumps(keys):'';
    const rows=keys=>keys.map(k=>'<a class="row" href="'+hash(k)+'"><span class="id">'+esc(k)+'</span>'+esc(tab[k].t)+'</a>').join('');
    const listLinks=(title,keys=[],active='')=>keys.length?heading(title)+keys.map(k=>
        '<a class="'+(active===k?'active':'')+'" href="'+hash(k)+'"><b>'+esc(k)+'</b>'+esc(tab[k].t)+'</a>').join(''):'';
    const proofBlock=r=>{
        if(r.path){
            const marks=r.spans.map(s=>{
                const loc='L'+s.first+(s.last!==s.first?'–'+s.last:'');
                return '<div>'+out(s.url,loc)+(s.sample?
                    '<pre>'+esc('L'+s.at+'  '+s.sample)+'</pre>':'')+
                    '<details><summary>Symbols and source digest</summary>'+
                    '<div class="sub">'+esc((s.symbols||[]).join(' · '))+'</div><code>'+esc(s.hash)+'</code></details></div>';
            }).join('');
            return '<code>'+esc(r.pin+'  '+r.path)+'</code><p class="dim">'+esc(r.revision)+'</p>'+marks;
        }
        if(r.pin==='W'){
            const w=d.web[r.id];
            return link(r.id,w.title)+' · '+esc(w.publisher)+'<blockquote>“'+esc(w.excerpt)+'”</blockquote>'+
                out(w.url,'Open original')+'<small> · '+esc(w.accessed)+'</small>';
        }
        return link(r.id,r.id+' · '+r.title);
    };
    const block=(k,chosen,html)=>'<section data-key="'+esc(k)+'" id="ref-'+esc(k)+'" class="entry'+
        (chosen===k?' chosen':'')+'">'+html+'</section>';
    function topic(p,k){
        let body=para(p.tags.join(' · '),'dim')+jumps(p.questions.concat(p.diagrams)), h='';
        for(const c of p.claims){
            if(c.section!==h){body+=heading(c.section);h=c.section}
            const tone=['LIMIT','REPORT','PROPOSE','OPEN'].includes(c.kind)?' warn':'';
            const labels=c.keys.map(n=>link(p.id+'*'+n,'[*'+n+']','ref')).join('');
            body+=block(c.id,k,'<span class="badge'+tone+'" title="'+esc(d.kinds[c.kind])+'">'+esc(c.kind)+'</span>'+
                           link(c.id,c.id,'id')+'<p>'+esc(c.text)+' '+labels+'</p>');
        }
        body+=heading('Local evidence');
        for(const [a,r] of entries(p.anchors)){
            const id=p.id+'*'+a;
            body+=block(id,k,link(id,id,'id')+proofBlock(r)+
                        '<div class="dim">Used by '+jumps(p.claims.filter(c=>c.keys.includes(a)).map(c=>c.id))+'</div>');
        }
        return body+band('Related topics',p.links)+band('Incoming topics',p.incoming);
    }
    function flow(v,k){
        const w=Math.max(665,v.lanes.length*82), h=48+v.steps.length*29;
        const coord=i=>65+i*(w-120)/(v.lanes.length-1);
        let art='<div class="flow"><svg role="img" aria-label="'+esc(v.title)+'" viewBox="0 0 '+w+' '+h+'">';
        for(const [i,lane] of v.lanes.entries()){
            const x=coord(i);
            art+='<text y="16" x="'+x+'" text-anchor="middle">'+esc(d.lanes[lane])+'</text>'+
                '<path stroke="#cbd8dd" stroke-dasharray="3 3" d="M'+x+' 26 V'+(h-5)+'"/>';
        }
        let body=para(v.reading,'lead');
        for(const [i,x] of v.steps.entries()){
            const id=v.id+'@'+x.sequence, a=coord(v.lanes.indexOf(x.origin)), b=coord(v.lanes.indexOf(x.target)), y=44+29*i;
            const point=a===b?'M'+a+' '+(y-7)+'h14v14h-14':'M'+a+' '+y+' H'+b+'l'+(a<b?-6:6)+' -4 m0 8 L'+b+' '+y;
            const joinX=a===b?(a>w/2?a-12:a+23):(a+b)/2;
            const anchor=a===b?(a>w/2?'end':'start'):'middle';
            art+='<a href="'+hash(id)+'"><title>'+esc(x.label)+'</title><text x="6" y="'+(y+4)+'">'+
                String(x.sequence).padStart(2,'0')+'</text><path fill="none" stroke="#057569" stroke-width="1.6" d="'+
                point+'"/><circle cx="'+a+'" cy="'+y+'" r="2.7" fill="#057569"/><text x="'+joinX+'" y="'+(y-4)+
                '" text-anchor="'+anchor+'">'+esc(x.join)+'</text></a>';
        }
        body+=art+'</svg></div>';
        for(const x of v.steps){
            const id=v.id+'@'+x.sequence;
            body+=block(id,k,link(id,id,'id')+'<b>'+esc(x.label)+'</b>'+
                micro(x.origin+'  →  '+x.target+'  /  '+x.edge+'  ·  '+x.join)+para(x.condition)+jumps(x.proof.concat(x.interface)));
        }
        return body;
    }
    const ranges=[
        ['Outside the installation',['NAT','OS','OXR','IO','ENV']],
        ['Delivered system',['PKG','BOOT','USER','SRC','CAP','BUS','XR','DEP','EYE','LIT','FX','HIST','TIME','CTL','HUD','LIFE']],
        ['Evidence and work',['LAB','CASE','EXP','FAULT','OPS','NEXT','FAST']]
    ];
    const extra=Object.keys(d.volumes).filter(k=>!ranges.some(x=>x[1].includes(k)));
    if(extra.length)ranges.push(['Additional volumes',extra]);
    const order=Object.keys(d.pages);
    function view(id){
        const chosen=tab[id]||tab.start, k=chosen.route, selected=chosen.k;
        const v=tab[k], p=d.pages[k], s=d.interfaces[k], q=d.questions[k], f=d.diagrams[k], a=d.web[k];
        let left=listLinks('Reference',sections.map(z=>z[0]),k);
        for(const [t,r] of ranges)left+=listLinks(t,r,p?p.volume:k);
        let html=micro(v.kind+'  /  '+k+(p?'  ·  '+p.side+'  ·  '+p.scope:''))+'<h1>'+esc(v.t)+'</h1>';
        let rail='';
        if(k==='start'){
            const m=pub.summary;
            html=micro('Reference '+pub.document+'   /   '+(pub.sealed?'Sealed edition':'Working copy'))+
              '<h1>From a game draw to two eyes</h1>'+para('Follow an interface across the ordinary game and GW2VR. Every claim has a stable address. Check the evidence and open question before repeating a trial.','lead')+
              '<div class="call"><b>Player identity</b><p>Day zero is '+link('PKG26','P · 0.9.51.26')+
              '. The later installation receipt is '+link('PKG27','Z · 0.9.51.27')+
              '. Drafts, simulators and follow-up candidates have separate revision pins. Verify what is loaded before applying a result.</p></div>'+
              heading('First decisions')+rows(['Q-026','Q-025','Q-019','Q-021','Q-024','Q-002','Q-014','Q-023'])+
              heading('Three clocks')+rows(['PATH','CLOCK','FEEDBACK'])+heading('Reading a record')+
              para('Use / to search. HUD-18/busy selects one claim. HUD-18*b selects one proof. RELIEF@3 selects one handoff. Open a source line for its pinned revision. The outside links require a connection, the index works offline.')+
              '<table>'+entries(d.kinds).map(([t,c])=>'<tr><th>'+esc(t)+'</th><td>'+esc(c)+'</td></tr>').join('')+'</table>';
            rail=heading('Coverage')+Object.keys(m).filter(x=>typeof m[x]==='number').map(x=>'<a href="'+
                hash(({questions:'issues',events:'log',interfaces:'interfaces',diagrams:'flows',steps:'flows',web:'sources'})[x]||'pins')+
                '"><b>'+m[x].toLocaleString('en-US')+'</b>'+esc(x)+'</a>').join('');
        } else if(k==='issues'){
            html+=para('Use the minimum evidence tier and the stop rule before opening a new run.','lead');
            for(const x of list(d.questions).sort((a,b)=>a.priority.localeCompare(b.priority)))
                html+=micro('P'+x.priority+' · '+x.state+' · '+x.minimum)+rows([x.id]);
        } else if(k==='pins'){
            html+=para('These are points in source history. A revision alone cannot show which binary a player used.','lead');
            for(const [key,x] of entries(d.edition.sources)){
                html+='<section class="row"><span class="id">'+esc(key)+'</span>'+esc(x.label)+
                    '<br><code>'+out(d.edition.repository+'/commit/'+x.revision,x.revision)+'</code></section>';
            }
        } else if(k==='flows'||k==='interfaces'||k==='sources'||k==='log'){
            const index={flows:d.diagrams,interfaces:d.interfaces,sources:d.web,log:d.events}[k];
            html+=rows(Object.keys(index));
        } else if(d.volumes[k]) {
            html+=para(d.volumes[k].focus,'lead')+rows(groups.get(k)||[]);
        } else if(p){
            html+=topic(p,selected);
            rail=listLinks('Questions',p.questions)+listLinks('Diagrams',p.diagrams)+listLinks('Interfaces',p.interfaces);
            const j=order.indexOf(k);
            rail+=listLinks('Browse',[p.volume,order[j-1],order[j+1]].filter(Boolean));
        } else if(q){
            html+=micro('P'+q.priority+' · '+q.state+' · minimum '+q.minimum)+para(q.answer,'lead')+
                heading('Already covered')+para(q.avoid)+heading('What would change the decision')+para(q.gap)+
                '<div class="call">'+esc(q.decision)+'</div>'+heading('Evidence')+rows(q.evidence);
            rail=listLinks('Topics',q.topics);
        } else if(s){
            html+=para(s.transfer,'lead')+heading('Ownership')+para(s.owner)+heading('Time domain')+para(s.clock)+
                heading('Observation')+para(s.probe)+heading('Outside')+rows(s.outside)+heading('Inside')+
                rows(s.inside)+heading('Operating conditions')+rows(s.factors);
            rail=listLinks('Diagrams',s.diagrams);
        } else if(f){
            html+=flow(f,selected);
            rail=listLinks('Interfaces',[...new Set(f.steps.flatMap(x=>x.interface))]);
        } else if(a){
            html+=para(a.publisher+' · accessed '+a.accessed,'dim')+'<blockquote>“'+esc(a.excerpt)+
                '”</blockquote>'+out(a.url,'Read the external source');
        } else if(d.events[k]){
            html+='<pre>'+esc(JSON.stringify(d.events[k],null,2))+'</pre>';
        }
        if(related.has(selected))rail=listLinks('Cited by',[...related.get(selected)])+rail;
        if(!rail)rail=listLinks('Start here',['issues','interfaces','flows','pins']);
        html+='<footer>GW2VR '+esc(pub.document)+' · '+(pub.sealed?'source seal':'draft')+'<br>'+esc(pub.contentId)+'</footer>';
        return {left,html,rail,title:v.t,anchor:selected!==k?'ref-'+selected:''};
    }
    return {view,search,tab};
}
function attachReference(){
    const byId=k=>document.getElementById(k), text=byId('search'), hits=byId('hits');
    const data=JSON.parse(byId('catalog').textContent), app=openReference(data);
    byId('version').textContent='v'+data.publication.document+' · '+(data.publication.sealed?'sealed':'draft');
    let at=0,items=[];
    function hide(){hits.hidden=true;items=[];text.setAttribute('aria-expanded','false')}
    function draw(){
        let key;
        try{key=decodeURIComponent(location.hash.slice(1))}catch(e){key='start'}
        hide();
        const v=app.view(key);
        document.title=v.title+' · GW2VR';
        byId('nav').innerHTML=v.left;
        byId('article').innerHTML=v.html;
        byId('rail').innerHTML=v.rail;
        byId('rail').scrollTop=0;
        byId('article').focus({preventScroll:true});
        if(v.anchor&&byId(v.anchor))byId(v.anchor).scrollIntoView({block:'start'});
        else window.scrollTo(0,0);
    }
    function select(n){
        if(!items.length)return;
        at=(n+items.length)%items.length;
        Array.from(hits.children).forEach((node,i)=>node.classList.toggle('sel',i===at));
        hits.children[at].scrollIntoView({block:'nearest'});
    }
    function find(){
        if(!text.value.trim()){hide();return}
        items=app.search(text.value);
        hits.textContent=items.length?'':'No match. Try a shorter term or an exact address.';
        for(const k of items){
            const a=document.createElement('a'), code=document.createElement('span');
            a.href='#'+encodeURIComponent(k);
            code.className='id';code.textContent=k;
            a.append(code,app.tab[k].t);a.addEventListener('click',hide);hits.append(a);
        }
        hits.hidden=false;text.setAttribute('aria-expanded','true');select(0);
    }
    text.addEventListener('input',find);
    text.addEventListener('focus',find);
    text.setAttribute('aria-controls','hits');
    window.addEventListener('hashchange',draw);
    document.addEventListener('pointerdown',e=>{if(!e.target.closest('.search'))hide()});
    document.addEventListener('keydown',e=>{
        if(e.ctrlKey||e.metaKey||e.altKey)return;
        if(e.key==='Escape'){hide();text.blur();return}
        if(e.key==='/'&&e.target!==text){e.preventDefault();text.focus();text.select();return}
        if(e.target!==text||!items.length)return;
        if(e.key==='ArrowDown'||e.key==='ArrowUp'){
            e.preventDefault();select(at+(e.key==='ArrowDown'?1:-1));
        } else if(e.key==='Enter'){
            e.preventDefault();
            const target='#'+encodeURIComponent(items[at]);
            if(location.hash===target)draw();else location.hash=target;
        }
    });
    draw();
}
if(typeof document!=='undefined')attachReference();
if(typeof module!=='undefined'&&module.exports)module.exports=openReference;
