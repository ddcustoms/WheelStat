#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <esp_timer.h>
#include <esp_heap_caps.h>

// Load monitor: how much capacity is left.
//
// An esp_timer callback samples once a second (so it keeps going while loop() is blocked in
// a BLE scan): CPU load per core, free heap, largest free heap block and the free stack of
// the watched tasks. The sketch also reports queue depths and web timings. "Worst seen"
// values are kept since the last "load reset" and saved in flash every 10 minutes (only if
// something got worse), so they survive power-off and can be reviewed after a trip.
//
// CPU load = 100 % minus the time the FreeRTOS idle task got on that core in the last second.
// Needs core 3.x (run-time stats per core); on core 2.x CPU load shows as n/a.

#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  #define WS_LOAD_CPU 1
#else
  #define WS_LOAD_CPU 0
#endif

#ifndef portNUM_PROCESSORS
  #define portNUM_PROCESSORS 1
#endif

enum LoadTask : uint8_t { LOAD_TASK_LOOP = 0, LOAD_TASK_WEB, LOAD_TASK_RF433, LOAD_TASK_COUNT };
static const char* const LOAD_TASK_NAMES[LOAD_TASK_COUNT] = { "loop", "web", "rf433" };

static const uint32_t LOAD_SAVE_MS = 600000;   // save worse peaks at most every 10 min (flash wear)
static const uint32_t LOAD_NONE    = 0xFFFFFFFF;

// Worst values seen. Saved in flash as raw bytes: bump version when the layout changes.
struct LoadPeaks {
  uint32_t version          = 2;
  float    cpuPeak[2]       = {0, 0};   // highest 1 s CPU load per core, %
  float    cpuPeakWeb[2]    = {0, 0};   // ...while a phone was connected to the web server
  uint32_t minFreeHeap      = LOAD_NONE;
  uint32_t minLargestBlock  = LOAD_NONE;
  uint32_t minStack[LOAD_TASK_COUNT] = {LOAD_NONE, LOAD_NONE, LOAD_NONE};
  uint32_t maxRxQueue       = 0;        // deepest receive queue (local 433 + repeater packets)
  uint32_t rxDropped        = 0;        // packets dropped because the queue was full
  uint32_t maxWebReqMs      = 0;        // slowest web page / status request
  uint32_t maxCmdWaitMs     = 0;        // longest a web command waited for loop()
  uint32_t maxClients       = 0;
  uint32_t loggedS          = 0;        // seconds of operation these peaks cover
  uint32_t webS             = 0;        // ...of which with a phone connected
};

// Latest one-second sample
struct LoadNow {
  float    cpu[2]        = {NAN, NAN};
  uint32_t freeHeap      = 0;
  uint32_t largestBlock  = 0;
  uint32_t minEverHeap   = 0;           // ESP-IDF's own low-water mark since boot
  uint32_t stack[LOAD_TASK_COUNT] = {LOAD_NONE, LOAD_NONE, LOAD_NONE};
  uint32_t clients       = 0;
};

static portMUX_TYPE      loadMux = portMUX_INITIALIZER_UNLOCKED;
static LoadPeaks         loadPk;            // since "load reset" (includes earlier sessions)
static LoadNow           loadCur;
static TaskHandle_t      loadTasks[LOAD_TASK_COUNT] = {nullptr, nullptr, nullptr};
static esp_timer_handle_t loadTimer = nullptr;
static volatile bool     loadDirty = false;
static uint32_t          loadBootS = 0;     // loggedS at boot, to show this session's share
#if WS_LOAD_CPU
static uint32_t          loadLastIdle[2] = {0, 0};
static int64_t           loadLastUs = 0;
#endif

inline void loadWatchTask(LoadTask t, TaskHandle_t h) { if (t < LOAD_TASK_COUNT) loadTasks[t] = h; }

// Helpers to record a value against a peak (call with loadMux held)
inline void loadMaxU(uint32_t& peak, uint32_t v) { if (v > peak) { peak = v; loadDirty = true; } }
inline void loadMinU(uint32_t& peak, uint32_t v) { if (v < peak) { peak = v; loadDirty = true; } }

// Reported by the sketch
inline void loadNoteRxQueue(uint32_t depth, uint32_t droppedTotal) {
  portENTER_CRITICAL(&loadMux);
  loadMaxU(loadPk.maxRxQueue, depth);
  loadMaxU(loadPk.rxDropped, droppedTotal);
  portEXIT_CRITICAL(&loadMux);
}
inline void loadNoteWebReq(uint32_t ms)  { portENTER_CRITICAL(&loadMux); loadMaxU(loadPk.maxWebReqMs, ms);  portEXIT_CRITICAL(&loadMux); }
inline void loadNoteCmdWait(uint32_t ms) { portENTER_CRITICAL(&loadMux); loadMaxU(loadPk.maxCmdWaitMs, ms); portEXIT_CRITICAL(&loadMux); }
inline void loadNoteClients(uint32_t n) {
  portENTER_CRITICAL(&loadMux);
  loadCur.clients = n;
  loadMaxU(loadPk.maxClients, n);
  portEXIT_CRITICAL(&loadMux);
}

