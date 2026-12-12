#pragma once
#include <pgmspace.h>

static const char INDEX_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="pt-BR">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>Sophia Radar Sentry</title>
<style>
  :root{--bg:#061009;--panel:#0c1c12;--line:#1e4d2b;--green:#22ff66;--amber:#ffaa00;--red:#ff3b30;--dim:#6f8f79;--txt:#e6f4ea;}
  *{box-sizing:border-box;font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;}
  body{margin:0;background:var(--bg);color:var(--txt);padding:10px;}
  .wrap{max-width:960px;margin:0 auto;display:grid;gap:10px;}
  .hdr{display:flex;justify-content:space-between;align-items:center;background:var(--panel);border:1px solid var(--line);border-radius:8px;padding:10px 12px;}
  .hdr.alert{background:#3a0909;border-color:var(--red);}
  .title{font-weight:700;color:var(--green);letter-spacing:1px;font-size:15px;}
  .badge{font-size:12px;padding:3px 8px;border-radius:99px;background:#132a1b;color:var(--green);border:1px solid var(--line);}
  .badge.alert{background:#520d0d;color:#fff;border-color:var(--red);}
  .grid{display:grid;grid-template-columns:1fr;gap:10px;}
  @media(min-width:740px){.grid{grid-template-columns:1fr 1fr;}}
  .card{background:var(--panel);border:1px solid var(--line);border-radius:8px;padding:10px;}
  .card h3{margin:0 0 8px 0;font-size:13px;color:var(--amber);display:flex;justify-content:space-between;align-items:center;}
  canvas{width:100%;height:auto;background:#040b06;border:1px solid var(--line);border-radius:6px;display:block;}
  .cambox{position:relative;background:#000;border:1px solid var(--line);border-radius:6px;overflow:hidden;min-height:200px;display:flex;align-items:center;justify-content:center;}
  .cambox img{width:100%;height:auto;display:block;}
  .camoff{color:var(--dim);font-size:13px;padding:20px;text-align:center;}
  .targets{display:grid;grid-template-columns:repeat(3,1fr);gap:6px;margin-top:8px;}
  .tbox{background:#07130b;border:1px solid var(--line);border-radius:6px;padding:6px;font-size:11px;}
  .tbox.al{border-color:var(--red);background:#250909;}
  .tbox.ign{border-color:#555;color:#8c9690;}
  .ctrls{display:grid;gap:8px;margin-top:8px;}
  .row{display:flex;flex-wrap:wrap;gap:6px;align-items:center;justify-content:space-between;background:#07130b;border:1px solid var(--line);border-radius:6px;padding:8px;}
  .lbl{font-size:12px;color:var(--txt);}
  .lbl b{color:var(--green);}
  .btns{display:flex;gap:6px;flex-wrap:wrap;}
  button{background:#12301d;color:var(--txt);border:1px solid var(--line);border-radius:6px;padding:6px 11px;font-size:12px;font-weight:600;cursor:pointer;}
  button:active{transform:scale(.97);}
  button.on{background:#1d5c32;border-color:var(--green);color:#fff;}
  button.warn{background:#472d06;border-color:var(--amber);color:#ffd27d;}
</style>
</head>
<body>
<div class="wrap">
  <div id="hdr" class="hdr">
    <div class="title">SOPHIA RADAR SENTRY</div>
    <div id="stBadge" class="badge">CONECTANDO...</div>
  </div>

  <div class="grid">
    <div class="card">
      <h3>
        <span>RADAR MILITAR 24 GHz</span>
        <span id="radInfo" style="color:#9ad7ab;font-weight:400;">--</span>
      </h3>
      <canvas id="radar" width="360" height="250"></canvas>
      <div class="targets" id="tList"></div>
    </div>

    <div class="card">
      <h3>
        <span>C&Acirc;MERA OV3660 AO VIVO</span>
        <button id="btnCam" onclick="toggleStream()">Pausar V&iacute;deo</button>
      </h3>
      <div class="cambox">
        <img id="camImg" alt="Streaming OV3660">
        <div id="camOff" class="camoff" style="display:none;">V&iacute;deo pausado. Toque em Ligar V&iacute;deo para retomar.</div>
      </div>
      <div class="ctrls">
        <div class="row">
          <div class="lbl">Zona Morta (M&iacute;n): <b id="vMin">0.75 m</b></div>
          <div class="btns">
            <button onclick="stepCfg('min',-0.25)">-0.25m</button>
            <button onclick="stepCfg('min',0.25)">+0.25m</button>
          </div>
        </div>
        <div class="row">
          <div class="lbl">Zona Alerta (M&aacute;x): <b id="vMax">3.0 m</b></div>
          <div class="btns">
            <button onclick="stepCfg('max',-0.5)">-0.5m</button>
            <button onclick="stepCfg('max',0.5)">+0.5m</button>
          </div>
        </div>
        <div class="row">
          <div class="btns">
            <button id="bScale" onclick="cycleScale()">Escala: 6m</button>
            <button id="bAuto" onclick="toggleBool('auto')">AutoCam: OFF</button>
            <button id="bMute" onclick="toggleBool('mute')">Som: ON</button>
            <button id="bMir" onclick="toggleBool('mirror')">Eixo X: NOR</button>
          </div>
        </div>
      </div>
    </div>
  </div>
</div>

<script>
var st = {connected:false, scaleM:6, minM:0.75, maxM:3, autoCam:false, mute:false, mirrorX:false, alertNow:false, holdRem:0, targets:[]};
var streamOn = true;
var sweep = -60, sdir = 4;
var streamUrl = 'http://' + location.hostname + ':81/stream';
var camImg = document.getElementById('camImg');
var camOff = document.getElementById('camOff');

function applyStream(){
  if(streamOn){
    camImg.style.display = 'block';
    camOff.style.display = 'none';
    camImg.src = streamUrl + '?t=' + Date.now();
    document.getElementById('btnCam').innerHTML = 'Pausar V&iacute;deo';
  } else {
    camImg.src = '';
    camImg.style.display = 'none';
    camOff.style.display = 'block';
    document.getElementById('btnCam').innerHTML = 'Ligar V&iacute;deo';
  }
}

function toggleStream(){
  streamOn = !streamOn;
  applyStream();
}

function sendCfg(qs){
  fetch('/api/config?' + qs).catch(function(){});
}

function stepCfg(k, d){
  if(k === 'min'){
    var nv = Math.max(0, Math.min(st.maxM - 0.25, +(st.minM + d).toFixed(2)));
    sendCfg('min=' + nv);
  } else {
    var nv2 = Math.max(0.5, Math.min(st.scaleM, +(st.maxM + d).toFixed(2)));
    sendCfg('max=' + nv2);
  }
}

function cycleScale(){
  var ns = st.scaleM < 4 ? 6 : (st.scaleM < 7 ? 8 : 3);
  sendCfg('scale=' + ns);
}

function toggleBool(k){
  if(k === 'auto') sendCfg('auto=' + (st.autoCam ? 0 : 1));
  if(k === 'mute') sendCfg('mute=' + (st.mute ? 0 : 1));
  if(k === 'mirror') sendCfg('mirror=' + (st.mirrorX ? 0 : 1));
}

function drawRadar(){
  var c = document.getElementById('radar');
  var ctx = c.getContext('2d');
  var W = c.width, H = c.height, cx = W / 2, cy = H - 22, R = 205;
  ctx.fillStyle = '#040b06';
  ctx.fillRect(0, 0, W, H);

  var aStart = -Math.PI / 2 - Math.PI / 3;
  var aEnd   = -Math.PI / 2 + Math.PI / 3;

  if(st.minM > 0 && st.minM <= st.scaleM){
    var rMin = (st.minM / st.scaleM) * R;
    ctx.beginPath();
    ctx.moveTo(cx, cy);
    ctx.arc(cx, cy, rMin, aStart, aEnd);
    ctx.closePath();
    ctx.fillStyle = 'rgba(130,140,135,0.16)';
    ctx.fill();
    ctx.save();
    ctx.setLineDash([4, 4]);
    ctx.strokeStyle = '#7e8a82';
    ctx.beginPath();
    ctx.arc(cx, cy, rMin, aStart, aEnd);
    ctx.stroke();
    ctx.restore();
  }

  ctx.lineWidth = 1;
  ctx.font = '11px monospace';
  for(var i = 1; i <= 4; i++){
    var rr = (R * i) / 4;
    ctx.strokeStyle = (i === 4) ? '#266b3a' : '#12331c';
    ctx.beginPath();
    ctx.arc(cx, cy, rr, aStart, aEnd);
    ctx.stroke();
    ctx.fillStyle = '#388e50';
    ctx.fillText(((st.scaleM * i) / 4).toFixed(1) + 'm', cx + 4, cy - rr + 11);
  }

  var radAngles = [-60, -30, 0, 30, 60];
  for(var j = 0; j < radAngles.length; j++){
    var deg = radAngles[j];
    var rad = deg * Math.PI / 180;
    ctx.strokeStyle = (Math.abs(deg) === 60) ? '#266b3a' : '#12331c';
    ctx.beginPath();
    ctx.moveTo(cx, cy);
    ctx.lineTo(cx + Math.sin(rad) * R, cy - Math.cos(rad) * R);
    ctx.stroke();
  }

  if(st.maxM <= st.scaleM){
    var rMax = (st.maxM / st.scaleM) * R;
    ctx.save();
    ctx.setLineDash([6, 4]);
    ctx.strokeStyle = st.alertNow ? '#ff3b30' : '#ffaa00';
    ctx.lineWidth = 1.6;
    ctx.beginPath();
    ctx.arc(cx, cy, rMax, aStart, aEnd);
    ctx.stroke();
    ctx.restore();
  }

  if(st.connected){
    var srad = sweep * Math.PI / 180;
    ctx.strokeStyle = '#22ff66';
    ctx.lineWidth = 1.6;
    ctx.beginPath();
    ctx.moveTo(cx, cy);
    ctx.lineTo(cx + Math.sin(srad) * R, cy - Math.cos(srad) * R);
    ctx.stroke();
  }

  var cols = ['#22ff66', '#00e5ff', '#ffe600'];
  var maxMm = st.scaleM * 1000;
  var tgts = st.targets || [];
  for(var idx = 0; idx < tgts.length; idx++){
    var t = tgts[idx];
    if(!t.active) continue;
    var xe = st.mirrorX ? -t.x : t.x;
    var ye = t.y;
    var d = Math.hypot(xe, ye);
    if(d > maxMm && d > 1){ xe *= maxMm / d; ye *= maxMm / d; }
    var px = cx + (xe / maxMm) * R;
    var py = cy - (ye / maxMm) * R;

    if(t.ignored){
      ctx.strokeStyle = '#8b9590';
      ctx.lineWidth = 1.5;
      ctx.beginPath(); ctx.arc(px, py, 6, 0, Math.PI * 2); ctx.stroke();
      ctx.fillStyle = '#8b9590';
      ctx.fillText('T' + (idx + 1) + '*', px + 8, py + 4);
    } else {
      var col = t.inZone ? '#ff3b30' : cols[idx];
      ctx.fillStyle = col;
      ctx.strokeStyle = col;
      ctx.beginPath(); ctx.arc(px, py, 5, 0, Math.PI * 2); ctx.fill();
      ctx.beginPath(); ctx.arc(px, py, 9, 0, Math.PI * 2); ctx.stroke();
      ctx.fillText('T' + (idx + 1) + ' ' + t.dist.toFixed(2) + 'm', px + 11, py + 4);
    }
  }
}

function updateUI(){
  var hdr = document.getElementById('hdr');
  var bdg = document.getElementById('stBadge');
  if(!st.connected){
    hdr.className = 'hdr'; bdg.className = 'badge'; bdg.textContent = 'RADAR SEM SINAL';
  } else if(st.alertNow){
    hdr.className = 'hdr alert'; bdg.className = 'badge alert'; bdg.textContent = 'ALERTA DE PRESENCA!';
  } else if(st.holdRem > 0){
    hdr.className = 'hdr'; bdg.className = 'badge'; bdg.textContent = 'RETENCAO: ' + st.holdRem + 's';
  } else {
    hdr.className = 'hdr'; bdg.className = 'badge'; bdg.textContent = 'PERIMETRO SEGURO';
  }

  document.getElementById('radInfo').textContent = 'Zona: ' + st.minM.toFixed(2) + 'm a ' + st.maxM.toFixed(1) + 'm';
  document.getElementById('vMin').textContent = st.minM.toFixed(2) + ' m';
  document.getElementById('vMax').textContent = st.maxM.toFixed(1) + ' m';
  document.getElementById('bScale').textContent = 'Escala: ' + st.scaleM.toFixed(0) + 'm';

  var bAuto = document.getElementById('bAuto');
  bAuto.textContent = 'AutoCam: ' + (st.autoCam ? 'ON' : 'OFF');
  bAuto.className = st.autoCam ? 'on' : '';

  var bMute = document.getElementById('bMute');
  bMute.textContent = 'Som: ' + (st.mute ? 'OFF' : 'ON');
  bMute.className = st.mute ? 'warn' : 'on';

  document.getElementById('bMir').textContent = 'Eixo X: ' + (st.mirrorX ? 'INV' : 'NOR');

  var html = '';
  var tgts = st.targets || [];
  for(var i = 0; i < tgts.length; i++){
    var t = tgts[i];
    var cls = !t.active ? 'tbox' : (t.ignored ? 'tbox ign' : (t.inZone ? 'tbox al' : 'tbox'));
    if(!t.active){
      html += '<div class="' + cls + '"><b>T' + (i + 1) + '</b><br>-- livre --</div>';
    } else {
      var tag = t.ignored ? ' (IGN)' : (t.inZone ? ' (!)' : '');
      var ang = st.mirrorX ? -t.ang : t.ang;
      html += '<div class="' + cls + '"><b>T' + (i + 1) + tag + '</b><br>D: ' + t.dist.toFixed(2) + 'm<br>A: ' + ang.toFixed(0) + '&deg;</div>';
    }
  }
  document.getElementById('tList').innerHTML = html;
}

function poll(){
  fetch('/api/radar')
    .then(function(r){ return r.ok ? r.json() : null; })
    .then(function(data){ if(data){ st = data; updateUI(); } })
    .catch(function(){});
}

setInterval(function(){
  sweep += sdir;
  if(sweep >= 60){ sweep = 60; sdir = -4; }
  if(sweep <= -60){ sweep = -60; sdir = 4; }
  drawRadar();
}, 60);

setInterval(poll, 200);
applyStream();
poll();
</script>
</body>
</html>
)HTML";