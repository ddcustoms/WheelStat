#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <esp_wifi.h>
#include <Preferences.h>
#include "wheelstat_proto.h"
#include "wheelstat_433.h"
#include "wheelstat_gui.h"       // GuiSnapshot / GuiLog: the page shows exactly what the touchscreen shows
#include "wheelstat_load.h"
#include "wheelstat_web_page.h"

// WheelStat web UI (built in unless the sketch is compiled with WS_ENABLE_WEB 0).
//
// The display unit runs its own Wi-Fi access point (WPA2) on the ESP-NOW channel, so the repeater
// link keeps working. The RF unit has nothing to do with it: it only receives and forwards.
// Switched on and off with "web on|off" or the touchscreen's Menu > Display (saved in flash; when
// never set, on for a unit without a touchscreen and off for one with). A phone or tablet joins "WheelStat" and opens http://192.168.4.1/. The page
// (wheelstat_web_page.h) is a copy of the touchscreen UI: same tyre view, alarm pop-ups, menus,
// scan, wheel picture, setup wizard and alarm log. It works with or without a touchscreen fitted.
//
// Threads:
//  - The HTTP server (core WebServer library, no extra libraries) runs in its own task pinned to
//    core 0, so it answers while loop() (core 1) is busy in a BLE scan.
//  - The web task never touches sensor data or settings. loop() hands it the same GuiSnapshot and
//    GuiLog the touchscreen gets (webSubmit / webSubmitLog, copied under a mutex); the task turns
//    its own copy into JSON per request.
//  - Taps on the page become serial command text in a queue (POST /api/q), which loop() runs one
//    per pass through handleCommand() (webTakeCommand), exactly like touchscreen taps.
//  - The Console tab (POST /api/cmd) waits for the answer: the command goes to loop() through a
//    one-slot bridge, runs with its output captured by Con, and the text comes back. The server
//    answers nothing else meanwhile (one request at a time), so the page pauses for long commands.
//
// Endpoints: GET /  GET /api/s (snapshot)  GET /api/log  GET /api/load  POST /api/q  POST /api/cmd

static const char*    WEB_SSID            = WS_WEB_SSID;    // Wi-Fi network name
static const char*    WEB_DEFAULT_PASS    = "tpms1234";     // WPA2 needs at least 8 characters
static const uint8_t  WEB_MAX_CLIENTS     = 2;
static const uint32_t WEB_CMD_TIMEOUT_MS  = 70000;          // "scan 60" from the console still fits
static const size_t   WEB_CMD_MAX         = 120;
static const uint8_t  WEB_CMDQ            = 12;

typedef String (*WebRunFn)(const String& line);

static WebServer*        webSrv        = nullptr;
static TaskHandle_t      webTaskH      = nullptr;
static SemaphoreHandle_t webMtx        = nullptr;   // console bridge (below)
static SemaphoreHandle_t webDone       = nullptr;   // loop() -> web task: console reply ready
static SemaphoreHandle_t webSnapMtx    = nullptr;   // snapshot and log copies
static volatile bool     webWantOn     = false;     // loop() asks the web task to start/stop the server
static volatile bool     webUp         = false;     // server listening (set by the web task)
static char              webCmdLine[WEB_CMD_MAX + 1];
static bool              webCmdPending = false;
static uint32_t          webCmdSeq     = 0;
static uint32_t          webReplySeq   = 0;
static uint32_t          webCmdPostedMs = 0;
static String            webReply;
static String            webSsid, webPass;
static bool              webEnabled    = true;      // saved setting
static volatile bool     webApUp       = false;

// Snapshot: written by loop() (webShared), copied by the web task per request (webView)
static GuiSnapshot&      webShared    = wsBigBuffer<GuiSnapshot>();   // PSRAM when there is some (wheelstat_gui.h)
static GuiSnapshot&      webView      = wsBigBuffer<GuiSnapshot>();
static GuiLog&           webLogShared = wsBigBuffer<GuiLog>();
static GuiLog&           webLogView   = wsBigBuffer<GuiLog>();
static bool              webHaveSnap   = false;
static volatile uint8_t  webClients    = 0;