// Once a second, in the esp_timer task: keep it short
static void loadSample(void*) {
  float cpu[2] = {NAN, NAN};
#if WS_LOAD_CPU
  int64_t nowUs = esp_timer_get_time();
  uint32_t dt = (uint32_t)(nowUs - loadLastUs);
  for (int c = 0; c < portNUM_PROCESSORS && c < 2; c++) {
    uint32_t idle = (uint32_t)ulTaskGetIdleRunTimeCounterForCore(c);
    uint32_t dIdle = idle - loadLastIdle[c];
    loadLastIdle[c] = idle;
    if (loadLastUs != 0 && dt > 0) cpu[c] = constrain(100.0f - 100.0f * (float)dIdle / (float)dt, 0.0f, 100.0f);
  }
  loadLastUs = nowUs;
#endif
  uint32_t freeH   = heap_caps_get_free_size(MALLOC_CAP_8BIT);
  uint32_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  uint32_t minEver = heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT);
  uint32_t stack[LOAD_TASK_COUNT];
  for (int t = 0; t < LOAD_TASK_COUNT; t++)
    stack[t] = loadTasks[t] ? (uint32_t)uxTaskGetStackHighWaterMark(loadTasks[t]) : LOAD_NONE;  // bytes on ESP-IDF

  portENTER_CRITICAL(&loadMux);
  bool web = loadCur.clients > 0;
  for (int c = 0; c < 2; c++) {
    loadCur.cpu[c] = cpu[c];
    if (isnan(cpu[c])) continue;
    if (cpu[c] > loadPk.cpuPeak[c]) { loadPk.cpuPeak[c] = cpu[c]; loadDirty = true; }
    if (web && cpu[c] > loadPk.cpuPeakWeb[c]) { loadPk.cpuPeakWeb[c] = cpu[c]; loadDirty = true; }
  }
  loadCur.freeHeap = freeH;
  loadCur.largestBlock = largest;
  loadCur.minEverHeap = minEver;
  loadMinU(loadPk.minFreeHeap, minEver);
  loadMinU(loadPk.minLargestBlock, largest);
  for (int t = 0; t < LOAD_TASK_COUNT; t++) {
    loadCur.stack[t] = stack[t];
    if (stack[t] != LOAD_NONE) loadMinU(loadPk.minStack[t], stack[t]);
  }
  loadPk.loggedS++;                 // counted, but not a reason to save on its own
  if (web) loadPk.webS++;
  portEXIT_CRITICAL(&loadMux);
}

inline void loadSave() {
  LoadPeaks p;
  portENTER_CRITICAL(&loadMux);
  p = loadPk;
  loadDirty = false;
  portEXIT_CRITICAL(&loadMux);
  Preferences pr;
  pr.begin("wheelstat", false);
  pr.putBytes("loadpk", &p, sizeof(p));
  pr.end();
}

inline void loadReset() {
  portENTER_CRITICAL(&loadMux);
  loadPk = LoadPeaks();
  portEXIT_CRITICAL(&loadMux);
  loadBootS = 0;
  loadSave();
}

// From setup(): restore saved peaks and start sampling
inline void loadBegin() {
  Preferences pr;
  pr.begin("wheelstat", true);
  LoadPeaks p;
  if (pr.getBytesLength("loadpk") == sizeof(LoadPeaks)) {
    pr.getBytes("loadpk", &p, sizeof(p));
    if (p.version != LoadPeaks().version) p = LoadPeaks();
  }
  pr.end();
  loadPk = p;
  loadBootS = p.loggedS;
  esp_timer_create_args_t a = {};
  a.callback = loadSample;
  a.name = "load";
  if (esp_timer_create(&a, &loadTimer) == ESP_OK) esp_timer_start_periodic(loadTimer, 1000000);
}

// From loop(): save worse peaks now and then
inline void loadService() {
  static uint32_t lastSave = 0;
  uint32_t since = millis() - lastSave;
  // worse peaks: every 10 min; otherwise hourly, so the "minutes covered" count keeps up
  if ((loadDirty && since >= LOAD_SAVE_MS) || since >= 6 * LOAD_SAVE_MS) {
    lastSave = millis();
    loadSave();
  }
}

inline void loadSnapshot(LoadNow& n, LoadPeaks& p) {
  portENTER_CRITICAL(&loadMux);
  n = loadCur;
  p = loadPk;
  portEXIT_CRITICAL(&loadMux);
}

inline String loadFmtCpu(float v) { return isnan(v) ? String("n/a") : String(v, 0) + "%"; }
inline String loadFmtU(uint32_t v) { return v == LOAD_NONE ? String("-") : String((unsigned long)v); }

