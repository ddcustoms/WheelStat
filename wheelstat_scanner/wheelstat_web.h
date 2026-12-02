#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <esp_wifi.h>
#include <Preferences.h>
#include "wheelstat_proto.h"
#include "wheelstat_load.h"

// WheelStat web UI (display unit only).
//
// The display unit runs its own Wi-Fi access point (WPA2) on the ESP-NOW channel, so the
// repeater link keeps working. A phone connects to it and opens http://192.168.4.1/.
//
// Threads:
//  - The HTTP server (core WebServer library, no extra libraries) runs in its own task pinned
//    to core 0, so it answers while loop() (core 1) is blocked in a BLE scan.
//  - The web task never touches sensor data or settings. Commands typed or clicked on the
//    page go through a one-slot "command bridge" to loop(), which runs them with the same
//    handleCommand() the serial port uses and sends the captured text back.
//  - loop() also builds a JSON status snapshot once a second; the web task serves a copy.
//
// The sketch calls webService(runCommand, buildStatus) from loop().

static const char*    WEB_SSID            = "WheelStat";    // Wi-Fi network name
static const char*    WEB_DEFAULT_PASS    = "tpms1234";     // WPA2 needs 8-63 characters
static const uint8_t  WEB_MAX_CLIENTS     = 2;
static const uint32_t WEB_CMD_TIMEOUT_MS  = 70000;          // "scan 60" via the page still fits
static const uint32_t WEB_STATUS_MS       = 1000;
static const size_t   WEB_CMD_MAX         = 120;

typedef String (*WebRunFn)(const String& line);
typedef void   (*WebStatusFn)(String& json);

static WebServer*        webSrv       = nullptr;
static TaskHandle_t      webTaskH     = nullptr;
static SemaphoreHandle_t webMtx       = nullptr;   // guards everything shared below
static SemaphoreHandle_t webDone      = nullptr;   // loop() -> web task: reply ready
static volatile bool     webWantOn    = false;     // loop() asks the web task to start/stop the server
static volatile bool     webUp        = false;     // server listening (set by the web task)
static String            webStatusJson = "{}";
static char              webCmdLine[WEB_CMD_MAX + 1];
static bool              webCmdPending = false;
static uint32_t          webCmdSeq     = 0;
static uint32_t          webReplySeq   = 0;
static uint32_t          webCmdPostedMs = 0;
static String            webReply;
static String            webSsid, webPass;
static bool              webEnabled    = false;   // saved setting
static bool              webApUp       = false;

extern const char WEB_PAGE[];

// ------------------------------------------------------------------
// Settings
// ------------------------------------------------------------------
inline bool webPassValid(const String& p) { return p.length() >= 8 && p.length() <= 63; }

inline void webLoadSettings() {
  Preferences pr;
  pr.begin("wheelstat", true);
  webEnabled = pr.getBool("web", false);
  webPass    = pr.getString("webpass", WEB_DEFAULT_PASS);
  pr.end();
  if (!webPassValid(webPass)) webPass = WEB_DEFAULT_PASS;
  webSsid = WEB_SSID;
}

inline void webSaveSettings() {
  Preferences pr;
  pr.begin("wheelstat", false);
  pr.putBool("web", webEnabled);
  pr.putString("webpass", webPass);
  pr.end();
}

// ------------------------------------------------------------------
// Web task (core 0)
// ------------------------------------------------------------------
// Hands a command to loop() and waits for its output
static String webExec(const String& line) {
  xSemaphoreTake(webDone, 0);                       // drop a late reply to an earlier, timed-out command
  xSemaphoreTake(webMtx, portMAX_DELAY);
  if (webCmdPending) { xSemaphoreGive(webMtx); return "Busy with the previous command - try again."; }
  uint32_t seq = webCmdSeq + 1;
  webCmdSeq = seq;
  strlcpy(webCmdLine, line.c_str(), sizeof(webCmdLine));
  webCmdPending = true;
  webCmdPostedMs = millis();
  xSemaphoreGive(webMtx);

  uint32_t t0 = millis();
  while (millis() - t0 < WEB_CMD_TIMEOUT_MS) {
    if (xSemaphoreTake(webDone, pdMS_TO_TICKS(500)) != pdTRUE) continue;
    xSemaphoreTake(webMtx, portMAX_DELAY);
    bool mine = (webReplySeq == seq);
    String r = mine ? webReply : String();
    xSemaphoreGive(webMtx);
    if (mine) return r;
  }
  return "Timed out waiting for the display unit. The command may still run.";
}