// Page taps waiting for loop() (like the touchscreen's queue: oldest dropped when full)
static portMUX_TYPE      webQMux = portMUX_INITIALIZER_UNLOCKED;
static char              webQ[WEB_CMDQ][WS_GUI_CMD_LEN];
static uint8_t           webQHead = 0, webQCount = 0;

// ------------------------------------------------------------------
// Settings
// ------------------------------------------------------------------
inline bool webPassValid(const String& p) {
  if (p.length() < 8 || p.length() > WS_WEB_PASS_MAX) return false;   // WPA2: 8-63; 60 so taps can send it
  for (size_t i = 0; i < p.length(); i++) if (p[i] <= ' ' || p[i] > '~') return false;   // printable, no spaces
  return true;
}

inline void webLoadSettings(bool defaultOn) {
  Preferences pr;
  pr.begin("wheelstat", true);
  webEnabled = pr.getBool("web", defaultOn);   // never set: on only when there is no touchscreen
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
// JSON, streamed in chunks (the snapshot is ~10 KB: no big String on the heap)
// ------------------------------------------------------------------
struct WebJson {
  char   b[1024];
  size_t n = 0;
  void flush() { if (n) { webSrv->sendContent(b, n); n = 0; } }
  void put(char c) { if (n >= sizeof(b)) flush(); b[n++] = c; }
  void raw(const char* s) { while (*s) put(*s++); }
  void str(const char* s) {
    put('"');
    for (; *s; s++) {
      char c = *s;
      if (c == '"' || c == '\\') { put('\\'); put(c); }
      else if ((uint8_t)c < 32)  put(' ');
      else put(c);                                   // UTF-8 bytes pass through
    }
    put('"');
  }
  void key(const char* k) { put(','); put('"'); raw(k); raw("\":"); }
  void u(uint32_t v) { char t[12]; snprintf(t, sizeof(t), "%lu", (unsigned long)v); raw(t); }
  void i(int32_t v)  { char t[12]; snprintf(t, sizeof(t), "%ld", (long)v); raw(t); }
  void f(float v, int dec) {
    if (isnan(v) || isinf(v)) { raw("null"); return; }
    char t[24];
    snprintf(t, sizeof(t), "%.*f", dec, (double)v);
    raw(t);
  }
  void b1(bool v) { put(v ? '1' : '0'); }
  // ,"k":value
  void ku(const char* k, uint32_t v)        { key(k); u(v); }
  void ki(const char* k, int32_t v)         { key(k); i(v); }
  void kb(const char* k, bool v)            { key(k); b1(v); }
  void ks(const char* k, const char* v)     { key(k); str(v); }
  void kf(const char* k, float v, int dec)  { key(k); f(v, dec); }
};

static void webBeginJson() {
  webSrv->sendHeader("Cache-Control", "no-store");
  webSrv->setContentLength(CONTENT_LENGTH_UNKNOWN);   // chunked
  webSrv->send(200, "application/json", "");
}
static void webEndJson(WebJson& j) {
  j.flush();
  webSrv->sendContent("");                            // last chunk
}

static void webJsonTyre(WebJson& j, const GuiTyre& t) {
  j.raw("{\"i\":"); j.u(t.idx);
  j.ku("v", t.vehicle);   j.ku("p", t.pos);
  j.ku("al", t.alarms);   j.ku("ak", t.acked);
  j.kb("sn", t.seen);     j.kb("dc", t.decoded);   j.kb("pk", t.parked);
  j.ks("k", t.key);       j.ks("lb", t.label);   j.ks("ti", t.title);
  j.ks("via", t.via);     j.ks("fam", t.family);
  j.ku("ls", t.lastSeenMs);
  j.kf("psi", t.decoded ? t.psi : NAN, 1);
  j.ki("tc", t.tempC);
  j.kf("bv", t.battV, 2); j.kf("bp", t.battPct, 0);
  j.ki("rs", t.rssi);
  j.key("at"); j.put('[');
  for (int b = 0; b < 8; b++) { if (b) j.put(','); j.u(t.alarmAt[b]); }
  j.put(']');
  j.key("tx"); j.put('[');
  for (int b = 0; b < 8; b++) { if (b) j.put(','); j.str((t.alarms & (1 << b)) ? t.alarmText[b] : ""); }
  j.raw("]}");
}

static void webHandleStatus() {
  uint32_t t0 = millis();
  bool have;
  uint32_t logSeq;
  xSemaphoreTake(webSnapMtx, portMAX_DELAY);
  have = webHaveSnap;
  if (have) memcpy(&webView, &webShared, sizeof(GuiSnapshot));
  logSeq = webLogShared.seq;
  xSemaphoreGive(webSnapMtx);
  if (!have) { webSrv->send(503, "text/plain", "Starting"); return; }

  const GuiSnapshot& s = webView;
  webBeginJson();
  WebJson j;
  j.raw("{\"now\":"); j.u(millis());
  j.ku("seq", s.seq);
  j.kb("mon", s.monitoring); j.kb("sw", s.statusWarn); j.kb("se", s.statusError); j.kb("sf", s.statusFlash);
  j.ku("stale", s.staleMs);  j.ks("st", s.status);
  // Settings
  j.ku("radio", s.radioMode); j.kb("filt", s.filterOn); j.ku("veh", s.vehType);
  j.ku("ax", s.trailerAxles); j.kb("spr", s.spares);   j.ku("wiz", s.wizardReq);
  j.kb("tr", s.trailerOn);
  j.key("lim");    j.put('['); for (int i = 0; i < 7; i++) { if (i) j.put(','); j.f(s.lim[i], 2); }    j.put(']');
  j.key("limDef"); j.put('['); for (int i = 0; i < 7; i++) { if (i) j.put(','); j.f(s.limDef[i], 2); } j.put(']');
  j.ku("up", s.uptimeS);
  // RF unit
  j.kb("link", s.link); j.kb("rfc", s.rfConn); j.ku("rfUp", s.rfUpS); j.ku("rfR", s.rfRadio);
  j.kb("rfB", s.rfBleOk); j.kb("rf4", s.rf433Ok); j.kb("rfFo", s.rfFilterOff);
  j.ku("rfS", s.rfSensors); j.ku("rfA", s.rfAgeS);
  // Repeater
  j.ku("rm", s.rptMode); j.ku("rs", s.rptState); j.kb("rp", s.rptPaired);
  j.ks("rn", s.rptName); j.ks("rmac", s.rptMac); j.ku("rA", s.rptAgeS); j.ku("rUp", s.rptUpS);
  j.ku("rR", s.rptRadio); j.kb("rB", s.rptBleOk); j.kb("r4", s.rpt433Ok); j.kb("rFo", s.rptFilterOff);
  j.ku("rSn", s.rptSensors); j.ki("rRssi", s.rptRssi); j.ku("rMv", s.rptMv); j.ku("rS", s.rptScanSeq);
  j.key("rl"); j.put('[');
  for (uint8_t i = 0; i < s.rptCount && i < WS_GUI_MAX_RPT; i++) {
    const GuiRpt& r = s.rptList[i];
    if (i) j.put(',');
    j.raw("{\"slot\":"); j.u(r.slot);
    j.ks("mac", r.mac); j.ks("name", r.name); j.ki("rssi", r.rssi); j.kb("p", r.paired);
    j.put('}');
  }
  j.put(']');
  // Last scan
  j.ku("fSeq", s.foundSeq); j.ku("fTot", s.foundTotal);
  j.key("f"); j.put('[');
  for (uint8_t i = 0; i < s.foundCount && i < WS_GUI_MAX_FOUND; i++) {
    const GuiFound& f = s.found[i];
    if (i) j.put(',');
    j.raw("{\"k\":"); j.str(f.key);
    j.ks("n", f.name); j.ks("fam", f.family); j.ks("via", f.via); j.ks("r", f.radio);
    j.ki("rssi", f.rssi); j.kb("tp", f.tpms); j.ki("s", f.sensor);
    j.put('}');
  }
  j.put(']');
  j.ku("nSeq", s.noteSeq); j.ks("note", s.note);
  j.ku("logSeq", logSeq);
  j.key("web"); j.raw("{\"cl\":"); j.u(webClients); j.put('}');
  // Tyres
  j.key("t"); j.put('[');
  for (uint8_t i = 0; i < s.count && i < WS_GUI_MAX_TYRES; i++) {
    if (i) j.put(',');
    webJsonTyre(j, s.t[i]);
  }
  j.raw("]}");
  webEndJson(j);
  loadNoteWebReq(millis() - t0);
}

static void webHandleLog() {
  xSemaphoreTake(webSnapMtx, portMAX_DELAY);
  memcpy(&webLogView, &webLogShared, sizeof(GuiLog));
  xSemaphoreGive(webSnapMtx);
  const GuiLog& l = webLogView;
  webBeginJson();
  WebJson j;
  j.raw("{\"seq\":"); j.u(l.seq);
  j.ku("now", millis());
  j.key("e"); j.put('[');
  for (uint8_t i = 0; i < l.count && i < WS_LOG_LEN; i++) {   // oldest first
    const GuiLogEntry& e = guiLogAt(l, i);
    if (i) j.put(',');
    j.raw("{\"r\":"); j.u(e.raisedMs);
    j.ku("a", e.ackedMs); j.ku("c", e.clearedMs);
    j.kb("ak", e.acked);  j.kb("cl", e.cleared); j.ku("b", e.bit);
    j.ks("k", e.key); j.ks("who", e.who); j.ks("what", e.what); j.ks("d", e.detail);
    j.put('}');
  }
  j.raw("]}");
  webEndJson(j);
}

static void webHandleLoad() {
  String s;
  s.reserve(600);
  loadJson(s);
  webSrv->sendHeader("Cache-Control", "no-store");
  webSrv->send(200, "application/json", s);
}

// ------------------------------------------------------------------
// Commands from the page
// ------------------------------------------------------------------
static bool webCleanCmd(String& c) {
  c.trim();
  if (c.length() == 0 || c.length() > WEB_CMD_MAX) return false;
  for (size_t i = 0; i < c.length(); i++) if ((uint8_t)c[i] < 32) c[i] = ' ';   // one line only
  return true;
}

// A tap: queued for loop(), no answer (the next snapshot shows the result)
static void webHandleQueue() {
  String c = webSrv->arg("c");
  if (!webCleanCmd(c) || c.length() >= WS_GUI_CMD_LEN) { webSrv->send(400, "text/plain", "Bad command"); return; }
  portENTER_CRITICAL(&webQMux);
  if (webQCount >= WEB_CMDQ) { webQHead = (uint8_t)((webQHead + 1) % WEB_CMDQ); webQCount--; }
  strlcpy(webQ[(webQHead + webQCount) % WEB_CMDQ], c.c_str(), WS_GUI_CMD_LEN);
  webQCount++;
  portEXIT_CRITICAL(&webQMux);
  webSrv->sendHeader("Cache-Control", "no-store");
  webSrv->send(200, "text/plain", "ok");
}

// Console: hands a command to loop() and waits for its output
static String webExec(const String& line) {
  xSemaphoreTake(webDone, 0);                       // drop a late reply to an earlier, timed-out command
  xSemaphoreTake(webMtx, portMAX_DELAY);
  if (webCmdPending) { xSemaphoreGive(webMtx); return "Busy with the previous command - try again.\n"; }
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
  return "Timed out waiting for the display unit. The command may still run.\n";
}

static void webHandleCmd() {
  String c = webSrv->arg("c");
  if (!webCleanCmd(c)) { webSrv->send(400, "text/plain", "Bad command"); return; }
  String r = webExec(c);
  webSrv->sendHeader("Cache-Control", "no-store");
  webSrv->send(200, "text/plain", r);
}

static void webHandleRoot() {
  uint32_t t0 = millis();
  webSrv->sendHeader("Cache-Control", "no-store");
  webSrv->send_P(200, "text/html", WEB_PAGE);
  loadNoteWebReq(millis() - t0);
}

// ------------------------------------------------------------------
// Web task (core 0)
// ------------------------------------------------------------------
static void webTask(void*) {
  uint32_t lastClients = 0;
  for (;;) {
    if (webWantOn && !webUp)      { webSrv->begin(); webUp = true; }
    else if (!webWantOn && webUp) { webSrv->stop();  webUp = false; }
    if (webUp) webSrv->handleClient();
    if (millis() - lastClients >= 1000) {
      lastClients = millis();
      webClients = webApUp ? (uint8_t)WiFi.softAPgetStationNum() : 0;
    }
    vTaskDelay(pdMS_TO_TICKS(webUp ? 2 : 50));
  }
}

inline void webCreateTask() {
  if (webTaskH) return;
  webSrv = new WebServer(80);
  webSrv->on("/", HTTP_GET, webHandleRoot);
  webSrv->on("/api/s", HTTP_GET, webHandleStatus);
  webSrv->on("/api/log", HTTP_GET, webHandleLog);
  webSrv->on("/api/load", HTTP_GET, webHandleLoad);
  webSrv->on("/api/q", HTTP_POST, webHandleQueue);
  webSrv->on("/api/cmd", HTTP_POST, webHandleCmd);
  webSrv->onNotFound([]() { webSrv->send(404, "text/plain", "Not found"); });
  // Core 0 runs the Wi-Fi (and on a plain ESP32 the BLE) stack at higher priority; this task gets
  // the time left over, which is plenty for one snapshot a second per phone.
  xTaskCreatePinnedToCore(webTask, "web", 8192, nullptr, 1, &webTaskH, 0);
  loadWatchTask(LOAD_TASK_WEB, webTaskH);
}

// ------------------------------------------------------------------
// Called from setup() / loop() / command handlers (core 1)
// ------------------------------------------------------------------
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
  webClients = 0;
  loadNoteClients(0);
}

