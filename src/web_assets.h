// ============================================================================
//  web_assets.h  -  The phone control UI, embedded in flash (PROGMEM) and
//  served from "/" by WebControl. Vanilla HTML/CSS/JS, no framework.
// ============================================================================
#pragma once
#include <Arduino.h>

// Tiny SVG favicon (a satellite): served at /favicon.svg and referenced in <head>.
static const char FAVICON_SVG[] PROGMEM = R"SVG(<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 32 32'><rect width='32' height='32' rx='7' fill='#0f1419'/><line x1='8' y1='8' x2='24' y2='24' stroke='#39d7f2' stroke-width='2.5'/><rect x='3' y='3' width='8' height='8' rx='1.5' transform='rotate(45 7 7)' fill='#7fe9ff'/><rect x='21' y='21' width='8' height='8' rx='1.5' transform='rotate(45 25 25)' fill='#7fe9ff'/><rect x='11.5' y='11.5' width='9' height='9' rx='2' transform='rotate(45 16 16)' fill='#39d7f2'/></svg>)SVG";

static const char INDEX_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang=en><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1">
<title>HeavenlyPointer</title>
<link rel=icon type=image/svg+xml href=/favicon.svg>
<style>
:root{--bg:#0c1016;--card:#161c26;--mut:#7b8aa0;--acc:#37c7e6;--ok:#3ad07a;--warn:#ff6b6b}
*{box-sizing:border-box}body{margin:0;font-family:system-ui,sans-serif;background:var(--bg);color:#eef2f7}
h1{font-size:18px;margin:0;padding:14px 16px;background:#10151d;border-bottom:1px solid #222c3a}
.wrap{max-width:560px;margin:0 auto;padding:12px}
.card{background:var(--card);border:1px solid #222c3a;border-radius:12px;padding:14px;margin:12px 0}
.card h2{font-size:13px;text-transform:uppercase;letter-spacing:.06em;color:var(--mut);margin:0 0 10px}
.big{font-size:26px;font-weight:700}.acc{color:var(--acc)}.ok{color:var(--ok)}.warn{color:var(--warn)}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:8px 14px}
.kv{display:flex;justify-content:space-between;border-bottom:1px solid #1d2533;padding:4px 0;font-size:14px}
.kv span:first-child{color:var(--mut)}
label{display:block;font-size:13px;color:var(--mut);margin:10px 0 4px}
select,input{width:100%;padding:10px;border-radius:8px;border:1px solid #2a3647;background:#0f141c;color:#fff;font-size:15px}
.row{display:flex;gap:10px}.row>*{flex:1}
button{width:100%;padding:12px;margin-top:12px;border:0;border-radius:8px;background:var(--acc);color:#04222c;font-weight:700;font-size:15px;cursor:pointer;transition:background .12s,transform .05s,box-shadow .12s}
button:hover{background:#5fd6ef}
button:active{background:#1f9fbd;transform:translateY(1px);box-shadow:inset 0 2px 6px rgba(0,0,0,.35)}
button.sec{background:#27313f;color:#cfd9e6}
button.sec:hover{background:#36445c}
button.sec:active{background:#1b2330;transform:translateY(1px);box-shadow:inset 0 2px 6px rgba(0,0,0,.4)}
.btns{display:flex;gap:10px}.btns button{margin-top:0}
.modes{display:grid;grid-template-columns:repeat(5,1fr);gap:5px}
.modes button{margin-top:0;width:auto;padding:8px 3px;font-size:12px;line-height:1.2;white-space:normal}
small{color:var(--mut)}
.dot{display:inline-block;width:9px;height:9px;border-radius:50%;margin-right:6px;vertical-align:middle}
</style></head><body>
<h1>🛰 HeavenlyPointer</h1>
<div class=wrap>

  <div class=card>
    <h2>Target</h2>
    <div class=modes>
      <button class=sec id=tb0 onclick=pick(0,0)>Satellites</button>
      <button class=sec id=tb6 onclick=pick(6,0)>&#9992; Aircraft</button>
      <button class=sec id=tb7 onclick=pick(7,0)>&#128752; Starlink</button>
      <button class=sec id=tb3 onclick=pick(3,-1)>&#129680; Planet</button>
      <button class=sec id=tb1 onclick=pick(1,0)>&#9728; Sun</button>
      <button class=sec id=tb2 onclick=pick(2,0)>&#9790; Moon</button>
      <button class=sec id=tb4 onclick=pick(4,-1)>&#10022; Star</button>
      <button class=sec id=tb9 onclick=pick(9,-1)>&#9732; Comet</button>
      <button class=sec id=tb8 onclick=pick(8,0)>&#127888; Balloons</button>
      <button class=sec id=tb5 onclick=pick(5,-1)>&#9733; Favorites</button>
    </div>
    <div id=slinfo style="margin-top:6px;display:none"><small style=color:var(--mut)></small>
      <button class=sec id=slref onclick="act('slfetch')" style="width:auto;padding:2px 8px;margin-left:6px">&#8635; refresh train</button>
    </div>
    <div class=grid style=margin-top:8px>
      <div class=kv><span>Planet</span><select id=psel onchange=pick(3,this.value)></select></div>
      <div class=kv><span>Star / deep-sky</span><select id=ssel onchange=pick(4,this.value)></select></div>
      <div class=kv><span>Comet</span><select id=csel onchange=pick(9,this.value)></select></div>
    </div>
    <div class=btns id=favrow style=margin-top:8px></div>
    <div style=margin-top:6px><small id=tgtnote style=color:var(--mut)>—</small></div>
    <details style=margin-top:8px>
      <summary style="cursor:pointer;color:var(--acc)">&#9998; Edit favorites</summary>
      <div id=faveditor style=margin-top:8px></div>
      <div class=btns style=margin-top:6px>
        <button class=sec onclick=addFav()>+ Add</button>
        <button onclick=saveFavs()>Save favorites</button>
      </div>
      <small style=color:var(--mut)>Pick a satellite from the dropdown — it lists every satellite in your loaded catalog. Label is optional. (To favourite something outside the current group, switch the TLE group first so its data is loaded.)</small>
    </details>
  </div>

  <div class=card>
    <h2>Now tracking</h2>
    <div class=big id=name>—</div>
    <div id=vis><span class=dot id=visdot></span><small id=vistext>—</small></div>
    <div class=grid style=margin-top:10px>
      <div class=kv><span>Azimuth</span><span id=az>—</span></div>
      <div class=kv><span>Elevation</span><span id=el>—</span></div>
      <div class=kv><span>Range</span><span id=rng>—</span></div>
      <div class=kv><span>Altitude</span><span id=alt>—</span></div>
      <div class=kv><span>Velocity</span><span id=vel>—</span></div>
      <div class=kv><span>Sub-point</span><span id=sub>—</span></div>
      <div class=kv><span>Head pan/tilt</span><span id=servo>—</span></div>
      <div class=kv><span>Sats loaded</span><span id=sats>—</span></div>
    </div>
    <div class=btns style=margin-top:12px>
      <button class=sec onclick=act('prev')>◀ Prev</button>
      <button class=sec onclick=act('next')>Next ▶</button>
    </div>
    <div style=margin-top:8px><small id=foot>—</small></div>
  </div>

  <div class=card>
    <h2>Satellite configuration</h2>
    <label>Catalog group</label>
    <select id=group>
      <option value=visual>visual — brightest naked-eye sats</option>
      <option value=stations>stations — ISS &amp; space stations</option>
      <option value=amateur>amateur — ham radio satellites</option>
      <option value=active>active — all active (large)</option>
      <option value=weather>weather — NOAA/weather sats</option>
      <option value=starlink>starlink — Starlink fleet</option>
      <option value=gps-ops>gps-ops — GPS satellites</option>
    </select>
    <small>Changing the group re-downloads the catalog (takes a few seconds).</small>

    <label>Name filter (optional, e.g. "ISS" or "NOAA")</label>
    <input id=filter placeholder="blank = track everything">

    <label>Orbit class — which satellites move across the sky</label>
    <select id=orbit>
      <option value=2>LEO only — low orbit, fast passes (recommended)</option>
      <option value=1>Skip geostationary — LEO + MEO</option>
      <option value=0>All orbits</option>
    </select>

    <label>Aircraft (ADS-B) search radius — nautical miles</label>
    <div class=row>
      <div><input id=acrad type=number min=2 max=80 step=1 style="width:auto"></div>
      <div><small>Live planes only; needs WiFi.</small></div>
    </div>
    <small>Tradeoff with how busy your sky is: a big radius covers more sky but
    returns more planes, and a dense area (near a major airport) can return too
    much data for the device to load — leaving Aircraft stuck on "scanning."
    Near a busy metro use ~10–15 nm; out in a rural area you can go 40–80 nm to
    find the few planes around. Default 12 nm.</small>

    <label>Reach limits — only tracks satellites the head can point at</label>
    <div class=row>
      <div><label>Min elev °</label><input id=minel type=number min=0 max=85 step=1></div>
      <div><label>Max elev °</label><input id=maxel type=number min=5 max=90 step=1></div>
      <div><label>Pan ±°</label><input id=panlim type=number min=10 max=120 step=5></div>
    </div>
    <small>A satellite leaving these limits auto-switches to the next one in range.</small>

    <label>Clock UTC offset (hours) — display only</label>
    <input id=tzoff type=number step=0.25 placeholder="auto-detected from IP">
    <small>e.g. -5 (US Eastern), +1 (CET), +5.5 (India). Auto-locate refills this.</small>

    <label>Heading — how the head finds "forward" (true north)</label>
    <select id=hsrc onchange=hsrcChange()>
      <option value=0>Manual (I set it)</option>
      <option value=1>Auto (magnetometer)</option>
    </select>
    <div id=manualhead>
      <div class=row style=margin-top:6px>
        <div><label>Facing</label>
          <select id=facing><option>NORTH</option><option>EAST</option><option>SOUTH</option><option>WEST</option></select>
        </div>
        <div><label>or exact bearing °</label><input id=mhead type=number min=0 max=359 step=1 placeholder="blank = use N/E/S/W"></div>
      </div>
    </div>
    <div id=autohead style=display:none>
      <div id=headstat style="font-size:13px;margin:6px 0;color:var(--mut)">—</div>
      <div class=btns>
        <button class=sec onclick="act('calmag')">Calibrate compass</button>
        <button class=sec onclick="act('applyhead')">Re-read heading</button>
      </div>
      <div class=row style=margin-top:6px>
        <div><label>Mounting trim °</label><input id=hoff type=number min=-180 max=180 step=1></div>
      </div>
      <small>Calibrate from the device: rotate it through a full turn. Reads with servos relaxed + LEDs off. If it's unreliable on a metal desk, switch to Manual.</small>
    </div>
    <label style="display:flex;align-items:center;gap:8px;color:#eef2f7;margin-top:10px">
      <input type=checkbox id=declauto style="width:auto" onchange=declChange()> Auto declination (WMM) — magnetic → true north
    </label>
    <div class=row style=margin-top:4px>
      <div><label>Declination °E</label><input id=decl type=number step=0.1></div>
    </div>

    <label>Observer location (decimal degrees)</label>
    <div id=geostat style="font-size:13px;margin:2px 0 6px;color:var(--mut)">—</div>
    <div class=row>
      <input id=lat type=number step=any placeholder=Latitude>
      <input id=lon type=number step=any placeholder=Longitude>
    </div>
    <button class=sec onclick=relocate()>Auto-locate from IP</button>

    <label style="display:flex;align-items:center;gap:8px;color:#eef2f7;margin-top:14px">
      <input type=checkbox id=leds style="width:auto"> LED bars (green = tracking, red = waiting)
    </label>

    <label style="display:flex;align-items:center;gap:8px;color:#eef2f7;margin-top:14px">
      <input type=checkbox id=sleepsched style="width:auto"> Sleep schedule (screen/LEDs/head off during window)
    </label>
    <div class=row style=margin-top:6px>
      <div><label>Sleep at</label><input id=sleepstart type=time></div>
      <div><label>Wake at</label><input id=sleepend type=time></div>
    </div>
    <small>Local time. Head parks, screen and LEDs go off; WiFi stays up.</small>

    <button onclick=saveCfg()>Save &amp; apply</button>
  </div>

  <div class=card>
    <h2>Actions</h2>
    <div class=btns>
      <button class=sec onclick=act('refetch')>Re-download TLEs</button>
      <button class=sec onclick=act('park')>Recenter head</button>
      <button class=sec onclick=act('recover')>Recover servos</button>
      <button class=sec onclick="if(confirm('Reboot into the on-screen Servo ID tool? Plug in ONLY the servo whose ID you want to change (pan=1, tilt=2).'))act('servosetup')">Servo ID setup</button>
    </div>
    <small>After replacing a servo, use <b>Servo ID setup</b> to set its bus ID (pan = 1, tilt = 2), and <b>Set center</b> there to re-zero "forward/level".</small>
    <button id=sleepbtn onclick=toggleSleep() style=margin-top:10px>SLEEP NOW</button>
  </div>

  <div class=card>
    <h2>Motor test</h2>
    <label style="display:flex;align-items:center;gap:8px;color:#eef2f7">
      <input type=checkbox id=testmode style="width:auto" onchange=setTest()> Test mode — pauses tracking, drive motors by hand
    </label>
    <div id=testpanel style=display:none>
      <label>Pan / azimuth motor: <b id=panv>0</b>°</label>
      <input type=range id=pan min=-120 max=120 step=5 value=0 oninput="document.getElementById('panv').textContent=this.value" onchange=sendTest()>
      <label>Tilt / elevation motor: <b id=tiltv>45</b>°</label>
      <input type=range id=tilt min=5 max=85 step=5 value=45 oninput="document.getElementById('tiltv').textContent=this.value" onchange=sendTest()>
      <div class=btns style=margin-top:8px>
        <button class=sec onclick="preset(0,45)">Center</button>
        <button class=sec onclick=sweepPan()>Sweep pan</button>
        <button class=sec onclick=sweepTilt()>Sweep tilt</button>
      </div>
      <div id=testread style="font-size:13px;margin-top:8px;color:var(--mut)">—</div>
      <small>Watch "actual": if it doesn't follow the command when you move pan, the azimuth servo isn't responding.</small>
    </div>
  </div>

  <div style="text-align:center;color:var(--mut);font-size:12px;margin:18px 0 10px">
    <a href="https://github.com/r3dfish/HeavenlyPointer" target=_blank rel=noopener style="color:var(--acc)">HeavenlyPointer on GitHub</a>
    &nbsp;·&nbsp;<span id=ver></span>
  </div>
</div>

<script>
const $=id=>document.getElementById(id);
const esc=s=>(s+'').replace(/[&<>"']/g,c=>'&#'+c.charCodeAt(0)+';');  // safe for text + attrs
const f1=(n,d=1)=>(n==null?'—':Number(n).toFixed(d));
const KM2MI=0.621371;
const fmtMi=km=>{const mi=km*KM2MI; return mi>=1e6 ? (mi/1e6).toFixed(2)+' M mi' : Math.round(mi).toLocaleString()+' mi';};
const fmtMiBig=mi=>{const u=[[1e18,'quintillion'],[1e15,'quadrillion'],[1e12,'trillion'],[1e9,'billion'],[1e6,'million']];for(const[v,n]of u)if(mi>=v)return (mi/v).toFixed(1)+' '+n+' mi';return Math.round(mi).toLocaleString()+' mi';};
async function refresh(){
  try{
    const s=await (await fetch('/status.json')).json();
    $('sleepbtn').textContent = s.sleeping ? 'WAKE NOW' : 'SLEEP NOW';
    $('testmode').checked = s.testMode; $('testpanel').style.display = s.testMode?'block':'none';
    const gs=$('geostat');
    if(s.geoStatus===1){ gs.style.color='var(--ok)';
      gs.textContent='📍 '+(s.geoCity?s.geoCity+' ':'')+'('+f1(s.lat,3)+', '+f1(s.lon,3)+') — located via IP ✓'; }
    else if(s.geoStatus===2){ gs.style.color='var(--warn)';
      gs.textContent='⚠ IP location lookup failed — enter lat/lon below'; }
    else { gs.style.color='var(--mut)'; gs.textContent='location not yet determined'; }
    if(s.testMode){
      $('name').textContent='🔧 Motor test'; $('name').className='big';
      $('visdot').style.background='#864'; $('vistext').textContent='tracking paused';
      ['az','el','rng','alt','vel','sub','servo'].forEach(k=>$(k).textContent='—');
      const poff=s.panAct<-100, toff=s.tiltAct<-100;
      const pok=!poff&&Math.abs(s.panCmd-s.panAct)<=8, tok=!toff&&Math.abs(s.tiltCmd-s.tiltAct)<=8;
      const pa=poff?'NO RESPONSE':Math.round(s.panAct)+'°', ta=toff?'NO RESPONSE':Math.round(s.tiltAct)+'°';
      $('testread').innerHTML='actual — pan: <b style="color:'+(pok?'var(--ok)':'var(--warn)')+'">'+pa+'</b> (cmd '+Math.round(s.panCmd)+'°)　tilt: <b style="color:'+(tok?'var(--ok)':'var(--warn)')+'">'+ta+'</b> (cmd '+Math.round(s.tiltCmd)+'°)';
    }else if(s.sleeping){
      $('name').textContent='😴 Sleeping'; $('name').className='big';
      $('visdot').style.background='#446'; $('vistext').textContent='press WAKE NOW to resume';
      ['az','el','rng','alt','vel','sub','servo'].forEach(k=>$(k).textContent='—');
    }else if(s.lowBattery){
      $('name').textContent='🔋 Low battery'; $('name').className='big';
      $('visdot').style.background='#864'; $('vistext').textContent='servos relaxed — plug in to track';
      ['az','el','rng','alt','vel','sub','servo'].forEach(k=>$(k).textContent='—');
    }else if(s.stalled){
      $('name').textContent='⚠ Servo stall'; $('name').className='big';
      $('visdot').style.background='#864'; $('vistext').textContent='servos relaxed — check calibration';
      ['az','el','rng','alt','vel','sub','servo'].forEach(k=>$(k).textContent='—');
    }else if(s.kind===1||s.kind===2||s.kind===5){
      // celestial target (Sun / Moon / planet / star / comet) - no alt/vel/sub-point
      $('name').textContent=s.name; $('name').className='big acc';
      $('az').textContent=f1(s.az)+'°'; $('el').textContent=f1(s.el)+'°';
      if(s.kind===2){ const ly=s.rangeKm/9.4607e12;
        $('rng').textContent=(ly>=1e6?(ly/1e6).toFixed(2)+' M ly':(ly>=100?Math.round(ly):ly.toFixed(1))+' ly'); }
      else if(s.kind===5) $('rng').textContent=(s.rangeKm/1.495978707e8).toFixed(2)+' AU';
      else $('rng').textContent=fmtMi(s.rangeKm);
      ['alt','vel','sub'].forEach(k=>$(k).textContent='—');
      $('servo').textContent=Math.round(s.pan)+'° / '+Math.round(s.tilt)+'°'+(s.inRange?'':' ⚠');
      let st;
      if(s.tcat===1 && s.sunrise) st='☀ sunrise '+s.sunrise+' · sunset '+s.sunset+' · noon '+s.solarNoon;
      else if(s.tcat===2 && s.moonPhase) st='☾ '+s.moonPhase+' '+Math.round(s.moonIllum*100)+'% · rise '+s.moonrise+' set '+s.moonset;
      else if(s.kind===2) st='★ '+fmtMiBig(s.rangeKm*KM2MI)+' away';
      else if(s.kind===5) st='☄ '+(s.rangeKm/1.495978707e8).toFixed(2)+' AU from Earth'+(s.tracking?' · pointing at it':'');
      else st = s.tracking ? 'pointing at it' : (s.el<0?'below the horizon':'out of the head’s reach');
      $('vistext').textContent=st;
      $('visdot').style.background=s.tracking?'var(--ok)':'#864';
    }else if(s.kind===3){
      // aircraft (ADS-B) - altitude in ft, ground speed in mph, distance in mi
      $('name').textContent=s.name||'—'; $('name').className='big acc';
      $('az').textContent=f1(s.az)+'°'; $('el').textContent=f1(s.el)+'°';
      $('rng').textContent=Math.round(s.rangeKm*KM2MI).toLocaleString()+' mi';
      $('alt').textContent=Math.round(s.altKm/0.0003048).toLocaleString()+' ft';
      $('vel').textContent=Math.round(s.velKms*3600*KM2MI)+' mph';
      $('sub').textContent='—';
      $('servo').textContent=Math.round(s.pan)+'° / '+Math.round(s.tilt)+'°'+(s.inRange?'':' ⚠');
      const n=s.acCount||0, fc=s.acFetch||0;
      let am;
      if(s.tracking)       am='tracking aircraft · '+n+' in range';
      else if(fc===-100)   am='needs WiFi';
      else if(fc<0||fc>=400) am='feed unavailable — try a smaller radius';
      else if(n>0)         am=n+' nearby — none in reach';
      else                 am='no aircraft overhead right now';
      $('vistext').textContent=am;
      $('visdot').style.background= s.tracking?'var(--ok)':'#864';
    }else if(s.kind===4){
      // high-altitude balloon (APRS-IS)
      $('name').textContent=s.name||'—'; $('name').className='big acc';
      $('az').textContent=f1(s.az)+'°'; $('el').textContent=f1(s.el)+'°';
      $('rng').textContent=Math.round(s.rangeKm*KM2MI).toLocaleString()+' mi';
      $('alt').textContent=(s.altKm>=1?(s.altKm).toFixed(1)+' km':'—');
      $('vel').textContent=Math.round(s.velKms*3600*KM2MI)+' mph';
      $('sub').textContent='—';
      $('servo').textContent=Math.round(s.pan)+'° / '+Math.round(s.tilt)+'°'+(s.inRange?'':' ⚠');
      const bn=s.blCount||0;
      let bm;
      if(s.tracking)        bm='tracking balloon · '+bn+' heard';
      else if(!s.blRx)      bm='connecting to APRS-IS…';
      else if(bn>0)         bm=bn+' heard — none in reach';
      else                  bm='listening on APRS-IS…';
      $('vistext').textContent=bm;
      $('visdot').style.background= s.tracking?'var(--ok)':'#864';
    }else if(s.tracking){
      $('name').textContent=s.name; $('name').className='big acc';
      $('az').textContent=f1(s.az)+'°'; $('el').textContent=f1(s.el)+'°';
      $('rng').textContent=fmtMi(s.rangeKm);
      $('alt').textContent=Math.round(s.altKm*KM2MI)+' mi';
      $('vel').textContent=Math.round(s.velKms*3600*KM2MI)+' mph';
      $('sub').textContent=f1(s.subLat,1)+', '+f1(s.subLon,1);
      $('servo').textContent=Math.round(s.pan)+'° / '+Math.round(s.tilt)+'°'+(s.inRange?'':' ⚠');
      $('visdot').style.background=s.vis>0?'var(--ok)':(s.vis==0?'#446':'#864');
      $('vistext').textContent=s.visText;
    }else{
      if(s.hasNext){
        const t=s.nextInSec, hh=Math.floor(t/3600), mm=Math.floor(t/60)%60, ss=t%60, p=n=>String(n).padStart(2,'0');
        $('name').textContent='⏱ '+(hh>0?`${hh}:${p(mm)}:${p(ss)}`:`${mm}:${p(ss)}`);
        $('name').className='big acc'; $('vistext').textContent='next: '+s.nextName;
      }else if(s.nextInReach===false && s.nextName){
        $('name').textContent='Out of reach'; $('name').className='big';
        $('vistext').textContent=s.nextName+' — widen limits / check facing';
      }else{
        $('name').textContent='Scanning the sky…'; $('name').className='big';
        $('vistext').textContent='waiting for a pass';
      }
      ['az','el','rng','alt','vel','sub','servo'].forEach(k=>$(k).textContent='—');
      $('visdot').style.background= (!s.hasNext && s.nextInReach===false && s.nextName) ? '#864' : '#446';
    }
    $('sats').textContent=s.satCount;
    // target picker: highlight the active category, sync the dropdowns + note
    [0,1,2,3,4,5,6,7,8,9].forEach(c=>{const b=$('tb'+c); if(b) b.style.outline=(s.tcat===c)?'2px solid var(--acc)':'';});
    if(s.tcat===3 && $('psel').options.length) $('psel').value=s.tidx;
    if(s.tcat===4 && $('ssel').options.length) $('ssel').value=s.tidx;
    if(s.tcat===9 && $('csel') && $('csel').options.length) $('csel').value=s.tidx;
    const cats=['Satellites (auto)','Sun','Moon','Planet','Star / deep-sky','Favorite','Aircraft','Starlink train','Balloons','Comet'];
    $('tgtnote').textContent='current: '+(cats[s.tcat]||'?')+(s.kind?(' — '+s.name):'');
    // Starlink train info line (only on that category)
    const sli=$('slinfo');
    if(sli){
      if(s.tcat===7){ sli.style.display='block';
        sli.querySelector('small').textContent = s.slSize ?
          (s.slSize+' sats · ~'+Math.round(s.slAltKm)+' km · '+s.slShell+' shell') : 'no fresh train loaded';
      } else sli.style.display='none';
    }
    const hd=$('headstat');
    if(hd){
      if(!s.magPresent){ hd.style.color='var(--warn)'; hd.textContent='⚠ no magnetometer detected — use Manual'; }
      else if(s.headSource===1 && s.headAuto){ hd.style.color='var(--ok)';
        hd.textContent='🧭 forward '+f1(s.headTrue,0)+'° true (mag '+f1(s.headMag,0)+'° + decl '+f1(s.declination,1)+'°) · tilt '+f1(s.headTilt,0)+'° · quality '+f1(s.headQual,0)+'%'; }
      else if(s.headSource===1){ hd.style.color='var(--warn)';
        hd.textContent='⚠ magnetometer fix poor (quality '+f1(s.headQual,0)+'%, tilt '+f1(s.headTilt,0)+'°) — holding manual. Recalibrate or trim.'; }
      else { hd.style.color='var(--mut)'; hd.textContent='forward '+f1(s.headTrue,0)+'° true'; }
    }
    const batt = (s.battLevel>=0) ? ('  ·  '+(s.charging?'⚡':'🔋')+s.battLevel+'%') : '';
    $('foot').textContent= (s.testMode ? ('motor test · '+s.ip)
      : s.sleeping ? ('asleep · '+s.iso+' · '+s.ip)
      : ('group: '+s.group+'  ·  '+s.iso+'  ·  '+s.ip+'  ·  TLEs '+s.tleAgeMin+' min old')) + batt;
  }catch(e){ $('foot').textContent='disconnected'; }
}
function toggleSleep(){ act($('sleepbtn').textContent.trim()==='SLEEP NOW'?'sleep':'wake'); }
function setTest(){ const on=$('testmode').checked; $('testpanel').style.display=on?'block':'none'; act(on?'test':'testexit'); }
function sendTest(){ const b=new URLSearchParams(); b.append('pan',$('pan').value); b.append('tilt',$('tilt').value);
  fetch('/test',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:b}); }
function preset(p,t){ $('pan').value=p; $('tilt').value=t; $('panv').textContent=p; $('tiltv').textContent=t; sendTest(); }
function sweepPan(){ preset(-120,45); setTimeout(()=>preset(120,45),3000); setTimeout(()=>preset(0,45),6000); }
function sweepTilt(){ preset(0,5); setTimeout(()=>preset(0,85),3000); setTimeout(()=>preset(0,45),6000); }
async function loadCfg(){
  const c=await (await fetch('/config.json')).json();
  $('group').value=c.group; $('filter').value=c.filter||'';
  $('minel').value=c.minElevation; $('maxel').value=c.maxElevation; $('panlim').value=c.panLimit;
  $('facing').value=c.facing;
  $('hsrc').value=c.headingSource; $('hoff').value=c.headingOffset;
  $('mhead').value=(c.manualHeading>=0)?Math.round(c.manualHeading):'';
  $('declauto').checked=!c.declinationManual; $('decl').value=Number(c.declination).toFixed(1);
  if(!c.magPresent){ $('hsrc').querySelector('option[value="1"]').textContent='Auto (no magnetometer)'; }
  hsrcChange(); declChange();
  $('tzoff').value=c.tzOffsetHours; $('orbit').value=c.orbitClass; $('leds').checked=c.ledBars;
  $('acrad').value=c.aircraftRadius;
  $('sleepsched').checked=c.sleepSchedule; $('sleepstart').value=c.sleepStart; $('sleepend').value=c.sleepEnd;
  if(c.hasLocation){ $('lat').value=c.lat; $('lon').value=c.lon; }
  $('ver').textContent=c.version||'';
  favList=(c.favorites||[]).map(f=>({name:f.name,match:f.match})); renderFavs();
}
let favList=[], g_sats=[];
function favOpts(cur){
  cur=(cur||'').trim(); let found=false, html='';
  g_sats.forEach(n=>{ const sel=(!found && cur && n.toLowerCase().includes(cur.toLowerCase())); if(sel)found=true;
    html+=`<option value="${esc(n)}"${sel?' selected':''}>${esc(n)}</option>`; });
  if(cur && !found) html=`<option value="${esc(cur)}" selected>${esc(cur)}${g_sats.length?' — not in this catalog':''}</option>`+html;
  if(!cur) html='<option value="" selected>— pick a satellite —</option>'+html;
  return html;
}
function renderFavs(){
  const e=$('faveditor'); if(!e) return;
  e.innerHTML=favList.map((f,i)=>
    `<div style="display:flex;gap:6px;margin-bottom:6px">
       <input value="${esc(f.name||'')}" oninput="favList[${i}].name=this.value" placeholder=Label style="flex:1;min-width:0">
       <select onchange="favList[${i}].match=this.value" style="flex:2;min-width:0">${favOpts(f.match)}</select>
       <button class=sec onclick="favList.splice(${i},1);renderFavs()" style="flex:none;width:auto;margin-top:0">✕</button>
     </div>`).join('');
}
function addFav(){ favList.push({name:'',match:''}); renderFavs(); }
async function saveFavs(){
  const s=favList.filter(f=>(f.match||'').trim()).map(f=>{const m=f.match.trim();
    const lbl=(f.name||'').trim().replace(/[|;]/g,' ');   // delimiters would corrupt the list
    return ((lbl||m.split(' (')[0])+'|'+m);}).join(';');
  const b=new URLSearchParams(); b.append('favs',s);
  await fetch('/config',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:b});
  setTimeout(()=>{loadCfg();loadTargets();refresh();},400);
}
async function loadSats(){
  try{ const d=await (await fetch('/sats.json')).json();
    g_sats=(d.sats||[]).slice().sort((a,b)=>a.localeCompare(b)); renderFavs();
  }catch(e){}
}
function hsrcChange(){ const auto=$('hsrc').value==='1';
  $('autohead').style.display=auto?'block':'none'; $('manualhead').style.display=auto?'none':'block'; }
function declChange(){ $('decl').disabled=$('declauto').checked; }
async function saveCfg(){
  const b=new URLSearchParams();
  ['group','filter','minel','maxel','panlim','facing','lat','lon','tzoff','orbit','sleepstart','sleepend','hsrc','mhead','hoff','decl'].forEach(k=>b.append(k,$(k).value));
  b.append('acrad', $('acrad').value);
  b.append('leds', $('leds').checked?'1':'0');
  b.append('sleepsched', $('sleepsched').checked?'1':'0');
  b.append('declauto', $('declauto').checked?'1':'0');
  await fetch('/config',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:b});
  setTimeout(()=>{loadCfg();refresh();},400);
}
async function act(cmd){
  await fetch('/action',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'cmd='+cmd});
  setTimeout(refresh,400);
}
async function relocate(){ await act('relocate'); setTimeout(loadCfg,1500); }
async function pick(cat,idx){
  await fetch('/action',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'cmd=settarget&cat='+cat+'&idx='+idx});
  setTimeout(refresh,300);
}
async function loadTargets(){
  try{
    const t=await (await fetch('/targets.json')).json();
    const opt=a=>a.map((o,i)=>`<option value=${i}>${esc(o.name)} (${o.el>=0?'↑':'↓'}${Math.abs(o.el)}°)</option>`).join('');
    $('psel').innerHTML=opt(t.planets); $('ssel').innerHTML=opt(t.stars);
    if($('csel') && t.comets) $('csel').innerHTML=t.comets.map((o,i)=>`<option value=${i}>${esc(o.name)} (${o.el>=0?'↑':'↓'}${Math.abs(o.el)}° · ${(o.au||0).toFixed(1)}AU)</option>`).join('');
    $('favrow').innerHTML=(t.favorites||[]).map((n,i)=>`<button class=sec onclick=pick(5,${i})>★ ${esc(n)}</button>`).join('');
  }catch(e){}
}
loadCfg(); loadTargets(); loadSats(); refresh(); setInterval(refresh,1500); setInterval(loadTargets,60000);
</script>
</body></html>)HTML";
