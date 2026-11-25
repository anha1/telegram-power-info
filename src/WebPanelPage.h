#ifndef WEBPANELPAGE_H
#define WEBPANELPAGE_H

#include <Arduino.h>

// The web panel page: dashboard, subscribers, settings, service. Stored in
// flash and streamed with send_P, so it costs no RAM. Self-contained (no
// external resources): in the setup access point there is no internet. All
// data goes through the JSON API in WebPanel.cpp.
//
// Subscriber names come from Telegram users: they are only ever inserted as
// text (textContent), never as HTML.
static const char PANEL_PAGE[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Ye Svitlo</title>
<style>
:root{--bg:#f2f3f5;--card:#fff;--text:#1d1f23;--muted:#666;--line:#c8ccd2;--accent:#1f7a4d;--err:#b3261e;--off:#4a4f57}
@media (prefers-color-scheme:dark){:root{--bg:#16181b;--card:#22252a;--text:#e4e6ea;--muted:#9aa0a8;--line:#454a52;--accent:#3fae74;--err:#f2867e;--off:#3a3e45}}
*{box-sizing:border-box}[hidden]{display:none!important}
body{margin:0;padding:16px;background:var(--bg);color:var(--text);font:16px/1.4 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif}
main{max-width:720px;margin:0 auto}
h1{font-size:1.4em;margin:4px 0 12px}
h2{font-size:1.05em;margin:0 0 8px}
.card{background:var(--card);border-radius:10px;padding:14px 16px;margin:0 0 12px}
label{display:block;margin:12px 0 4px;font-weight:600}
input,select{width:100%;padding:9px 10px;font:inherit;color:inherit;background:var(--bg);border:1px solid var(--line);border-radius:6px}
small{display:block;margin-top:4px;color:var(--muted);font-size:.85em}
button,a.button{display:inline-block;padding:10px 16px;font:inherit;font-weight:600;border:0;border-radius:6px;background:var(--accent);color:#fff;cursor:pointer;text-decoration:none}
button:disabled{opacity:.5;cursor:default}
button.sec{padding:5px 10px;background:transparent;color:var(--accent);border:1px solid var(--line)}
button.danger{background:var(--err)}button.sec.danger{background:transparent;color:var(--err)}
nav{display:flex;flex-wrap:wrap;gap:6px;margin:0 0 12px}
nav button{background:var(--card);color:var(--text)}nav button.on{background:var(--accent);color:#fff}
.row{display:flex;gap:8px}.row input{flex:1}
dl{display:grid;grid-template-columns:auto 1fr;gap:4px 12px;margin:0}
dt{color:var(--muted)}dd{margin:0;overflow-wrap:anywhere}
.muted{color:var(--muted)}.err{color:var(--err)}.ok{color:var(--accent)}
.pw{background:var(--off);color:#fff}.pw.on{background:var(--accent)}
.pw .big{font-size:1.6em;font-weight:700}
.tw{overflow-x:auto}
table{width:100%;border-collapse:collapse}
th,td{text-align:left;padding:6px 4px;border-bottom:1px solid var(--line);vertical-align:middle}
th{color:var(--muted);font-weight:600;font-size:.9em}
td input{padding:5px 6px;min-width:5em}
td.act{white-space:nowrap;text-align:right}td.act button{margin-left:4px}
td.id{font-variant-numeric:tabular-nums;white-space:nowrap}
.pager{display:flex;align-items:center;justify-content:space-between;gap:8px;margin-top:10px}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:0 10px;align-items:end}
.grid label{margin-top:8px}.grid button{margin-top:8px}
p{margin:8px 0 0}
</style></head><body><main>
<h1>Ye Svitlo</h1>
<nav><button type="button" id="t-dash">Dashboard</button><button type="button" id="t-subs">Subscribers</button><button type="button" id="t-cfg">Settings</button><button type="button" id="t-svc">Service</button></nav>

<section id="dash" hidden>
<div class="card pw" id="pw"><div class="big" id="pwt">Loading...</div><div id="pws"></div></div>
<div class="card"><h2>Broadcast</h2><dl id="bc"><dt>Loading...</dt><dd></dd></dl></div>
<div class="card"><h2>Device</h2><dl id="dev"><dt>Loading...</dt><dd></dd></dl></div>
</section>

<section id="subs" hidden>
<div class="card"><h2>Subscribers</h2>
<div class="row"><input id="q" type="search" maxlength="47" placeholder="Name or chat id"><button type="button" id="qb">Search</button></div>
<p id="sm" class="muted"></p>
<div class="tw"><table><thead><tr><th>Chat id</th><th>Topic</th><th>Name</th><th></th></tr></thead><tbody id="sl"></tbody></table></div>
<div class="pager"><button type="button" class="sec" id="prev">Prev</button><span id="pi"></span><button type="button" class="sec" id="next">Next</button></div>
</div>
<div class="card"><h2>Add a subscriber</h2>
<form id="af" class="grid">
<label>Chat id<input name="chat_id" required inputmode="numeric" pattern="-?[0-9]+" maxlength="20"></label>
<label>Name<input name="name" maxlength="47" placeholder="Guest"></label>
<label>Topic id<input name="thread_id" inputmode="numeric" pattern="[0-9]*" maxlength="10" placeholder="Groups only"></label>
<button type="submit">Add</button>
</form>
<small>A group id starts with -100. Topic: in a link to a message in the topic, t.me/c/123/45/678, the topic id is 45; or send /setthread inside the topic. The name is updated by itself when the chat writes to the bot.</small>
<p id="am" role="status"></p>
</div>
</section>

<section id="cfg" hidden>
<form id="f">
<div class="card"><h2>WiFi</h2>
<label for="ssid">Network name</label>
<div class="row"><input id="ssid" name="ssid" maxlength="32" required autocomplete="off"><button type="button" id="scan">Scan</button></div>
<select id="nets" hidden></select>
<label for="wp">Password</label>
<input id="wp" name="wifi_password" type="password" maxlength="64" autocomplete="new-password">
<small id="wph">Empty for an open network.</small>
</div>
<div class="card"><h2>Telegram</h2>
<label for="tok">Bot token</label>
<input id="tok" name="bot_token" maxlength="63" autocomplete="off" spellcheck="false">
<small id="tokh">From @BotFather, looks like 123456789:AAE...</small>
<label for="adm">Admin chat id</label>
<input id="adm" name="admin_chat_id" inputmode="numeric" maxlength="20">
<small>Your Telegram user id, enables the admin commands. Empty: no admin.</small>
<label for="loc">Location</label>
<input id="loc" name="location" maxlength="95" required>
<small>Ends the /start greeting "Привіт, я бот який підкаже чи є світло ...", e.g. "в Добрій Оселі".</small>
</div>
<div class="card"><h2>Device</h2>
<label for="ppw">Panel password</label>
<input id="ppw" name="panel_password" type="password" maxlength="32" autocomplete="new-password">
<small>4..32 characters. Protects this page on your home network, user name "admin".</small>
<label for="host">Hostname</label>
<input id="host" name="hostname" maxlength="32" required pattern="[a-z0-9]([a-z0-9\-]*[a-z0-9])?">
<small>The page address becomes http://hostname.local</small>
</div>
<button type="submit" id="save">Save</button>
<small>A new location applies at once. Any other change reboots the device.</small>
<p id="msg" role="status"></p>
</form>
</section>

<section id="svc" hidden>
<div class="card"><h2>Export subscribers</h2>
<p class="muted">Downloads the whole list as a JSON file, e.g. as a backup.</p>
<p><a class="button" href="/api/subscribers/export" download>Download</a></p>
</div>
<div class="card"><h2>Import subscribers</h2>
<p class="muted">Merges a file made by Export into the list: new chats are added, chats already in the list get the name and topic from the file. Nobody is removed.</p>
<p><input type="file" id="imf" accept=".json,application/json"></p>
<p><button type="button" id="imb">Import</button></p>
<p id="imm" role="status"></p>
</div>
<div class="card"><h2>Reboot</h2>
<p class="muted">A running broadcast continues after the reboot.</p>
<p><button type="button" class="danger" id="rb">Reboot</button></p>
<p id="rbm" role="status"></p>
</div>
</section>
</main>
<script>
const $=id=>document.getElementById(id),f=$('f'),TABS=['dash','subs','cfg','svc'];
let cfg={},subPage=1,subQ='';
function el(tag,props,...kids){const e=document.createElement(tag);Object.assign(e,props||{});e.append(...kids);return e}
function row(k,v){return [el('dt',{textContent:k}),el('dd',{textContent:v})]}
function btn(text,onclick,cls){return el('button',{type:'button',textContent:text,onclick,className:cls||'sec'})}
function say(id,cls,text){const m=$(id);m.className=cls;m.textContent=text}
async function getJson(u){const r=await fetch(u,{cache:'no-store'});if(!r.ok)throw new Error('HTTP '+r.status);return r.json()}
async function post(u,body,json){
 const h={'X-Requested-With':'fetch'};if(json)h['Content-Type']='application/json';
 const r=await fetch(u,{method:'POST',headers:h,body:json?JSON.stringify(body):new URLSearchParams(body)});
 let j={};try{j=await r.json()}catch(e){}
 if(!r.ok||j.ok===false)throw new Error(j.error||('HTTP '+r.status));
 return j}
function dur(s){s=Math.max(0,Math.floor(s));const d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);return (d?d+'d ':'')+h+'h '+m+'m'}
function when(t){return new Date(t*1000).toLocaleString()}
function kb(b){return Math.round(b/1024)+' KB'}

function show(t){
 if(!TABS.includes(t))t='dash';
 for(const x of TABS){$(x).hidden=x!==t;$('t-'+x).className=x===t?'on':''}
 history.replaceState(null,'','#'+t);
 if(t==='dash')loadStatus();
 if(t==='subs')loadSubs();
}
for(const x of TABS)$('t-'+x).onclick=()=>show(x);

async function loadStatus(){
 try{
  const s=await getJson('/api/status'),p=s.power,b=s.broadcast,w=s.wifi;
  if(!p.known){
   $('pw').className='card pw';$('pwt').textContent='Power: unknown';
   $('pws').textContent=s.time_synced?'The saved power state is not valid':'Waiting for the clock (NTP): power is tracked once the time is set';
  }else{
   $('pw').className='card pw'+(p.on?' on':'');$('pwt').textContent=p.on?'Power is on':'Power is off';
   $('pws').textContent='For '+dur(s.time-p.since)+', since '+when(p.since)+(p.pin!==p.on?'. The sensor shows a change, waiting for it to settle.':'');
  }
  const r=[];
  if(b.active){
   const phase={groups:'groups',private:'private chats',retry:'retry pass '+b.retry_pass}[b.phase]||b.phase;
   r.push(row('Now','Sending to '+phase+', slot '+b.cursor+' of '+b.slots));
   r.push(row('Progress','sent '+b.sent+', not delivered '+b.failed+', removed '+b.removed));
   if(b.paused_s)r.push(row('Paused',b.paused_s+' s (rate limit or network)'));
  }else r.push(row('Now','Idle'));
  if(b.last){const l=b.last;
   r.push(row('Last',(l.cancelled?'Cancelled by a newer one':'Done')+(l.ended_at?', '+when(l.ended_at):'')));
   r.push(row('Result','sent '+l.sent+', not delivered '+l.failed+', removed '+l.removed));
  }
  $('bc').replaceChildren(...r.flat());
  const d=[];
  d.push(row('WiFi',!w.configured?'Not configured':w.connected?w.ssid+' ('+w.ip+', '+w.rssi+' dBm)':'Connecting to '+w.ssid+'...'));
  d.push(row('Setup network',s.ap.active?s.ap.ssid+' ('+s.ap.clients+' connected)':'Off'));
  d.push(row('Clock',s.time_synced?when(s.time):'Waiting for the network'));
  d.push(row('Telegram',s.telegram));
  d.push(row('Subscribers',s.subscribers.count+' of '+s.subscribers.capacity));
  if(s.storage)d.push(row('Storage',kb(s.storage.used)+' of '+kb(s.storage.total)+' used'));
  d.push(row('Uptime',dur(s.uptime_s)));
  d.push(row('Free heap',s.free_heap+' bytes, largest block '+s.max_block));
  $('dev').replaceChildren(...d.flat());
 }catch(e){$('dev').replaceChildren(...row('Status','Unavailable ('+e.message+')'))}
}

async function loadSubs(){
 try{
  const r=await getJson('/api/subscribers?page='+subPage+'&q='+encodeURIComponent(subQ));
  subPage=r.page;
  $('sm').textContent=(subQ?r.matched+' found. ':'')+r.total+' subscribers ('+r.groups+' groups), limit '+r.capacity+'.';
  $('sl').replaceChildren(...(r.items.length?r.items.map(subRow):[el('tr',{},el('td',{colSpan:4,className:'muted',textContent:subQ?'Nothing found':'No subscribers yet'}))]));
  $('pi').textContent='Page '+r.page+' of '+r.pages;$('prev').disabled=r.page<=1;$('next').disabled=r.page>=r.pages;
 }catch(e){$('sm').textContent='Could not load the list: '+e.message}
}
function subRow(s){
 const tr=el('tr'),isGroup=s.id[0]==='-';
 const view=()=>tr.replaceChildren(el('td',{className:'id',textContent:s.id}),el('td',{textContent:s.thread||''}),el('td',{textContent:s.name}),
  el('td',{className:'act'},btn('Edit',edit),btn('Remove',remove,'sec danger')));
 const edit=()=>{
  const t=el('input',{value:s.thread||'',inputMode:'numeric',maxLength:10,disabled:!isGroup,placeholder:isGroup?'None':''}),n=el('input',{value:s.name,maxLength:47});
  const save=async()=>{try{await post('/api/subscribers/update',{chat_id:s.id,name:n.value,thread_id:t.value});loadSubs()}catch(e){alert('Not saved: '+e.message)}};
  tr.replaceChildren(el('td',{className:'id',textContent:s.id}),el('td',{},t),el('td',{},n),el('td',{className:'act'},btn('Save',save),btn('Cancel',view)));
  n.focus();
 };
 const remove=async()=>{
  if(!confirm('Remove '+s.name+' ('+s.id+') from the subscribers?'))return;
  try{await post('/api/subscribers/remove',{chat_id:s.id});loadSubs()}catch(e){alert('Not removed: '+e.message)}
 };
 view();return tr;
}
function search(){subQ=$('q').value.trim();subPage=1;loadSubs()}
$('qb').onclick=search;$('q').onkeydown=e=>{if(e.key==='Enter')search()};
$('prev').onclick=()=>{subPage--;loadSubs()};$('next').onclick=()=>{subPage++;loadSubs()};
$('af').onsubmit=async e=>{
 e.preventDefault();
 try{await post('/api/subscribers/add',new FormData(e.target));say('am','ok','Added.');e.target.reset();loadSubs()}
 catch(err){say('am','err','Not added: '+err.message)}
};

async function loadConfig(){
 cfg=await getJson('/api/config');
 f.ssid.value=cfg.ssid;f.admin_chat_id.value=cfg.admin_chat_id;f.location.value=cfg.location;f.hostname.value=cfg.hostname;
 f.wifi_password.value=f.bot_token.value=f.panel_password.value='';
 if(cfg.has_wifi_password)$('wph').textContent='Saved. Leave empty to keep it (an open network if you change the network name).';
 if(cfg.has_token){f.bot_token.placeholder='Saved, leave empty to keep';f.bot_token.required=false;$('tokh').textContent='Leave empty to keep the saved token.'}else f.bot_token.required=true;
 if(cfg.has_panel_password){f.panel_password.placeholder='Saved, leave empty to keep';f.panel_password.required=false}else f.panel_password.required=true;
}
$('scan').onclick=async()=>{
 const b=$('scan');b.disabled=true;b.textContent='...';
 try{
  let r;for(let i=0;i<20;i++){r=await getJson('/api/scan');if(!r.scanning)break;await new Promise(x=>setTimeout(x,1500))}
  const n=$('nets');n.replaceChildren(new Option((r.networks||[]).length?'Choose a network':'No networks found',''));
  for(const w of r.networks||[])n.add(new Option(w.ssid+'  ('+w.rssi+' dBm'+(w.open?', open':'')+')',w.ssid));
  n.hidden=false;
 }catch(e){alert('Scan failed: '+e.message)}
 b.disabled=false;b.textContent='Scan';
};
$('nets').onchange=e=>{if(e.target.value)f.ssid.value=e.target.value};
f.onsubmit=async e=>{
 e.preventDefault();
 const b=$('save');b.disabled=true;say('msg','','Saving...');
 try{
  const j=await post('/api/config',new FormData(f));
  if(!j.restart){say('msg','ok','Saved.'+(j.warning?' '+j.warning:''));b.disabled=false;loadConfig();return}
  say('msg','ok','Saved, the device is rebooting. '+(j.warning?j.warning+' ':'')+'Connect to your WiFi and open http://'+j.hostname+'.local (or the IP your router gave it). If the device can not join the network, hold the FLASH button for 5-15 s to open the setup network again.');
 }catch(err){say('msg','err','Not saved: '+err.message);b.disabled=false}
};

$('imb').onclick=async()=>{
 const file=$('imf').files[0];if(!file){say('imm','err','Choose a file first.');return}
 let list;
 try{const d=JSON.parse(await file.text());list=Array.isArray(d)?d:d.subscribers;if(!Array.isArray(list))throw 0}
 catch(e){say('imm','err','This is not a subscriber export file.');return}
 const seen=new Set(),items=[];let bad=0;
 for(const s of list){
  const id=String(s&&s.chat_id!=null?s.chat_id:'').trim(),t=Number(s&&s.thread_id||0);
  if(!/^-?[0-9]{1,19}$/.test(id)||/^-?0+$/.test(id)||seen.has(id)||!Number.isInteger(t)||t<0||t>2147483647||(t&&id[0]!=='-')){bad++;continue}
  seen.add(id);items.push({chat_id:id,thread_id:t,name:typeof s.name==='string'?s.name:''});
 }
 if(!confirm('Import '+items.length+' subscribers'+(bad?' ('+bad+' invalid or repeated records skipped)':'')+'?'))return;
 const b=$('imb'),c={added:0,updated:0,unchanged:0,skipped:bad,full:0,failed:0};b.disabled=true;
 const total=()=>'added '+c.added+', updated '+c.updated+', unchanged '+c.unchanged+', skipped '+c.skipped+(c.full?', no room for '+c.full:'')+(c.failed?', failed '+c.failed:'');
 try{
  for(let i=0;i<items.length;i+=20){
   say('imm','','Importing... '+i+' of '+items.length);
   const r=await post('/api/subscribers/import',items.slice(i,i+20),true);
   for(const k in c)c[k]+=r[k]||0;
  }
  say('imm',c.full||c.failed?'err':'ok','Done: '+total()+'.');
 }catch(e){say('imm','err','Stopped: '+e.message+'. So far: '+total()+'.')}
 b.disabled=false;
};
$('rb').onclick=async()=>{
 if(!confirm('Reboot the device?'))return;
 try{await post('/api/reboot',{});say('rbm','ok','Rebooting, the page reloads in 20 s.');setTimeout(()=>location.reload(),20000)}
 catch(e){say('rbm','err','Failed: '+e.message)}
};

loadConfig().then(()=>show(location.hash?location.hash.slice(1):(!cfg.ssid||!cfg.has_token?'cfg':'dash')))
 .catch(e=>{show('cfg');say('msg','err','Could not load the settings: '+e.message)});
setInterval(()=>{if(!$('dash').hidden)loadStatus()},5000);
</script></body></html>)rawliteral";

#endif