inline bool webRunning() { return webApUp; }
inline uint8_t webClientCount() { return webApUp ? webClients : 0; }
inline const char* webPassword() { return webPass.c_str(); }   // loop() only (webPass changes there)

inline void webPrintStatus(Print& out) {
  out.printf("Web page      : %s (saved setting: %s)\n", webApUp ? "ON" : "OFF", webEnabled ? "on" : "off");
  out.printf("Wi-Fi network : %s  (WPA2, password \"%s\", channel %d)\n", webSsid.c_str(), webPass.c_str(), WS_NOW_CHANNEL);
  if (webApUp)
    out.printf("Address       : http://%s/   %u phone(s) connected (max %u)\n", WiFi.softAPIP().toString().c_str(),
               (unsigned)WiFi.softAPgetStationNum(), (unsigned)WEB_MAX_CLIENTS);
}

// From setup(), after ESP-NOW and the radios. defaultOn: used when "web on|off" was never saved.
inline void webBegin(bool defaultOn) {
  webMtx     = xSemaphoreCreateMutex();
  webDone    = xSemaphoreCreateBinary();
  webSnapMtx = xSemaphoreCreateMutex();
  memset(&webShared, 0, sizeof(webShared));
  memset(&webLogShared, 0, sizeof(webLogShared));
  webLoadSettings(defaultOn);
  loadBegin();
  loadWatchTask(LOAD_TASK_LOOP, xTaskGetCurrentTaskHandle());   // setup() runs in the loop task
#if WS_ENABLE_433
  loadWatchTask(LOAD_TASK_RF433, rfTaskH);
#endif
  if (webEnabled) {
    if (webStart()) webPrintStatus(Serial);
    else Serial.println("Web page: the Wi-Fi access point did not start");
  } else {
    Serial.println("Web page OFF (type 'web on' to start it)");
  }
}