static void webHandleRoot() {
  uint32_t t0 = millis();
  webSrv->sendHeader("Cache-Control", "no-store");
  webSrv->send_P(200, "text/html", WEB_PAGE);
  loadNoteWebReq(millis() - t0);
}

static void webHandleStatus() {
  uint32_t t0 = millis();
  xSemaphoreTake(webMtx, portMAX_DELAY);
  String s = webStatusJson;
  xSemaphoreGive(webMtx);
  webSrv->sendHeader("Cache-Control", "no-store");
  webSrv->send(200, "application/json", s);
  loadNoteWebReq(millis() - t0);
}

static void webHandleCmd() {
  String c = webSrv->arg("c");
  c.trim();
  if (c.length() == 0 || c.length() > WEB_CMD_MAX) { webSrv->send(400, "text/plain", "Bad command"); return; }
  for (size_t i = 0; i < c.length(); i++) if (c[i] < 32) c[i] = ' ';   // one line only
  webSrv->sendHeader("Cache-Control", "no-store");
  webSrv->send(200, "text/plain", webExec(c));
}

static void webTask(void*) {
  for (;;) {
    if (webWantOn && !webUp)      { webSrv->begin(); webUp = true; }
    else if (!webWantOn && webUp) { webSrv->stop();  webUp = false; }
    if (webUp) webSrv->handleClient();
    vTaskDelay(pdMS_TO_TICKS(webUp ? 2 : 50));
  }
}

// ------------------------------------------------------------------
// Called from loop() / command handlers (core 1)
// ------------------------------------------------------------------
inline void webCreateTask() {
  if (webTaskH) return;
  webMtx  = xSemaphoreCreateMutex();
  webDone = xSemaphoreCreateBinary();
  webSrv  = new WebServer(80);
  webSrv->on("/", HTTP_GET, webHandleRoot);
  webSrv->on("/api/status", HTTP_GET, webHandleStatus);
  webSrv->on("/api/cmd", HTTP_POST, webHandleCmd);
  webSrv->onNotFound([]() { webSrv->send(404, "text/plain", "Not found"); });
  // Core 0 runs the Wi-Fi and BLE stacks at high priority; this task only gets the idle time
  // left over, which is plenty for a page every couple of seconds.
  xTaskCreatePinnedToCore(webTask, "web", 6144, nullptr, 1, &webTaskH, 0);
  loadWatchTask(LOAD_TASK_WEB, webTaskH);
}

