import json
import socket
import threading
import time
from collections import deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

VM_IP = "192.168.56.101"
STATUS_PORT = 9000
SENSOR_PORT = 9001
CAR_PORT = 9002
HTTP_PORT = 8080

latest = {"state": "OFFLINE", "online": False}
ctl = {"sensor": None, "car": None}
history = deque(maxlen=150)
events = []
lock = threading.Lock()
last_event_count = -1

ALLOWED = {
    "sensor": (SENSOR_PORT, {"surge", "overheat", "silence", "kill"}),
    "car": (CAR_PORT, {"start", "stop", "throttle", "release", "input", "monitor",
                       "crash", "reset"}),
}


def fetch_status():
    with socket.create_connection((VM_IP, STATUS_PORT), timeout=2) as s:
        s.settimeout(2)
        data = b""
        while True:
            chunk = s.recv(2048)
            if not chunk:
                break
            data += chunk
    kv = {}
    for line in data.decode(errors="replace").splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            kv[k.strip()] = v.strip()
    return kv


def send_cmd(port, cmd, timeout=1.0):
    """Returns the reply text, '' if the connection closed without a reply, None if unreachable."""
    try:
        with socket.create_connection((VM_IP, port), timeout=timeout) as s:
            s.settimeout(timeout)
            s.sendall((cmd + "\n").encode())
            try:
                return s.recv(256).decode(errors="replace").strip()
            except (ConnectionResetError, socket.timeout):
                return ""
    except OSError:
        return None


def parse_flags(text):
    flags = {}
    for part in text.split():
        if "=" in part:
            k, v = part.split("=", 1)
            flags[k] = (v == "1")
    return flags


def poller():
    global latest, last_event_count
    while True:
        try:
            kv = fetch_status()
            for k in ("speed_kph", "speed_ceiling_kph", "throttle_allowed", "voltage_mv",
                      "temp_dc", "sensor_age_ms", "late_ticks", "max_gap_ms", "events",
                      "crash_latched", "airbags_deployed", "egress_open", "backup_cap_active"):
                if k in kv:
                    try:
                        kv[k] = int(kv[k])
                    except ValueError:
                        pass
            kv["online"] = kv.get("state") != "NOT_RUNNING"
            with lock:
                latest = kv
                if kv["online"]:
                    history.append({"speed": kv.get("speed_kph", 0),
                                    "temp": kv.get("temp_dc", 0) / 10.0,
                                    "volt": kv.get("voltage_mv", 0) / 1000.0})
                    n = kv.get("events", 0)
                    if n != last_event_count:
                        events.append({"time": time.strftime("%H:%M:%S"),
                                       "text": kv.get("last_event", "")})
                        last_event_count = n
        except Exception as e:
            with lock:
                latest = {"state": "OFFLINE", "online": False, "error": str(e)}
        for name, port in (("sensor", SENSOR_PORT), ("car", CAR_PORT)):
            r = send_cmd(port, "status", timeout=0.4)
            with lock:
                ctl[name] = parse_flags(r) if r else None
        time.sleep(0.4)