// loop(): the touchscreen's snapshot, copied for the web task (only while the page is on)
inline void webSubmit(const GuiSnapshot& s) {
  if (!webApUp) return;
  if (xSemaphoreTake(webSnapMtx, pdMS_TO_TICKS(20)) != pdTRUE) return;
  memcpy(&webShared, &s, sizeof(GuiSnapshot));
  webHaveSnap = true;
  xSemaphoreGive(webSnapMtx);
}

// loop(): the alarm log, copied when it changed
inline void webSubmitLog(const GuiLog& l) {
  if (!webApUp || l.seq == webLogShared.seq) return;   // webLogShared is only written here: safe to read unlocked
  if (xSemaphoreTake(webSnapMtx, pdMS_TO_TICKS(20)) != pdTRUE) return;
  memcpy(&webLogShared, &l, sizeof(GuiLog));
  xSemaphoreGive(webSnapMtx);
}

// loop(): the next tap from the page, if any (oldest first)
inline bool webTakeCommand(char* out, size_t n) {
  bool got = false;
  portENTER_CRITICAL(&webQMux);
  if (webQCount) {
    strlcpy(out, webQ[webQHead], n);
    webQHead = (uint8_t)((webQHead + 1) % WEB_CMDQ);
    webQCount--;
    got = true;
  }
  portEXIT_CRITICAL(&webQMux);
  return got;
}

