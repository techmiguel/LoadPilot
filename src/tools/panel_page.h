// Página del panel, embebida en el firmware. Consulta /api/state cada 3 s.
#pragma once
#include <Arduino.h>

const char PANEL_PAGE[] PROGMEM = R"HTML(<!doctype html>
<html lang="es"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Panel del inversor</title>
<style>
:root{--bg:#f4f5f7;--card:#fff;--fg:#1c1f24;--mute:#6b7280;--line:#e5e7eb;
--ok:#15803d;--warn:#b45309;--bad:#b91c1c;--info:#1d4ed8;--bar:#e5e7eb}
@media(prefers-color-scheme:dark){:root{--bg:#0f1115;--card:#181b21;--fg:#e8eaed;--mute:#9aa0a8;
--line:#2a2e36;--ok:#4ade80;--warn:#fbbf24;--bad:#f87171;--info:#60a5fa;--bar:#2a2e36}}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--fg);
font:15px/1.4 system-ui,-apple-system,Segoe UI,Roboto,sans-serif}
main{max-width:900px;margin:0 auto;padding:16px}
header{display:flex;flex-wrap:wrap;align-items:center;gap:8px 12px;margin-bottom:14px}
h1{font-size:19px;margin:0;flex:1}
.badge{padding:4px 12px;border-radius:999px;font-weight:700;font-size:13px;color:#fff;background:var(--mute)}
.status{font-size:13px;color:var(--mute);width:100%}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:12px}
.card{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:14px}
.card h2{font-size:12px;letter-spacing:.06em;text-transform:uppercase;color:var(--mute);margin:0 0 8px}
.big{font-size:34px;font-weight:700;font-variant-numeric:tabular-nums}
.big small{font-size:16px;font-weight:600;color:var(--mute);margin-left:3px}
.row{display:flex;justify-content:space-between;font-variant-numeric:tabular-nums;padding:2px 0}
.row span:first-child{color:var(--mute)}
.bar{height:8px;background:var(--bar);border-radius:4px;overflow:hidden;margin:8px 0 4px}
.bar i{display:block;height:100%;width:0;background:var(--ok);transition:width .4s}
.tag{font-size:11px;color:var(--warn);margin-left:4px}
.alarm{color:var(--bad);font-weight:600}
footer{margin-top:14px;font-size:12px;color:var(--mute)}
</style></head><body><main>
<header><h1>Panel del inversor</h1><span id="mode" class="badge">…</span>
<div id="status" class="status">Conectando…</div></header>
<div class="grid">
 <section class="card"><h2>Batería<span class="tag">SOC estimado por tensión</span></h2>
  <div class="big"><span id="soc">–</span><small>%</small></div>
  <div class="bar"><i id="socbar"></i></div>
  <div class="row"><span>SOC del inversor (no fiable)</span><span id="soc_inv">–</span></div>
  <div class="row"><span>Tensión</span><span id="bat_v">–</span></div>
  <div class="row"><span>Corriente</span><span id="bat_a">–</span></div>
  <div class="row"><span>Potencia aprox.</span><span id="bat_w">–</span></div></section>
 <section class="card"><h2>Consumo</h2>
  <div class="big"><span id="load_w">–</span><small>W</small></div>
  <div class="bar"><i id="loadbar"></i></div>
  <div class="row"><span>Aparente</span><span id="load_va">–</span></div>
  <div class="row"><span>Carga</span><span id="load_pct">–</span></div>
  <div class="row"><span>Salida</span><span id="out">–</span></div></section>
 <section class="card"><h2>Paneles solares<span class="tag">sin validar</span></h2>
  <div class="big"><span id="pv_w">–</span><small>W</small></div>
  <div class="row"><span>Tensión FV</span><span id="pv_v">–</span></div></section>
 <section class="card"><h2>Red eléctrica<span class="tag">sin validar</span></h2>
  <div class="big"><span id="grid_state">–</span></div>
  <div class="row"><span>Tensión</span><span id="grid_v">–</span></div>
  <div class="row"><span>Frecuencia</span><span id="grid_hz">–</span></div></section>
 <section class="card"><h2>Sistema</h2>
  <div class="row"><span>Temperatura</span><span id="temp">–</span></div>
  <div class="row"><span>Alarmas</span><span id="alarms">–</span></div>
  <div class="row"><span>Código de fallo</span><span id="fault">–</span></div>
  <div class="row"><span>Modo crudo</span><span id="vmode">–</span></div></section>
</div>
<footer id="foot"></footer>
</main><script>
const $=id=>document.getElementById(id);
const f=(v,d,u)=>v==null?'–':v.toFixed(d)+(u?' '+u:'');
const COLORS={BATERIA:'var(--info)',BYPASS:'var(--ok)',FALLO:'var(--bad)'};
const ALARMS=[[1,'fallo'],[2,'sobrecarga'],[4,'batería baja'],[8,'temperatura']];
async function tick(){
 try{
  const r=await fetch('/api/state',{cache:'no-store'});const s=await r.json();
  if(!s.ok){$('status').textContent='Esperando la primera lectura del inversor…';return;}
  $('mode').textContent=s.mode;$('mode').style.background=COLORS[s.mode]||'var(--mute)';
  const stale=s.age_s>15;
  $('status').textContent=(stale?'⚠ Datos antiguos: ':'Actualizado hace ')+s.age_s+' s';
  $('status').style.color=stale?'var(--bad)':'';
  $('soc').textContent=f(s.soc,0);
  $('socbar').style.width=(s.soc||0)+'%';
  $('soc_inv').textContent=f(s.soc_inv,0,'%');
  $('socbar').style.background=s.soc<30?'var(--bad)':s.soc<50?'var(--warn)':'var(--ok)';
  $('bat_v').textContent=f(s.bat_v,1,'V');
  $('bat_a').textContent=s.bat_a==null?'–':(s.bat_a>0?'+':'')+s.bat_a.toFixed(1)+' A '+(s.bat_a<0?'(descarga)':s.bat_a>0?'(carga)':'');
  $('bat_w').textContent=s.bat_v==null||s.bat_a==null?'–':Math.round(s.bat_v*s.bat_a)+' W';
  $('load_w').textContent=f(s.load_w,0);
  $('loadbar').style.width=Math.min(s.load_pct||0,100)+'%';
  $('load_va').textContent=f(s.load_va,0,'VA');
  $('load_pct').textContent=f(s.load_pct,0,'%');
  $('out').textContent=f(s.out_v,1,'V')+' · '+f(s.out_hz,1,'Hz');
  $('pv_w').textContent=f(s.pv_w,0);$('pv_v').textContent=f(s.pv_v,1,'V');
  const grid=s.grid_v!=null&&s.grid_v>80;
  $('grid_state').textContent=s.grid_v==null?'–':grid?'Hay red':'Sin red';
  $('grid_state').style.color=grid?'var(--ok)':'var(--bad)';
  $('grid_v').textContent=f(s.grid_v,1,'V');$('grid_hz').textContent=f(s.grid_hz,1,'Hz');
  $('temp').textContent=f(s.temp_c,0,'°C');
  const al=ALARMS.filter(a=>s.alarms&a[0]).map(a=>a[1]);
  $('alarms').textContent=al.length?al.join(', '):'ninguna';$('alarms').className=al.length?'alarm':'';
  $('fault').textContent=s.fault;$('vmode').textContent=s.vendor_mode;
  $('foot').textContent=s.driver+' · lecturas '+s.reads+' (fallidas '+s.fails+') · encendido hace '+Math.round(s.uptime_s/60)+' min';
 }catch(e){$('status').textContent='⚠ Sin conexión con el panel';$('status').style.color='var(--bad)';}
}
tick();setInterval(tick,3000);
</script></body></html>)HTML";