PAGE = """<!doctype html><html><head><meta charset="utf-8"><title>Vehicle Guardian</title>
<style>
*{box-sizing:border-box}
body{margin:0;padding:8px 14px;display:grid;grid-template-rows:42px 40px minmax(0,1fr) 168px 15px;gap:8px;height:100vh;overflow:hidden;font-family:Segoe UI,Arial,sans-serif;background:#10151c;color:#e6edf3}
header{display:flex;align-items:center;justify-content:space-between;padding:0 6px;border-bottom:1px solid #263041;min-width:0}
h1{margin:0;font-size:20px}.sub{color:#8b98a9;font-size:12px}
.header-actions{display:flex;align-items:center;gap:8px}
#banner{margin:0;padding:7px 14px;border-radius:8px;font-size:18px;font-weight:700;letter-spacing:.5px;display:flex;align-items:center;justify-content:space-between;min-width:0}
#banner small{font-size:12px;font-weight:400;letter-spacing:0}
.NORMAL{background:#12361f;color:#5fe08a}.DIAGNOSING{background:#3b2f0b;color:#ffcf5a}
.CAP{background:#3d2208;color:#ff9f43}.LOCKED,.UNRESPONSIVE{background:#3d1010;color:#ff6b6b}.OFFLINE{background:#232a35;color:#9aa7b8}
#banner.CRASHED{background:#53131a;color:#ff6975;animation:alert-banner .7s steps(2,end) infinite}
#banner.UNRESPONSIVE{animation:alert-banner 1s steps(2,end) infinite}
.hero{display:grid;grid-template-columns:minmax(0,1fr) 290px;gap:10px;min-height:0}
.card,.car-demo,.ctlbox,.charts-panel,#events{background:#171e28;border:1px solid #263041;border-radius:9px}
.k{color:#8b98a9;font-size:11px;text-transform:uppercase}
.v{font-size:20px;font-weight:600;margin-top:2px}
.bad{color:#ff6b6b}.good{color:#5fe08a}
.bar{position:relative;height:7px;background:#263041;border-radius:5px;margin-top:7px}
.fill{height:100%;background:#4da3ff;border-radius:5px;width:0}
.ceil{position:absolute;top:-4px;width:2px;height:18px;background:#ff9f43;display:none}
.cap{color:#8b98a9;font-size:11px;margin:3px 2px}
.hero .car-demo{margin:0;padding:10px;display:flex;flex-direction:column;min-height:0}
.demo-head,.demo-readouts{display:flex;align-items:center;justify-content:space-between;gap:8px;flex-wrap:wrap}
.demo-screen{margin-top:8px;padding:8px 12px;background:#0d131b;border:1px solid #263041;border-radius:8px;display:flex;flex:1;flex-direction:column;min-height:0}
.demo-screen-top{display:flex;justify-content:space-between;gap:10px;color:#8b98a9;font:600 11px Consolas,monospace}
.road{position:relative;display:flex;justify-content:center;align-items:center;flex:1;min-height:80px;overflow:hidden}
.road:before{content:"";position:absolute;left:0;right:0;bottom:10px;border-bottom:3px solid #39465a}
.road:after{content:"";position:absolute;left:0;right:0;bottom:17px;height:2px;background:repeating-linear-gradient(to right,#69778b 0 24px,transparent 24px 44px)}
.car-svg{position:relative;z-index:1;width:min(100%,700px);height:100%;max-height:270px}
.car-body{fill:#4da3ff;stroke:#9dccff;stroke-width:2}
.car-window{fill:#172b40;stroke:#9dccff;stroke-width:2}
.wheel-tire{fill:#111820;stroke:#8b98a9;stroke-width:2}.wheel-hub{fill:#9aa7b8}
.wheel-spin{transform-box:fill-box;transform-origin:center;animation:wheel-spin .6s linear infinite;animation-play-state:paused}
.car-demo.moving .wheel-spin{animation-play-state:running}
.car-demo.moving .road:after{animation:road-move .6s linear infinite}
.exterior-light{opacity:.22;filter:none}
.exterior-light.lit{opacity:1;filter:drop-shadow(0 0 6px currentColor)}
.headlight{color:#ffe08a}.tail-light{color:#ff746f}.hazard-light{color:#ff9f43}
.car-demo.emergency .exterior-light{opacity:1;filter:drop-shadow(0 0 7px currentColor);animation:emergency-flash .65s steps(2,end) infinite}
.car-demo.crashed .exterior-light{opacity:1;filter:drop-shadow(0 0 7px currentColor);animation:emergency-flash .65s steps(2,end) infinite}
.door-line{fill:none;stroke:#9dccff;stroke-width:1.5;opacity:.7}
.door-mark{font:700 6px Consolas,monospace;fill:#5fe08a}.door-mark.locked{fill:#ff6b6b}
.egress-door{display:none;fill:none;stroke:#5fe08a;stroke-width:3;filter:drop-shadow(0 0 5px #5fe08a)}
.airbag-icon{display:none;fill:#5fe08a;stroke:#e6fff0;stroke-width:1}
.car-demo.crashed .egress-door,.car-demo.crashed .airbag-icon{display:block}
.car-demo.crashed .door-mark{fill:#5fe08a}
.demo-readouts{justify-content:flex-start;color:#8b98a9;font-size:11px;margin-top:5px}
.demo-readouts strong{color:#e6edf3}
.demo-readouts .active{color:#5fe08a;text-shadow:0 0 7px #5fe08a;font-weight:800}
.demo-readouts .critical{color:#ff5964;font-weight:800}
.status-chip{display:inline-block;border-radius:999px;padding:5px 9px;background:#232a35;color:#9aa7b8;font-size:11px;font-weight:700}
.status-chip.ready{background:#12361f;color:#5fe08a}.status-chip.locked{background:#3d1010;color:#ff6b6b}.status-chip.offline{background:#232a35;color:#9aa7b8}
.demo-message{margin-top:6px;padding:7px 9px;background:#171e28;border-left:3px solid #5fe08a;color:#9aa7b8;font-size:11px}
.demo-message.locked,.demo-message.emergency{background:#2a1519;border-left-color:#ff6b6b;color:#ffc1c1}
.demo-message.offline{border-left-color:#8b98a9}
.control-panel{padding:12px;min-height:0;overflow:hidden}
.control-panel h2{margin:0 0 8px;font-size:13px;color:#9aa7b8;text-transform:uppercase}
.main-controls,.fault-controls{display:grid;grid-template-columns:1fr 1fr;gap:7px}
.fault-title{margin-top:14px!important}
.dashboard-bottom{display:grid;grid-template-columns:minmax(330px,1fr) minmax(420px,1.35fr) minmax(140px,.55fr);gap:8px;min-height:0}
.dashboard-bottom>*{min-height:0}
.grid{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));grid-template-rows:repeat(2,minmax(0,1fr));gap:6px;min-width:0}
.grid .card{padding:8px;min-width:0;overflow:hidden}
.charts{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:6px;min-width:0}
.charts>div{min-width:0;min-height:0;display:flex;flex-direction:column}
canvas{width:100%;height:130px;flex:1;min-height:0;background:#171e28;border:1px solid #263041;border-radius:8px}
#events{margin:0;padding:8px;font-family:Consolas,monospace;font-size:10px;overflow:hidden;white-space:pre-wrap;overflow-wrap:anywhere}
.btn{background:#232a35;color:#e6edf3;border:1px solid #33405a;border-radius:7px;padding:8px 9px;font-size:12px;cursor:pointer;min-height:34px}
.btn:hover{background:#2c3646}.btn.on{background:#5b3a0b;border-color:#ff9f43;color:#ffcf5a}
.btn.primary{border-color:#3c8b59;color:#8de0a5}.btn.stop{border-color:#a94c4c;color:#ff9b9b}
.btn.kill{border-color:#7a2a2a;color:#ff8a8a}.btn:disabled{opacity:.4;cursor:not-allowed}
.btn.danger{background:#741c24;border-color:#ff5964;color:#fff;font-weight:800}
.btn.danger:hover{background:#98232e}
@keyframes wheel-spin{to{transform:rotate(360deg)}}
@keyframes road-move{to{background-position:-40px 0}}
@keyframes emergency-flash{50%{opacity:.25;filter:none}}
@keyframes alert-banner{50%{filter:brightness(.7)}}
#horn-indicator{font-weight:700;color:#9aa7b8}
.car-demo.emergency #horn-indicator{color:#ffcf5a;animation:alert-banner .35s steps(2,end) infinite}
footer{color:#8b98a9;font-size:10px;white-space:nowrap;overflow:hidden}
@media(max-width:1050px){body{grid-template-rows:42px 40px minmax(0,1fr) 158px 15px;padding:6px;gap:6px}.hero{grid-template-columns:minmax(0,1fr) 250px}.dashboard-bottom{grid-template-columns:minmax(280px,.9fr) minmax(360px,1.3fr) 130px}.btn{font-size:11px;padding:6px}}
</style></head><body>
<header><h1>Vehicle Guardian</h1>
<div class="header-actions"><span class="sub">QNX 8.0 simulation · TCP 9000 / 9001 / 9002</span>
 <button class="btn danger" id="b_crash" onclick="cmd('car','crash')">Crash impact</button>
 <button class="btn" id="b_reset" onclick="cmd('car','reset')">Reset</button></div></header>
<div id="banner" class="OFFLINE"><span id="bstate">OFFLINE</span><small id="bsub"></small></div>
<main class="hero">
<section class="car-demo" id="car-demo">
 <div class="demo-head">
  <div><div class="k">Live side-profile demo</div><div class="cap">Wheel speed · exterior lights · door and alarm status</div></div>
  <span class="status-chip offline" id="lock-badge">GUARDIAN OFFLINE</span>
 </div>
 <div class="demo-screen">
  <div class="demo-screen-top"><span id="engine-state">ENGINE STATUS UNKNOWN</span><span id="demo-speed">-- kph</span></div>
  <div class="road">
   <svg class="car-svg" viewBox="0 0 360 120" role="img" aria-label="Animated horizontal side-profile car">
    <path class="car-body" d="M42 77 54 57Q59 50 72 47l25-24q5-5 14-5h82q12 0 19 9l21 24 31 8q12 3 17 14l5 14H40z"/>
    <path class="car-window" d="m108 27-23 23h56V27zm43 0v23h61l-19-21q-3-2-8-2z"/>
    <path class="door-line" d="M149 51v26m-27-25v24m28-23h47"/>
    <path class="egress-door" d="M149 51 136 30 136 56"/>
    <circle class="airbag-icon" cx="139" cy="41" r="7"/>
    <text class="door-mark" id="door-lock-mark" x="175" y="69">FREE</text>
    <path class="exterior-light headlight" id="headlight" d="M42 68h16l-7 9H40z" fill="#ffe08a"/>
    <path class="exterior-light tail-light" id="tail-light" d="M323 68h-15l7 9h12z" fill="#ff746f"/>
    <circle class="exterior-light hazard-light" id="hazard-front" cx="47" cy="58" r="4" fill="#ff9f43"/>
    <circle class="exterior-light hazard-light" id="hazard-rear" cx="318" cy="58" r="4" fill="#ff9f43"/>
    <g transform="translate(102 84)"><g class="wheel-spin"><circle class="wheel-tire" r="18"/><circle class="wheel-hub" r="7"/><path d="M0-15v8m0 14v8m15-15H7m-14 0h-8" stroke="#d7e0ea" stroke-width="2"/></g></g>
    <g transform="translate(268 84)"><g class="wheel-spin"><circle class="wheel-tire" r="18"/><circle class="wheel-hub" r="7"/><path d="M0-15v8m0 14v8m15-15H7m-14 0h-8" stroke="#d7e0ea" stroke-width="2"/></g></g>
   </svg>
  </div>
  <div class="demo-readouts">
   <span>Guardian: <strong id="demo-guardian">OFFLINE</strong></span>
   <span>Start: <strong id="demo-start">unavailable</strong></span>
   <span>Doors: <strong id="demo-doors">FREE</strong></span>
   <span>Airbags: <strong id="demo-airbags">STOWED</strong></span>
   <span>Main voltage: <strong id="demo-voltage">-- V</strong></span>
   <span>Backup cap: <strong id="demo-backup">STANDBY</strong></span>
   <span>Alarm: <strong id="demo-alarm">OFF</strong></span>
   <span id="horn-indicator">HORN: IDLE</span>
  </div>
 </div>
 <div class="demo-message offline" id="lock-message">Waiting for guardian status.</div>
</section>
<aside class="ctlbox control-panel">
 <h2>Vehicle controls</h2>
 <div class="main-controls">
  <button class="btn primary" id="b_start" onclick="cmd('car','start')">Start car</button>
  <button class="btn stop" id="b_stop" onclick="cmd('car','stop')">Stop car</button>
  <button class="btn" id="b_throttle" onclick="cmd('car','throttle')">Throttle</button>
  <button class="btn" id="b_release" onclick="cmd('car','release')">Interior door release</button>
  <button class="btn" id="b_input" onclick="cmd('car','input')">Driver input</button>
  <button class="btn" id="b_monitor" onclick="cmd('car','monitor')">Driver monitor</button>
  <button class="btn" id="b_horn" onclick="toggleHornAudio()">Horn audio: off</button>
 </div>
 <h2 class="fault-title">Fault injection · simulation</h2>
 <div class="fault-controls">
  <button class="btn" id="b_overheat" onclick="cmd('sensor','overheat')">Overheat</button>
  <button class="btn" id="b_surge" onclick="cmd('sensor','surge')">Voltage surge</button>
  <button class="btn" id="b_silence" onclick="cmd('sensor','silence')">Sensor silent</button>
  <button class="btn kill" id="b_kill" onclick="cmd('sensor','kill')">Kill sensor</button>
 </div><div class="cap" id="ctlmsg"></div>
</aside>
</main>
<section class="dashboard-bottom">
<div class="grid">
 <div class="card"><div class="k">Speed · kph</div><div class="v" id="speed">-</div>
  <div class="bar"><div class="fill" id="fill"></div><div class="ceil" id="ceil"></div></div>
  <div class="cap" id="ceiltxt">no ceiling</div></div>
 <div class="card"><div class="k">Throttle allowed</div><div class="v" id="thr">-</div></div>
 <div class="card"><div class="k">Start</div><div class="v" id="start">-</div></div>
 <div class="card"><div class="k">Doors</div><div class="v" id="doors">-</div></div>
 <div class="card"><div class="k">Alarm</div><div class="v" id="alarm">-</div></div>
 <div class="card"><div class="k">Timing · VM</div><div class="v" id="timing">-</div></div>
</div>
<div class="charts">
 <div><div class="cap">Speed (kph), orange = ceiling</div><canvas id="c1"></canvas></div>
 <div><div class="cap">Temperature (C), orange = assumed limit</div><canvas id="c2"></canvas></div>
 <div><div class="cap">Voltage (V), orange = assumed surge limit</div><canvas id="c3"></canvas></div>
</div>
<div id="events"></div>
</section>
<footer>Simulation only. Crash egress and reserve power are simulated; no physical vehicle systems are controlled. VM timing is indicative.</footer>
<script>
const SPEED_MAX=180,TEMP_MAX=150,VOLT_MIN=0,VOLT_MAX=18,TEMP_HOT=110,VOLT_SURGE=15.5;
const el=id=>document.getElementById(id);
function setv(id,t,cls){const e=el(id);e.textContent=t;e.className='v'+(cls?' '+cls:'');}
function setb(id,flags,key,disabled=false){
 const b=el(id);
 if(!flags){b.disabled=true;b.className='btn';return;}
 b.disabled=disabled;b.className='btn'+(flags[key]?' on':'');
}
let hornAudioEnabled=false,audioContext=null,hornTimer=null;
function beep(){
 if(!audioContext||!hornAudioEnabled)return;
 const oscillator=audioContext.createOscillator(),gain=audioContext.createGain();
 oscillator.frequency.value=740;gain.gain.value=.08;
 oscillator.connect(gain);gain.connect(audioContext.destination);
 oscillator.start();oscillator.stop(audioContext.currentTime+.18);
}
function setHornActive(active){
 el('horn-indicator').textContent=active?'HORN: ALERT':'HORN: IDLE';
 if(active&&hornAudioEnabled&&!hornTimer){beep();hornTimer=setInterval(beep,1100);}
 if((!active||!hornAudioEnabled)&&hornTimer){clearInterval(hornTimer);hornTimer=null;}
}
async function toggleHornAudio(){
 hornAudioEnabled=!hornAudioEnabled;
 if(hornAudioEnabled){
  const AudioContextClass=window.AudioContext||window.webkitAudioContext;
  if(AudioContextClass){audioContext=audioContext||new AudioContextClass();await audioContext.resume();}
 }
 el('b_horn').textContent='Horn audio: '+(hornAudioEnabled?'on':'off');
 el('b_horn').className='btn'+(hornAudioEnabled?' on':'');
 const active=el('car-demo').classList.contains('emergency');
 setHornActive(active);
}
async function cmd(target,c){
 if(c==='kill'&&!confirm('Kill the sensor process (like kill -9)?'))return;
 el('ctlmsg').textContent='sending: '+c;
 try{
  const response=await fetch('/api/cmd',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({target:target,cmd:c})});
  const result=await response.json();
  if(!response.ok||!result.ok){el('ctlmsg').textContent='could not reach '+target;return;}
  if(c==='crash'){
   el('ctlmsg').textContent=result.reply&&result.reply.includes('crash_triggered=1')
    ?'crash latched; propulsion cut, airbags deployed, egress open, backup reserve active'
    :'crash impact requires a moving vehicle';
  }else if(c==='reset'){
   el('ctlmsg').textContent=result.reply&&result.reply.includes('reset_done=1')
    ?'crash reset; restart is available'
    :'no crash is latched';
  }else if(c==='start'&&result.reply&&result.reply.includes('crash_latched=1')){
   el('ctlmsg').textContent='start blocked: crash latched; press Reset first';
  }else if(c==='start'&&result.reply&&result.reply.includes('start_allowed=0')){
   el('ctlmsg').textContent='start blocked by guardian auto-lock';
  }else if(c==='start'&&result.reply&&result.reply.includes('engine=1')){
   el('ctlmsg').textContent='start requested; doors auto-locked';
  }else if(c==='stop'&&result.reply&&result.reply.includes('engine=0')){
   el('ctlmsg').textContent='engine stopped; doors unlock when stationary';
  }else if(c==='release'){
   el('ctlmsg').textContent=result.reply&&result.reply.includes('doors_locked=0')
    ?'interior door release used':'interior door release is available only while stopped';
  }else if(c==='start'||c==='stop'){
   el('ctlmsg').textContent='update the vehicle simulator on the VM to enable car controls';
  }else{
   el('ctlmsg').textContent='sent: '+c;
  }
 }
 catch(e){el('ctlmsg').textContent='could not send';}
}
function whyText(cause,s){
 if(cause==='OVERHEAT')return 'engine temperature '+(s.temp_dc/10).toFixed(0)+' C is above the assumed '+TEMP_HOT+' C limit';
 if(cause==='SURGE')return 'battery voltage '+(s.voltage_mv/1000).toFixed(1)+' V is above the assumed '+VOLT_SURGE+' V limit';
 if(cause==='SENSOR')return 'no valid sensor data (the sensor is silent, dead or missing)';
 if(cause==='UNKNOWN')return 'an anomaly was detected but its cause could not be identified in time (fail-safe)';
 return 'a fault is active';
}
function spark(id,data,min,max,thr,color){
 const c=el(id);c.width=c.clientWidth;c.height=c.clientHeight;
 const g=c.getContext('2d');g.clearRect(0,0,c.width,c.height);
 const y=v=>c.height-6-((v-min)/(max-min))*(c.height-12);
 if(thr!==null){g.strokeStyle='#ff9f43';g.setLineDash([5,4]);g.beginPath();
  g.moveTo(0,y(thr));g.lineTo(c.width,y(thr));g.stroke();g.setLineDash([]);}
 if(data.length<2)return;
 g.strokeStyle=color;g.lineWidth=2;g.beginPath();
 data.forEach((v,i)=>{const x=i/(data.length-1)*(c.width-4)+2;if(i)g.lineTo(x,y(v));else g.moveTo(x,y(v));});
 g.stroke();
}
async function tick(){
 let d;try{d=await(await fetch('/api/status')).json();}catch(e){return;}
 const s=d.status,c=d.ctl||{},car=c.car;
 const online=s.online!==false&&s.state&&s.state!=='OFFLINE'&&s.state!=='NOT_RUNNING';
 const state=online?s.state:'OFFLINE';
 const carReady=!!(car&&typeof car.engine==='boolean'&&typeof car.start_allowed==='boolean');
 const engineOn=!!(carReady&&car.engine);
 const crashed=online&&Number(s.crash_latched)===1;
 const emergency=online&&(s.cause==='DRIVER_UNRESPONSIVE'||state==='UNRESPONSIVE');
 const startAllowed=online&&s.start==='allowed'&&s.state!=='LOCKED'&&!crashed;
 const locked=online&&!startAllowed;
 el('banner').className=state;
 el('bstate').textContent=crashed?'CRASH — PROPULSION CUT':
  (emergency?'DRIVER UNRESPONSIVE — HAZARD LIGHTS & HORN ACTIVE':state);
 el('bsub').textContent=online?(crashed?'airbags deployed · egress open · backup cap active · restart blocked':
  (emergency?'automatic coast/cap active · any vehicle control clears alert':'cause: '+s.cause+'  |  alarm: '+s.alarm)):'no data from the guardian (is it running on the VM?)';
 setb('b_throttle',car,'throttle',!carReady||!engineOn);
 el('b_release').disabled=!carReady||!car.doors_locked||Number(s.speed_kph)>0;
 el('b_crash').disabled=!carReady||!online||crashed||!engineOn||Number(s.speed_kph)<=0;
 el('b_reset').disabled=!carReady||!crashed;
 setb('b_overheat',c.sensor,'overheat');
 setb('b_surge',c.sensor,'surge');
 setb('b_silence',c.sensor,'silent');
 const monitorReady=!!(car&&typeof car.monitor==='boolean');
 setb('b_monitor',monitorReady?car:null,'monitor');
 if(monitorReady)el('b_monitor').textContent='Driver monitor: '+(car.monitor?'on':'off');
 el('b_kill').disabled=!c.sensor;
 el('b_start').disabled=!carReady||!online||engineOn||(!startAllowed&&!crashed);
 el('b_start').className='btn primary'+(engineOn?' on':'');
 el('b_stop').disabled=!carReady||!engineOn;
 el('b_input').disabled=!carReady||!engineOn;
 el('car-demo').className='car-demo'+(engineOn?' running':'')+(Number(s.speed_kph)>0?' moving':'')+
  (emergency?' emergency':'')+(crashed?' crashed':'');
 el('headlight').classList.toggle('lit',!!(car&&car.headlights));
 el('tail-light').classList.toggle('lit',!!(car&&car.tail_lights));
 el('hazard-front').classList.toggle('lit',!!(car&&car.hazard));
 el('hazard-rear').classList.toggle('lit',!!(car&&car.hazard));
 setHornActive(emergency);
 el('engine-state').textContent=engineOn?'ENGINE RUNNING':'ENGINE OFF';
 el('demo-speed').textContent=(online?s.speed_kph:'--')+' kph';
 el('demo-guardian').textContent=online?state:'OFFLINE';
 el('demo-start').textContent=online?(startAllowed?'ALLOWED':'BLOCKED'):'unavailable';
 const egressOpen=crashed&&Number(s.egress_open)===1;
 const doorsLocked=online&&!egressOpen&&s.doors!=='FREE';
 el('demo-doors').textContent=egressOpen?'AUTO-OPENED (EGRESS)':(doorsLocked?'LOCKED':'FREE');
 el('demo-doors').className=egressOpen?'active':'';
 el('door-lock-mark').textContent=egressOpen?'EGRESS':(doorsLocked?'LOCKED':'FREE');
 el('door-lock-mark').classList.toggle('locked',doorsLocked);
 const airbagsDeployed=crashed&&Number(s.airbags_deployed)===1;
 const backupCapActive=crashed&&Number(s.backup_cap_active)===1;
 el('demo-airbags').textContent=airbagsDeployed?'DEPLOYED':'STOWED';
 el('demo-airbags').className=airbagsDeployed?'active':'';
 el('demo-voltage').textContent=online?(Number(s.voltage_mv)/1000).toFixed(1)+' V':'-- V';
 el('demo-voltage').className=crashed?'critical':'';
 el('demo-backup').textContent=backupCapActive?'ACTIVE':'STANDBY';
 el('demo-backup').className=backupCapActive?'active':'';
 el('demo-alarm').textContent=online?s.alarm:'UNKNOWN';
 const badge=el('lock-badge'),message=el('lock-message');
 if(crashed){
  badge.className='status-chip locked';
  badge.textContent='CRASH LATCHED · RESET REQUIRED';
  message.className='demo-message emergency';
  message.textContent='Propulsion cut. Airbags deployed; doors auto-opened for egress. Backup capacitor reserve remains active. Reset is required before restart.';
 }else if(!online){
  badge.className='status-chip offline';
  badge.textContent='GUARDIAN OFFLINE';
  message.className='demo-message offline';
  message.textContent='Guardian status is unavailable; starting is disabled.';
 }else if(emergency){
  badge.className='status-chip locked';
  badge.textContent='AUTOMATIC SAFETY TAKEOVER';
  message.className='demo-message emergency';
  message.textContent='DRIVER UNRESPONSIVE — HAZARD LIGHTS & HORN ACTIVE. Speed is coasting down; doors are released.';
 }else if(locked){
  badge.className='status-chip locked';
  badge.textContent='AUTO-LOCK: START BLOCKED';
  message.className='demo-message locked';
  message.textContent='Ignition locked: '+whyText(s.cause,s)+'. Doors are released while the Guardian fault is active.';
 }else{
  badge.className='status-chip ready';
  badge.textContent='START ENABLED';
  if(!carReady){
   message.className='demo-message offline';
   message.textContent='Guardian allows starting, but the VM vehicle simulator needs the updated build before car controls can work.';
  }else if(state!=='NORMAL'){
   message.className='demo-message locked';
   message.textContent='Guardian detected a problem; doors are released while it is active.';
  }else{
   message.className='demo-message';
   message.textContent=engineOn
    ?'Doors auto-lock when the engine starts and whenever the vehicle moves. Interior release is available while stopped.'
    :'Doors are FREE with the engine off; starting automatically locks them.';
  }
 }
 if(online){
  setv('speed',s.speed_kph);
  el('fill').style.width=Math.min(100,s.speed_kph/SPEED_MAX*100)+'%';
  const ce=el('ceil');
  if(s.speed_ceiling_kph>=0){ce.style.display='block';ce.style.left=(s.speed_ceiling_kph/SPEED_MAX*100)+'%';
   el('ceiltxt').textContent='ceiling '+s.speed_ceiling_kph+' kph';}
  else{ce.style.display='none';el('ceiltxt').textContent='no ceiling';}
  setv('thr',s.throttle_allowed);
  setv('start',s.start,s.start==='allowed'?'good':'bad');
  setv('doors',s.doors,s.egress_open===1?'good':(s.doors==='FREE'?'good':'bad'));
  setv('alarm',s.alarm,s.alarm==='ON'?'bad':'good');
  setv('timing',s.late_ticks+' late / '+s.max_gap_ms+' ms');
 }
 const h=d.history||[];
 spark('c1',h.map(x=>x.speed),0,SPEED_MAX,online&&s.speed_ceiling_kph>=0?s.speed_ceiling_kph:null,'#4da3ff');
 spark('c2',h.map(x=>x.temp),0,TEMP_MAX,TEMP_HOT,'#ff9f43');
 spark('c3',h.map(x=>x.volt),VOLT_MIN,VOLT_MAX,VOLT_SURGE,'#c792ea');
 el('events').textContent=(d.events||[]).slice().reverse().map(e=>e.time+'  '+e.text).join('\\n');
}
setInterval(tick,500);tick();
</script></body></html>"""


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def _send(self, body, ctype):
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path.startswith("/api/status"):
            with lock:
                payload = {"status": latest, "history": list(history),
                           "events": events[-30:], "ctl": dict(ctl)}
            self._send(json.dumps(payload).encode(), "application/json")
        else:
            self._send(PAGE.encode(), "text/html; charset=utf-8")

    def do_POST(self):
        if self.path != "/api/cmd":
            self.send_response(404)
            self.end_headers()
            return
        try:
            n = int(self.headers.get("Content-Length", 0))
            req = json.loads(self.rfile.read(n) or b"{}")
        except (ValueError, TypeError):
            req = {}
        target, cmd = req.get("target"), req.get("cmd")
        if target not in ALLOWED or cmd not in ALLOWED[target][1]:
            self._send(json.dumps({"ok": False, "error": "bad command"}).encode(), "application/json")
            return
        reply = send_cmd(ALLOWED[target][0], cmd, timeout=1.5)
        self._send(json.dumps({"ok": reply is not None, "reply": reply}).encode(), "application/json")


if __name__ == "__main__":
    threading.Thread(target=poller, daemon=True).start()
    print(f"Dashboard on http://127.0.0.1:{HTTP_PORT}  (VM {VM_IP}, ports {STATUS_PORT}/{SENSOR_PORT}/{CAR_PORT})")
    ThreadingHTTPServer(("127.0.0.1", HTTP_PORT), H).serve_forever()