inline void webNoteRxQueue(uint32_t depth, uint32_t dropped) { loadNoteRxQueue(depth, dropped); }

// loop(): runs a waiting console command, keeps the load monitor going
inline void webService(WebRunFn run) {
  loadService();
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
    String r = run(String(line));            // may be "web off": the reply is still handed back so the task is not left waiting
    xSemaphoreTake(webMtx, portMAX_DELAY);
    webReply = r;
    webReplySeq = seq;
    xSemaphoreGive(webMtx);
    xSemaphoreGive(webDone);
  }
  loadNoteClients(webClients);
}

// "web [on|off|pass <password>]"
inline void webCommand(String rest, Print& out) {
  rest.trim();
  String sub = rest;
  int sp = rest.indexOf(' ');
  if (sp >= 0) { sub = rest.substring(0, sp); rest = rest.substring(sp + 1); rest.trim(); } else rest = "";
  sub.toLowerCase();
  if (sub.length() == 0) { webPrintStatus(out); return; }
  if (sub == "on") {
    webEnabled = true;
    webSaveSettings();
    if (webStart()) { out.println("Web page ON."); webPrintStatus(out); }
    else out.println("The Wi-Fi access point did not start.");
  } else if (sub == "off") {
    webEnabled = false;
    webSaveSettings();
    webStop();
    out.println("Web page OFF (saved). 'web on' starts it again.");
  } else if (sub == "pass") {
    if (!webPassValid(rest)) { out.println("The password must be 8-60 printable characters, no spaces."); return; }
    webPass = rest;
    webSaveSettings();
    if (webRunning()) { webStop(); webStart(); out.println("Password changed; phones must reconnect with the new one."); }
    else out.println("Password saved.");
  } else {
    out.println("Usage: web [on|off|pass <password>]");
  }
}

// From handleCommand(): the commands this file adds. True if it was one of them.
inline bool webHandleCommand(const String& cmd, String rest, Print& out) {
  if (cmd == "web") { webCommand(rest, out); return true; }
  if (cmd == "load") {
    rest.trim();
    rest.toLowerCase();
    if (rest == "reset")     { loadReset(); out.println("Load peaks cleared."); }
    else if (rest == "save") { loadSave();  out.println("Load peaks saved."); }
    else                     loadPrint(out);
    return true;
  }
  return false;
}