// Starts the access point and the server. False if the AP would not start.
inline bool webStart() {
  if (webApUp) return true;
  WiFi.mode(WIFI_AP_STA);                    // STA stays for ESP-NOW
  // Same channel as ESP-NOW: an AP decides the radio's channel, so anything else would cut the repeater off
  if (!WiFi.softAP(webSsid.c_str(), webPass.c_str(), WS_NOW_CHANNEL, 0, WEB_MAX_CLIENTS)) {
    WiFi.mode(WIFI_STA);
    esp_wifi_set_channel(WS_NOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
    return false;
  }
  webApUp = true;
  webCreateTask();
  webWantOn = true;
  for (int i = 0; i < 100 && !webUp; i++) delay(10);
  return true;
}

inline void webStop() {
  if (!webApUp) return;
  webWantOn = false;
  for (int i = 0; i < 100 && webUp; i++) delay(10);
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  esp_wifi_set_channel(WS_NOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  webApUp = false;
  loadNoteClients(0);
}

inline bool webRunning() { return webApUp; }

// From loop(): runs a waiting web command and refreshes the status snapshot
inline void webService(WebRunFn run, WebStatusFn status) {
  static uint32_t lastStatus = 0, lastClients = 0;
  if (!webTaskH) return;                     // never started

  char line[WEB_CMD_MAX + 1];
  bool have = false;
  uint32_t seq = 0, posted = 0;
  xSemaphoreTake(webMtx, portMAX_DELAY);
  if (webCmdPending) {
    memcpy(line, webCmdLine, sizeof(line));
    seq = webCmdSeq;
    posted = webCmdPostedMs;
    webCmdPending = false;
    have = true;
  }
  xSemaphoreGive(webMtx);

  if (have) {
    loadNoteCmdWait(millis() - posted);
    String r = run(String(line));            // may be "web off": still hand the reply back so the task is not left waiting
    xSemaphoreTake(webMtx, portMAX_DELAY);
    webReply = r;
    webReplySeq = seq;
    xSemaphoreGive(webMtx);
    xSemaphoreGive(webDone);
    lastStatus = 0;                          // show the effect straight away
  }

  if (!webApUp) return;
  uint32_t now = millis();
  if (now - lastClients >= 1000) {
    lastClients = now;
    loadNoteClients(WiFi.softAPgetStationNum());
  }
  if (now - lastStatus >= WEB_STATUS_MS) {
    lastStatus = now;
    String s;
    s.reserve(4096);
    status(s);
    xSemaphoreTake(webMtx, portMAX_DELAY);
    webStatusJson = std::move(s);
    xSemaphoreGive(webMtx);
  }
}

inline void webPrintStatus(Print& out) {
  out.printf("Web server    : %s (saved setting: %s)\n", webApUp ? "ON" : "OFF", webEnabled ? "on" : "off");
  out.printf("Wi-Fi network : %s  (WPA2, password \"%s\", channel %d)\n", webSsid.c_str(), webPass.c_str(), WS_NOW_CHANNEL);
  if (webApUp)
    out.printf("Address       : http://%s/   %u phone(s) connected\n", WiFi.softAPIP().toString().c_str(),
               (unsigned)WiFi.softAPgetStationNum());
}

// JSON string with escaping (names are typed by the user)
inline void webJsonStr(String& j, const String& s) {
  j += '"';
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { j += '\\'; j += c; }
    else if ((uint8_t)c < 32)  { j += ' '; }
    else j += c;
  }
  j += '"';
}

inline void webJsonNum(String& j, float v, int dec) {
  if (isnan(v)) j += "null"; else j += String(v, dec);
}

// ------------------------------------------------------------------
// The page: one file, no external resources (the phone has no internet on this network)
// ------------------------------------------------------------------
const char WEB_PAGE[] PROGMEM = R"WSPAGE(<!DOCTYPE html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>WheelStat</title>
<style>
body{font-family:system-ui,sans-serif;margin:0;background:#f4f5f7;color:#1d2330}
header{background:#1d2330;color:#fff;padding:10px 14px;display:flex;flex-wrap:wrap;gap:10px;align-items:center}
header h1{font-size:18px;margin:0 12px 0 0}
.pill{font-size:12px;padding:2px 8px;border-radius:10px;background:#3a4256}
.ok{background:#1e7d4f}.warn{background:#b7791f}.bad{background:#c53030}
main{padding:10px;max-width:1000px;margin:auto}
section{background:#fff;border-radius:8px;padding:10px 12px;margin-bottom:10px;box-shadow:0 1px 2px #0002}
h2{font-size:15px;margin:2px 0 8px}
table{border-collapse:collapse;width:100%;font-size:14px}
th,td{text-align:left;padding:4px 6px;border-bottom:1px solid #e3e6eb;white-space:nowrap}
th{font-weight:600;color:#556}
td.al{color:#c53030;white-space:normal}
.fresh{color:#1e7d4f}.stale{color:#b7791f}.lost{color:#c53030;font-weight:600}
.alarm{background:#fde8e8;color:#9b1c1c;padding:6px 8px;border-radius:6px;margin:4px 0}
button{font-size:14px;padding:5px 10px;margin:2px;border:1px solid #9aa3b5;border-radius:6px;background:#fff}
button.on{background:#1d2330;color:#fff}
input,select{font-size:14px;padding:4px;border:1px solid #9aa3b5;border-radius:4px}
input.nm{width:12em}input.num{width:5em}
pre{background:#1d2330;color:#dfe3ea;padding:8px;border-radius:6px;overflow:auto;font-size:12px;max-height:320px}
.row{display:flex;flex-wrap:wrap;gap:6px;align-items:center;margin:4px 0}
.muted{color:#778;font-size:12px}
</style></head><body>
<header><h1>WheelStat</h1><span id="conn" class="pill">connecting...</span><span id="hdr" class="pill"></span></header>
<main>
<section id="alarmsec"><h2>Alarms</h2><div id="alarms" class="muted">-</div>
<button onclick="cmd('ack')">Acknowledge lost-sensor alerts</button></section>
<section><h2>Tyres</h2><div id="tyres"></div>
<div class="muted">Age = time since the sensor itself was last heard (also when heard through the repeater).</div></section>
<section><h2>Controls</h2>
<div class="row">Monitoring: <button id="monOn" onclick="cmd('monitor on')">On</button><button id="monOff" onclick="cmd('monitor off')">Off</button></div>
<div class="row">Radios: <button id="rBLE" onclick="cmd('radio ble')">BLE</button><button id="r433" onclick="cmd('radio 433')">433</button><button id="rBOTH" onclick="cmd('radio both')">Both</button> <span id="rfst" class="muted"></span></div>
<div class="row">Repeater: <button id="pAUTO" onclick="cmd('repeater auto')">Auto</button><button id="pON" onclick="cmd('repeater on')">On</button><button id="pOFF" onclick="cmd('repeater off')">Off</button> <span id="rptst" class="muted"></span></div>
</section>
<section><h2>Sensor setup</h2><div id="setup"></div>
<div class="row"><button onclick="cmd('scan 5')">Scan 5 s</button><span class="muted">then add from the list:</span>
<input id="addIdx" class="num" placeholder="idx"><input id="addName" class="nm" placeholder="name, e.g. Axle 1 Right">
<button onclick="addS()">Add</button></div></section>
<section><h2>Alarm limits</h2><div id="limits"></div>
<button onclick="saveLim()">Save changed limits</button><button onclick="if(confirm('Reset all limits to defaults?'))cmd('limit default')">Defaults</button>
<div class="muted">Empty or "off" disables that alarm.</div></section>
<section><h2>Console</h2><div class="row"><input id="cl" style="flex:1" placeholder="any serial command, e.g. help">
<button onclick="runCl()">Run</button></div><pre id="out">Output of commands appears here.</pre></section>
<section><h2>Load</h2><div id="load" class="muted">-</div>
<button onclick="cmd('load')">Details</button><button onclick="if(confirm('Clear the saved worst-case load figures?'))cmd('load reset')">Reset peaks</button></section>
</main>
<script>
var st=null,setupSig='',limSig='';
var LIM=[['high','High pressure','psi'],['low','Low pressure','psi'],['loss','Pressure loss','psi/min'],['temp','High temp','C'],['batt','Low battery','V'],['signal','Low signal','dBm'],['lost','Sensor lost after','s']];
function $(i){return document.getElementById(i)}
function esc(s){return String(s).replace(/[&<>"]/g,function(c){return{'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]})}
function q(s){return '"'+s+'"'}
async function cmd(c){
  $('out').textContent='> '+c+'\n(waiting...)';
  try{var r=await fetch('/api/cmd',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'c='+encodeURIComponent(c)});
  var t=await r.text();$('out').textContent='> '+c+'\n'+t;}catch(e){$('out').textContent='> '+c+'\nNo answer: '+e;}
  setupSig='';limSig='';refresh();
}
function runCl(){var c=$('cl').value.trim();if(c)cmd(c);}
$('cl').addEventListener('keydown',function(e){if(e.key==='Enter')runCl();});
function addS(){var i=$('addIdx').value.trim(),n=$('addName').value.trim();if(i!=='')cmd('add '+i+(n?' '+n:''));}
function saveS(i){var n=$('nm'+i).value.trim(),v=$('vh'+i).value,s=st.sensors.find(function(x){return x.i==i});
  if(!s)return;var p=Promise.resolve();
  if(n&&n!==s.name)p=p.then(function(){return cmd('name '+i+' '+n)});
  if(v!=s.veh)p=p.then(function(){return cmd('assign '+i+' '+['none','car','trailer'][v])});}
function remS(i,n){if(confirm('Stop monitoring '+n+'?'))cmd('remove '+i);}
async function saveLim(){for(var k=0;k<LIM.length;k++){var id=LIM[k][0],e=$('lim_'+id),v=e.value.trim().toLowerCase(),cur=st.lim[id];
  var nv=(v===''||v==='off')?null:parseFloat(v);if(nv!==null&&isNaN(nv)){alert(LIM[k][1]+': not a number');return;}
  if(nv===cur||(nv!==null&&cur!==null&&Math.abs(nv-cur)<0.05))continue;await cmd('limit '+id+' '+(nv===null?'off':v));}}
function fmt(v,d){return v===null||v===undefined?'-':Number(v).toFixed(d)}
function ageCls(s){if(s.age===null)return 'lost';if(st.lim.lost!==null&&s.age>st.lim.lost)return 'lost';return s.age>30?'stale':'fresh';}
function tyreTable(list){
  var h='<table><tr><th>Tyre</th><th>psi</th><th>bar</th><th>&deg;C</th><th>Batt</th><th>Age</th><th>Via</th><th>RSSI</th><th>Alerts</th></tr>';
  list.forEach(function(s){
    var age=s.age===null?'never':(s.age<120?s.age+' s':Math.round(s.age/60)+' min');
    var data=s.psi===null?'<td colspan="4" class="muted">'+(s.age===null?'':'not decoded '+esc(s.raw))+'</td>':
      '<td>'+fmt(s.psi,1)+'</td><td>'+fmt(s.psi*0.0689476,2)+'</td><td>'+fmt(s.t,0)+'</td><td>'+(s.bp!==null&&s.bp!==undefined?fmt(s.bp,0)+' %':(s.v===null||s.v===undefined?'-':fmt(s.v,1)+' V'))+'</td>';
    h+='<tr><td><b>'+esc(s.name)+'</b></td>'+data+'<td class="'+ageCls(s)+'">'+age+'</td><td>'+esc(s.via)+'</td><td>'+(s.age===null?'-':s.rssi)+
       '</td><td class="al">'+esc(s.al)+(s.muted?' [muted]':'')+'</td></tr>';});
  return h+'</table>';
}
function render(){
  $('hdr').textContent='up '+Math.floor(st.up/60)+' min'+(st.mon?'':' - monitoring OFF');
  $('hdr').className='pill '+(st.mon?'':'warn');
  var groups=[[1,'Car'],[2,'Trailer'],[0,'Not assigned']],h='';
  groups.forEach(function(g){var l=st.sensors.filter(function(s){return s.veh==g[0]});if(l.length)h+='<h3>'+g[1]+'</h3>'+tyreTable(l);});
  $('tyres').innerHTML=h||'<div class="muted">No sensors yet - see Sensor setup.</div>';
  var a=st.sensors.filter(function(s){return s.al});
  $('alarms').innerHTML=a.length?a.map(function(s){return '<div class="alarm">'+esc(s.title)+': '+esc(s.al)+(s.muted?' [muted]':'')+'</div>'}).join(''):'<span class="muted">No active alarms.</span>';
  ['On','Off'].forEach(function(x){$('mon'+x).className=(st.mon==(x==='On'))?'on':''});
  ['BLE','433','BOTH'].forEach(function(x){$('r'+x).className=st.radio===x?'on':''});
  $('rfst').textContent='433 MHz: '+st.rf433;
  ['AUTO','ON','OFF'].forEach(function(x){$('p'+x).className=st.rpt.mode===x?'on':''});
  $('rptst').textContent=st.rpt.state+(st.rpt.name?' ('+st.rpt.name+')':'');
  var sig=JSON.stringify(st.sensors.map(function(s){return [s.i,s.key,s.name,s.veh]}));
  var editing=document.activeElement&&document.activeElement.tagName==='INPUT';
  if(sig!==setupSig&&!editing){setupSig=sig;
    var t='<table><tr><th>#</th><th>Sensor</th><th>Name</th><th>Vehicle</th><th></th></tr>';
    st.sensors.forEach(function(s){t+='<tr><td>'+s.i+'</td><td>'+esc(s.key)+'<br><span class="muted">'+esc(s.fam)+'</span></td>'+
      '<td><input class="nm" id="nm'+s.i+'" value="'+esc(s.name)+'" maxlength="24"></td><td><select id="vh'+s.i+'">'+
      ['-','Car','Trailer'].map(function(n,k){return '<option value="'+k+'"'+(k==s.veh?' selected':'')+'>'+n+'</option>'}).join('')+
      '</select></td><td><button onclick="saveS('+s.i+')">Save</button><button onclick="remS('+s.i+','+esc(JSON.stringify(s.name))+')">Remove</button></td></tr>';});
    $('setup').innerHTML=st.sensors.length?t+'</table>':'<div class="muted">No sensors yet.</div>';}
  var ls=JSON.stringify(st.lim);
  if(ls!==limSig&&!editing){limSig=ls;
    $('limits').innerHTML=LIM.map(function(l){var v=st.lim[l[0]];return '<div class="row"><span style="width:10em">'+l[1]+'</span><input class="num" id="lim_'+l[0]+'" value="'+(v===null?'off':v)+'"> '+l[2]+'</div>'}).join('');}
  var L=st.load;
  $('load').innerHTML='CPU now '+(L.cpu[0]===null?'n/a':L.cpu[0]+'% / '+L.cpu[1]+'%')+' (core 0 / 1), worst '+L.cpuPk[0]+'% / '+L.cpuPk[1]+'%'+
    '<br>Free memory '+Math.round(L.heap/1024)+' KB, lowest '+(L.heapMin===null?'-':Math.round(L.heapMin/1024))+' KB of '+Math.round(L.heapTotal/1024)+' KB'+
    '<br>Phones connected '+L.clients+', slowest request '+L.webMs+' ms. Covers '+L.minutes+' min.';
}
async function refresh(){
  try{var r=await fetch('/api/status',{cache:'no-store'});st=await r.json();render();$('conn').textContent='connected';$('conn').className='pill ok';}
  catch(e){$('conn').textContent='no connection';$('conn').className='pill bad';}
}
setInterval(refresh,2000);refresh();
</script></body></html>)WSPAGE";
