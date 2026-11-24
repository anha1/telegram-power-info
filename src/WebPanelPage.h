#ifndef WEBPANELPAGE_H
#define WEBPANELPAGE_H

#include <Arduino.h>

// The setup page. Stored in flash and streamed with send_P, so it costs no
// RAM. Self-contained (no external resources): in the setup access point there
// is no internet. All data goes through the JSON API in WebPanel.cpp.
static const char SETUP_PAGE[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Ye Svitlo setup</title>
<style>
:root{--bg:#f2f3f5;--card:#fff;--text:#1d1f23;--muted:#666;--line:#c8ccd2;--accent:#1f7a4d;--err:#b3261e}
@media (prefers-color-scheme:dark){:root{--bg:#16181b;--card:#22252a;--text:#e4e6ea;--muted:#9aa0a8;--line:#454a52;--accent:#3fae74;--err:#f2867e}}
*{box-sizing:border-box}
body{margin:0;padding:16px;background:var(--bg);color:var(--text);font:16px/1.4 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif}
main{max-width:480px;margin:0 auto}
h1{font-size:1.4em;margin:4px 0 12px}
h2{font-size:1.05em;margin:0 0 8px}
section{background:var(--card);border-radius:10px;padding:14px 16px;margin:0 0 12px}
label{display:block;margin:12px 0 4px;font-weight:600}
input,select{width:100%;padding:9px 10px;font:inherit;color:inherit;background:var(--bg);border:1px solid var(--line);border-radius:6px}
small{display:block;margin-top:4px;color:var(--muted);font-size:.85em}
button{padding:10px 16px;font:inherit;font-weight:600;border:0;border-radius:6px;background:var(--accent);color:#fff;cursor:pointer}
button:disabled{opacity:.6;cursor:default}
.row{display:flex;gap:8px}.row input{flex:1}
dl{display:grid;grid-template-columns:auto 1fr;gap:4px 12px;margin:0}
dt{color:var(--muted)}dd{margin:0;overflow-wrap:anywhere}
#msg{margin:12px 0 0}.err{color:var(--err)}.ok{color:var(--accent)}
</style></head><body><main>
<h1>Ye Svitlo setup</h1>
<section><h2>Status</h2><dl id="st"><dt>Loading...</dt><dd></dd></dl></section>
<form id="f">
<section><h2>WiFi</h2>
<label for="ssid">Network name</label>
<div class="row"><input id="ssid" name="ssid" maxlength="32" required autocomplete="off"><button type="button" id="scan">Scan</button></div>
<select id="nets" hidden></select>
<label for="wp">Password</label>
<input id="wp" name="wifi_password" type="password" maxlength="64" autocomplete="new-password">
<small id="wph">Empty for an open network.</small>
</section>
<section><h2>Telegram</h2>
<label for="tok">Bot token</label>
<input id="tok" name="bot_token" maxlength="63" autocomplete="off" spellcheck="false">
<small id="tokh">From @BotFather, looks like 123456789:AAE...</small>
<label for="adm">Admin chat id</label>
<input id="adm" name="admin_chat_id" inputmode="numeric" maxlength="20">
<small>Your Telegram user id, enables the admin commands. Empty: no admin.</small>
<label for="loc">Location</label>
<input id="loc" name="location" maxlength="95" required>
<small>Ends the /start greeting "Привіт, я бот який підкаже чи є світло ...", e.g. "в Добрій Оселі".</small>
</section>
<section><h2>Device</h2>
<label for="pp">Panel password</label>
<input id="pp" name="panel_password" type="password" maxlength="32" autocomplete="new-password">
<small id="pph">4..32 characters. Protects this page on your home network, user name "admin".</small>
<label for="host">Hostname</label>
<input id="host" name="hostname" maxlength="32" required pattern="[a-z0-9]([a-z0-9\-]*[a-z0-9])?">
<small>The page address becomes http://hostname.local</small>
</section>
<button type="submit" id="save">Save and reboot</button>
<p id="msg" role="status"></p>
</form>
</main>
<script>
const $=id=>document.getElementById(id),f=$('f');
let cfg={};
function row(k,v){const t=document.createElement('dt'),d=document.createElement('dd');t.textContent=k;d.textContent=v;return [t,d]}
async function getJson(u){const r=await fetch(u,{cache:'no-store'});if(!r.ok)throw new Error('HTTP '+r.status);return r.json()}
function uptime(s){const d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);return (d?d+'d ':'')+h+'h '+m+'m'}
async function loadStatus(){
 try{
  const s=await getJson('/api/status'),w=s.wifi,r=[];
  r.push(row('WiFi',!w.configured?'Not configured':w.connected?w.ssid+' ('+w.ip+', '+w.rssi+' dBm)':'Connecting to '+w.ssid+'...'));
  r.push(row('Setup network',s.ap.active?s.ap.ssid+' ('+s.ap.clients+' connected)':'Off'));
  r.push(row('Clock',s.time_synced?'Synced':'Waiting for the network'));
  r.push(row('Telegram',s.telegram));
  r.push(row('Uptime',uptime(s.uptime_s)));
  r.push(row('Free heap',s.free_heap+' bytes'));
  $('st').replaceChildren(...r.flat());
 }catch(e){$('st').replaceChildren(...row('Status','Unavailable ('+e.message+')'))}
}
async function loadConfig(){
 cfg=await getJson('/api/config');
 f.ssid.value=cfg.ssid;f.admin_chat_id.value=cfg.admin_chat_id;f.location.value=cfg.location;f.hostname.value=cfg.hostname;
 if(cfg.has_wifi_password)$('wph').textContent='Saved. Leave empty to keep it (an open network if you change the network name).';
 if(cfg.has_token){f.bot_token.placeholder='Saved, leave empty to keep';$('tokh').textContent='Leave empty to keep the saved token.'}else f.bot_token.required=true;
 if(cfg.has_panel_password){f.panel_password.placeholder='Saved, leave empty to keep'}else f.panel_password.required=true;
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
 const m=$('msg'),b=$('save');b.disabled=true;m.className='';m.textContent='Saving...';
 try{
  const r=await fetch('/api/config',{method:'POST',body:new URLSearchParams(new FormData(f))}),j=await r.json();
  if(!j.ok)throw new Error(j.error||('HTTP '+r.status));
  m.className='ok';
  m.textContent='Saved, the device is rebooting. '+(j.warning?j.warning+' ':'')+'Connect to your WiFi and open http://'+j.hostname+'.local (or the IP your router gave it). If the device can not join the network, hold the FLASH button for 5-15 s to open this setup network again.';
 }catch(err){m.className='err';m.textContent='Not saved: '+err.message;b.disabled=false}
};
loadConfig().catch(e=>{$('msg').className='err';$('msg').textContent='Could not load the settings: '+e.message});
loadStatus();setInterval(loadStatus,5000);
</script></body></html>)rawliteral";

#endif