inline void loadPrint(Print& out) {
  LoadNow n; LoadPeaks p;
  loadSnapshot(n, p);
  uint32_t total = ESP.getHeapSize();
  out.println("Load        now        worst since 'load reset'");
  for (int c = 0; c < portNUM_PROCESSORS && c < 2; c++)
    out.printf("CPU core %d  %-10s %s (%s with a phone connected)\n", c, loadFmtCpu(n.cpu[c]).c_str(),
               loadFmtCpu(p.cpuPeak[c]).c_str(), loadFmtCpu(p.cpuPeakWeb[c]).c_str());
  out.printf("Free heap   %-10lu %s bytes lowest (of %lu)\n", (unsigned long)n.freeHeap,
             loadFmtU(p.minFreeHeap).c_str(), (unsigned long)total);
  out.printf("Largest blk %-10lu %s bytes lowest (biggest single allocation possible)\n",
             (unsigned long)n.largestBlock, loadFmtU(p.minLargestBlock).c_str());
  for (int t = 0; t < LOAD_TASK_COUNT; t++)
    out.printf("Stack %-5s %-10s %s bytes free at the deepest point\n", LOAD_TASK_NAMES[t],
               loadFmtU(n.stack[t]).c_str(), loadFmtU(p.minStack[t]).c_str());
  out.printf("Rx queue    peak %lu, %lu dropped\n", (unsigned long)p.maxRxQueue, (unsigned long)p.rxDropped);
  out.printf("Web         %lu client(s) now, max %lu; slowest request %lu ms; command wait max %lu ms\n",
             (unsigned long)n.clients, (unsigned long)p.maxClients, (unsigned long)p.maxWebReqMs,
             (unsigned long)p.maxCmdWaitMs);
  out.printf("Covers      %lu min of operation (%lu min this session), %lu min with a phone connected\n",
             (unsigned long)(p.loggedS / 60), (unsigned long)((p.loggedS - loadBootS) / 60),
             (unsigned long)(p.webS / 60));
#if !WS_LOAD_CPU
  out.println("(CPU load needs arduino-esp32 core 3.x)");
#endif
}

inline void loadJsonNum(String& j, const char* k, float v) {
  j += '"'; j += k; j += "\":";
  if (isnan(v)) j += "null"; else j += String(v, 1);
}
inline void loadJsonU(String& j, const char* k, uint32_t v) {
  j += '"'; j += k; j += "\":";
  if (v == LOAD_NONE) j += "null"; else j += String((unsigned long)v);
}

// {"cpu":[a,b],"cpuPk":[..],"cpuPkWeb":[..],"heap":..,"heapMin":..,...}
inline void loadJson(String& j) {
  LoadNow n; LoadPeaks p;
  loadSnapshot(n, p);
  j += "{\"cpu\":[";
  for (int c = 0; c < 2; c++) { if (c) j += ','; j += isnan(n.cpu[c]) ? String("null") : String(n.cpu[c], 0); }
  j += "],\"cpuPk\":[";
  for (int c = 0; c < 2; c++) { if (c) j += ','; j += String(p.cpuPeak[c], 0); }
  j += "],\"cpuPkWeb\":[";
  for (int c = 0; c < 2; c++) { if (c) j += ','; j += String(p.cpuPeakWeb[c], 0); }
  j += "],";
  loadJsonU(j, "heap", n.freeHeap);           j += ',';
  loadJsonU(j, "heapMin", p.minFreeHeap);     j += ',';
  loadJsonU(j, "heapTotal", ESP.getHeapSize()); j += ',';
  loadJsonU(j, "blk", n.largestBlock);        j += ',';
  loadJsonU(j, "blkMin", p.minLargestBlock);  j += ',';
  j += "\"stack\":{";
  for (int t = 0; t < LOAD_TASK_COUNT; t++) {
    if (t) j += ',';
    j += '"'; j += LOAD_TASK_NAMES[t]; j += "\":[";
    j += n.stack[t] == LOAD_NONE ? String("null") : String((unsigned long)n.stack[t]);
    j += ',';
    j += p.minStack[t] == LOAD_NONE ? String("null") : String((unsigned long)p.minStack[t]);
    j += ']';
  }
  j += "},";
  loadJsonU(j, "rxqMax", p.maxRxQueue);       j += ',';
  loadJsonU(j, "rxDrop", p.rxDropped);        j += ',';
  loadJsonU(j, "webMs", p.maxWebReqMs);       j += ',';
  loadJsonU(j, "cmdWaitMs", p.maxCmdWaitMs);  j += ',';
  loadJsonU(j, "clients", n.clients);         j += ',';
  loadJsonU(j, "clientsMax", p.maxClients);   j += ',';
  loadJsonU(j, "minutes", p.loggedS / 60);    j += ',';
  loadJsonU(j, "webMinutes", p.webS / 60);
  j += '}';
}
