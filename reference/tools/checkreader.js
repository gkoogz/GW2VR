'use strict';
// Pure template checks. No browser, server or web requests are needed.
const assert=require('node:assert/strict');
const fs=require('node:fs');
const reader=require('./reader.js');
const doc=JSON.parse(fs.readFileSync(0,'utf8'));
const app=reader(doc);
let checked=0,links=0;
const targets=new Map;
for(const [key,where] of Object.entries(app.tab)){
    if(where.route!==key)continue;
    const v=app.view(key);
    assert.ok(v.title&&v.html.includes('<h1>')&&v.rail&&v.left,key);
    const rendered=v.html+v.rail+v.left;
    assert.ok(!/<script[\s>]|href="javascript\s*:/i.test(rendered),key);
    const ids=[...rendered.matchAll(/\sid="ref-([^"]+)"/g)].map(h=>h[1]);
    assert.equal(new Set(ids).size,ids.length,'duplicate id '+key);
    targets.set(key,new Set(ids));
    for(const ref of rendered.matchAll(/\shref="([^"]+)"/g)){
        links++;
        const href=ref[1];
        if(href.startsWith('#')){
            assert.ok(Object.hasOwn(app.tab,decodeURIComponent(href.slice(1))),key+' → '+href);
        } else assert.ok(href.startsWith('https://'),key+' → '+href);
    }
    checked++;
}
for(const [k,r] of Object.entries(app.tab)){
    if(k!==r.route)assert.ok(targets.get(r.route).has(k),k);
}
for(const k of ['Q-021','HUD-18/busy','HUD-19*a','RELIEF@3','IF-053','D092I','CLOCK','ms.map']){
    assert.ok(app.search(k,1)[0]===k,k);
    if(app.tab[k].route!==k)assert.equal(app.view(k).anchor,'ref-'+k);
}
for(const q of ['WAS_STILL_DRAWING','HudWindows.cpp','11 fps','Map','zoom','water','Q-024','controller','Depth Orbit','Q-025','Q-026']){
    assert.ok(app.search(q).length,q);
}
assert.equal(app.view('__proto__').title,'Overview');
assert.equal(app.view('constructor').title,'Overview');
const hostile=structuredClone(doc);
hostile.pages['HUD-18'].claims[0].text='</script><img src=x onerror=bad>';
hostile.web['ms.map'].url='javascript:bad()';
const fake=reader(hostile);
assert.ok(fake.view('HUD-18').html.includes('&lt;/script&gt;'));
assert.ok(!fake.view('ms.map').html.includes('javascript:'));
console.log(JSON.stringify({checked,links,addresses:Object.keys(app.tab).length}));
