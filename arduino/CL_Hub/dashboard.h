// ============================================================================
// CRASH LANDING - game master dashboard (served by the hub at 192.168.4.1)
// One self-contained page; it polls /api/state once a second.
// ============================================================================
#pragma once
#include <pgmspace.h>

static const char DASHBOARD_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="apple-mobile-web-app-capable" content="yes">
<title>TX-9 Hub</title>
<style>
:root{--bg:#0d1114;--panel:#151b20;--line:#26313a;--text:#d9e2e8;--dim:#7b8b97;
--amber:#ffb347;--teal:#3fd0c0;--red:#ff5d5d;--green:#5be07a;--blue:#6aa8ff}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--text);
font:15px/1.4 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;
padding:env(safe-area-inset-top) 12px 40px}
.mono{font-family:ui-monospace,Menlo,Consolas,monospace}
header{position:sticky;top:0;z-index:5;background:var(--bg);padding:10px 0 8px;
border-bottom:1px solid var(--line);margin-bottom:12px}
.top{display:flex;align-items:baseline;gap:10px;flex-wrap:wrap}
.brand{font-weight:700;letter-spacing:.12em;color:var(--amber)}
.badge{font-size:12px;font-weight:700;letter-spacing:.08em;padding:3px 8px;border-radius:4px;
background:var(--line);color:var(--text)}
.badge.HUNT{background:#173d2a;color:var(--green)}.badge.POWER{background:#4a3410;color:var(--amber)}
.badge.ENDED{background:#3d1717;color:var(--red)}
#conn{margin-left:auto;font-size:12px;color:var(--dim)}#conn.bad{color:var(--red)}
.clock{display:flex;gap:18px;margin-top:6px;align-items:flex-end;flex-wrap:wrap}
.big{font-size:34px;font-weight:700;line-height:1}
.lbl{font-size:11px;letter-spacing:.08em;color:var(--dim);text-transform:uppercase}
section{background:var(--panel);border:1px solid var(--line);border-radius:10px;
padding:12px;margin-bottom:12px}
h2{font-size:12px;letter-spacing:.12em;color:var(--dim);margin:0 0 10px;text-transform:uppercase;
display:flex;align-items:center;gap:8px}
h2 .sp{margin-left:auto}
button{font:inherit;font-weight:600;border:1px solid var(--line);background:#1d252c;color:var(--text);
padding:10px 14px;border-radius:8px;cursor:pointer}
button:active{transform:translateY(1px)}
button.go{background:var(--teal);color:#062421;border-color:var(--teal)}
button.warn{background:#3a1a1a;color:var(--red);border-color:#5a2424}
button.small{padding:5px 9px;font-size:13px}
.row{display:flex;gap:8px;flex-wrap:wrap;align-items:center}
.players{display:grid;gap:8px}
.pl{border:1px solid var(--line);border-radius:8px;padding:9px 10px;display:grid;
grid-template-columns:1fr auto;gap:2px 10px}
.pl.win{border-color:var(--amber);box-shadow:0 0 0 1px var(--amber) inset}
.pname{font-weight:700;font-size:17px;display:flex;align-items:center;gap:7px}
.dot{width:9px;height:9px;border-radius:50%;background:#444;display:inline-block}
.dot.on{background:var(--green)}.dot.off{background:var(--red)}
.bank{font-size:22px;font-weight:700;text-align:right}
.meta{font-size:12px;color:var(--dim)}
.bar{height:6px;background:#0a0e11;border-radius:3px;overflow:hidden;grid-column:1/3;margin-top:4px}
.bar i{display:block;height:100%;background:var(--blue)}
.bar i.fire{background:var(--red)}
.tags{grid-column:1/3;display:flex;gap:5px;flex-wrap:wrap;margin-top:3px}
.tag{font-size:11px;font-weight:700;letter-spacing:.05em;padding:2px 6px;border-radius:3px;background:var(--line)}
.tag.scan{background:#16324d;color:var(--blue)}.tag.close{background:#4a3410;color:var(--amber)}
.tag.claim{background:#4d1616;color:var(--red)}.tag.vote{background:#173d2a;color:var(--green)}
.tag.steal{background:#4d1616;color:var(--red)}
table{width:100%;border-collapse:collapse;font-size:13px}
th,td{text-align:left;padding:5px 4px;border-bottom:1px solid var(--line)}
th{color:var(--dim);font-weight:600;font-size:11px;letter-spacing:.06em;text-transform:uppercase}
input[type=text],input[type=number]{font:inherit;background:#0a0e11;color:var(--text);
border:1px solid var(--line);border-radius:6px;padding:8px;width:100%}
.grid2{display:grid;grid-template-columns:repeat(auto-fill,minmax(130px,1fr));gap:8px}
.set{display:grid;grid-template-columns:1fr 90px;gap:6px 10px;align-items:center;font-size:14px}
.log{font-size:12px;max-height:240px;overflow:auto;color:var(--dim)}
.log div{padding:2px 0;border-bottom:1px dashed #1e272e}
.log div:first-child{color:var(--text)}
.winner{font-size:26px;font-weight:800;color:var(--amber);text-align:center;padding:6px 0}
.hide{display:none}
details summary{cursor:pointer;color:var(--dim);font-size:12px;letter-spacing:.12em;text-transform:uppercase}
.switch{font-size:12px;color:var(--dim);display:flex;align-items:center;gap:5px}
input[type=range]{width:160px}
.muted{color:var(--dim)}.amber{color:var(--amber)}.red{color:var(--red)}.green{color:var(--green)}
</style></head><body>
<header>
 <div class="top"><span class="brand mono">TX-9 HUB</span><span id="phase" class="badge">...</span>
  <span id="round" class="muted"></span><span id="conn">connecting</span></div>
 <div class="clock">
  <div><div class="lbl" id="leftLbl">Next POWER UP</div><div class="big mono" id="left">--:--</div></div>
  <div><div class="lbl">Game time</div><div class="mono" id="gtime">0:00</div></div>
  <div><div class="lbl">Beacon</div><div id="beacon" class="mono">FULL</div></div>
 </div>
</header>

<section id="winBox" class="hide"><div class="winner" id="winner"></div></section>

<section>
 <h2>Game</h2>
 <div class="row" id="controls"></div>
 <div class="row" style="margin-top:10px">
  <button class="small" onclick="cmd('tone')">Test claim tone</button>
  <button class="small" onclick="cmd('find')">Find beacon</button>
  <button class="small" onclick="cmd('stop')">Stop sound</button>
  <span class="switch">Vol <input type="range" id="vol" min="0" max="100" onchange="setOne('volume',this.value)"></span>
 </div>
</section>

<section>
 <h2>Players <label class="switch sp"><input type="checkbox" id="spoil" onchange="render()"> Show votes</label></h2>
 <div class="players" id="players"></div>
</section>

<section id="trustBox" class="hide">
 <h2>Trust report</h2>
 <div id="trust"></div>
 <details style="margin-top:10px"><summary>Every deal</summary><div id="deals"></div></details>
</section>

<section>
 <h2>Log</h2><div class="log mono" id="log"></div>
</section>

<section>
 <details><summary>Roster</summary>
  <p class="meta">Up to 8 names, 8 letters each. Change only in the lobby or after a game.
  Each scanner picks its name (hold the trigger while switching on).</p>
  <div class="grid2" id="roster"></div>
  <div class="row" style="margin-top:10px"><button class="go" onclick="saveRoster()">Save roster</button></div>
 </details>
</section>

<section>
 <details><summary>Scanners</summary><div id="scanners" style="margin-top:8px"></div></details>
</section>

<section>
 <details><summary>Settings</summary>
  <div class="set" id="settings" style="margin-top:10px"></div>
  <div class="row" style="margin-top:10px"><button class="go" onclick="saveSettings()">Save settings</button>
  <button class="small" onclick="if(confirm('Put every setting back to the default?'))cmd('defaults')">Defaults</button></div>
 </details>
</section>

<script>
let S=null, meta=[], rosterDirty=false, setDirty=false, failCount=0;
const $=id=>document.getElementById(id);
const esc=s=>String(s).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
const mmss=s=>{s=Math.max(0,Math.ceil(s));return Math.floor(s/60)+':'+String(s%60).padStart(2,'0')};
const battPct=mv=>mv?Math.max(0,Math.min(100,Math.round((mv-3300)/9))):null;

async function post(url,data){
 const r=await fetch(url,{method:'POST',body:new URLSearchParams(data)});
 const t=await r.text(); if(!r.ok) alert(t); poll(); return r.ok;
}
function cmd(c,extra){return post('/api/cmd',Object.assign({do:c},extra||{}))}
function setOne(k,v){return post('/api/settings',{[k]:v})}

async function poll(){
 try{
  const r=await fetch('/api/state',{cache:'no-store'}); S=await r.json();
  failCount=0; $('conn').textContent='live'; $('conn').className='';
  render();
 }catch(e){ if(++failCount>2){$('conn').textContent='OFFLINE: join the hub Wi-Fi';$('conn').className='bad';} }
}

function render(){
 if(!S) return;
 const ph=S.phase, spoil=$('spoil').checked||ph==='ENDED';
 $('phase').textContent=ph; $('phase').className='badge '+ph.split(' ')[0];
 $('round').textContent=S.round?('Round '+S.round):'';
 $('leftLbl').textContent=ph==='POWER UP'?'Vote closes':'Next POWER UP';
 $('left').textContent=(ph==='HUNT'||ph==='POWER UP')?mmss(S.left):'--:--';
 $('gtime').textContent=mmss(S.gameTime);
 $('beacon').innerHTML=S.dropped?'<span class="amber">DROPPED</span>':'FULL';
 $('winBox').classList.toggle('hide',!S.winner);
 if(S.winner) $('winner').textContent=S.winner+' FOUND THE SHUTTLE';
 if(document.activeElement!==$('vol')) $('vol').value=S.settings.volume;

 const c=[];
 if(ph==='LOBBY') c.push(`<button class="go" onclick="cmd('start')">Start game</button>`);
 if(ph==='HUNT') c.push(`<button onclick="cmd('powerup')">POWER UP now</button>`);
 if(ph==='HUNT'||ph==='POWER UP') c.push(`<button class="warn" onclick="if(confirm('End the game now?'))cmd('end')">End game</button>`);
 if(ph==='ENDED') c.push(`<button class="go" onclick="cmd('start')">New game</button>`,`<button onclick="cmd('lobby')">Back to lobby</button>`);
 $('controls').innerHTML=c.join('');

 $('players').innerHTML=S.players.map((p,i)=>{
  const dot=!p.bound?'':(p.present?'on':'off');
  const status=!p.bound?'no scanner':(p.present?'here':'absent '+(p.seen>=0?mmss(p.seen):''));
  const b=battPct(p.batt);
  const tags=[];
  if(p.scan) tags.push('<span class="tag scan">SCANNING</span>');
  if(p.claim) tags.push('<span class="tag claim">CAN CLAIM</span>');
  else if(p.close) tags.push('<span class="tag close">CLOSE</span>');
  if(p.partner) tags.push(`<span class="tag">vs ${esc(p.partner)}</span>`);
  if(p.partner) tags.push(p.vote?(spoil?`<span class="tag ${p.vote==='STEAL'?'steal':'vote'}">${p.vote}</span>`:'<span class="tag vote">VOTED</span>'):'<span class="tag">no vote yet</span>');
  return `<div class="pl ${S.winner===p.name?'win':''}">
   <div><div class="pname"><span class="dot ${dot}"></span>${esc(p.name)}</div>
   <div class="meta">${status}${b!==null?' · batt '+b+'%':''}${p.bound?' · '+p.tag:''}</div></div>
   <div><div class="bank mono">${p.bank.toFixed(1)}s</div><div class="meta" style="text-align:right">signal ${p.pct}%</div></div>
   <div class="bar"><i class="${p.pct>=S.settings.firePct?'fire':''}" style="width:${p.pct}%"></i></div>
   <div class="tags">${tags.join('')}</div></div>`;
 }).join('')||'<p class="muted">No roster yet. Open Roster below.</p>';

 // trust report
 const showTrust=S.deals.length&&spoil;
 $('trustBox').classList.toggle('hide',!showTrust);
 if(showTrust) renderTrust();

 $('log').innerHTML=S.log.map(l=>'<div>'+esc(l)+'</div>').join('');

 $('scanners').innerHTML=S.scanners.length?'<table><tr><th>Scanner</th><th>Name</th><th>Batt</th><th>Seen</th><th>Hub hears</th></tr>'+
  S.scanners.map(x=>{const nm=x.slot>=0&&S.players[x.slot]?S.players[x.slot].name:'-';
   const owner=x.slot>=0&&S.players[x.slot]&&S.players[x.slot].tag===x.tag;
   return `<tr><td class="mono">${x.tag}</td><td>${esc(nm)}${x.slot>=0&&!owner?' <span class="red">(taken)</span>':''}</td>
   <td>${battPct(x.batt)??'-'}%</td><td>${mmss(x.seen)} ago</td><td>${x.hubDbm} dBm</td></tr>`}).join('')+'</table>'+
  '<div class="row" style="margin-top:8px">'+S.players.filter(p=>p.bound).map(p=>`<button class="small" onclick="if(confirm('Free the name ${esc(p.name)} so another scanner can take it?'))cmd('unbind',{slot:${S.players.indexOf(p)}})">Free ${esc(p.name)}</button>`).join('')+'</div>'
  :'<p class="muted">No scanners heard yet.</p>';

 const editing=el=>el.contains(document.activeElement);
 if(!rosterDirty&&!editing($('roster'))) $('roster').innerHTML=[...Array(8)].map((_,i)=>
  `<input type="text" maxlength="8" placeholder="Player ${i+1}" value="${esc(S.players[i]?S.players[i].name:'')}" onfocus="rosterDirty=true" oninput="rosterDirty=true" autocapitalize="characters">`).join('');
 if(!setDirty&&!editing($('settings'))&&meta.length) $('settings').innerHTML=meta.map(m=>
  `<label for="s_${m.key}">${esc(m.label)}</label><input type="number" id="s_${m.key}" min="${m.lo}" max="${m.hi}" value="${S.settings[m.key]}" onfocus="setDirty=true" oninput="setDirty=true">`).join('');
}

function renderTrust(){
 const n=S.players.map(p=>p.name), name=i=>i<0?'???':n[i];
 const rows=S.players.map((p,i)=>{
  let robbedBy={},robbed={},kept=0;
  S.deals.forEach(d=>{
   [[d.a,d.b,d.ca,d.cb],[d.b,d.a,d.cb,d.ca]].forEach(([me,them,cm,ct])=>{
    if(me!==i) return;
    if(cm===1&&ct===2) robbedBy[name(them)]=(robbedBy[name(them)]||0)+1;
    if(cm===2&&ct===1) robbed[name(them)]=(robbed[name(them)]||0)+1;
    if(cm===1&&ct===1) kept++;
   });
  });
  const fmt=o=>Object.entries(o).map(([k,v])=>esc(k)+(v>1?' ×'+v:'')).join(', ')||'-';
  const total=p.shares+p.steals, trust=total?Math.round(100*p.shares/total):0;
  return `<tr><td><b>${esc(p.name)}</b></td><td>${trust}%</td><td>${p.shares}/${p.steals}${p.defaults?' <span class="muted">('+p.defaults+'*)</span>':''}</td>
  <td class="red">${fmt(robbedBy)}</td><td class="amber">${fmt(robbed)}</td><td class="mono">${p.scanUsed.toFixed(0)}s</td></tr>`;
 });
 $('trust').innerHTML='<div style="overflow-x:auto"><table><tr><th>Player</th><th>Trust</th><th>Share/Steal</th><th>Robbed by</th><th>Robbed</th><th>Scanned</th></tr>'+rows.join('')+'</table></div>';
 const ch=c=>c===1?'<span class="green">share</span>':'<span class="red">steal</span>';
 $('deals').innerHTML='<table><tr><th>R</th><th>Pair</th><th>Choices</th><th>Payoff</th></tr>'+S.deals.map(d=>
  `<tr><td>${d.r}</td><td>${esc(name(d.a))} / ${esc(name(d.b))}</td><td>${ch(d.ca)}${d.da?'*':''} / ${ch(d.cb)}${d.db?'*':''}</td><td class="mono">${d.pa>0?'+':''}${d.pa} / ${d.pb>0?'+':''}${d.pb}</td></tr>`).join('')+
  '</table><p class="meta">Share/Steal (n*) = n rounds without a vote. * = didn\'t vote, default used. ??? = the hub, when the player count is odd.</p>';
}

async function saveRoster(){
 const names=[...$('roster').querySelectorAll('input')].map(x=>x.value.trim());
 const d={}; names.forEach((v,i)=>d['n'+i]=v);
 if(await post('/api/roster',d)) rosterDirty=false;
}
async function saveSettings(){
 const d={}; meta.forEach(m=>d[m.key]=$('s_'+m.key).value);
 if(await post('/api/settings',d)) setDirty=false;
}
fetch('/api/meta').then(r=>r.json()).then(m=>{meta=m;render()});
poll(); setInterval(poll,1000);
</script>
</body></html>)HTML";
