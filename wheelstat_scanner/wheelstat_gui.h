#pragma once
// WheelStat touchscreen UI: Waveshare ESP32-S3-Touch-LCD-5B (1024x600, landscape),
// LVGL 8.4 + ESP32_Display_Panel 2.x (board config in esp_panel_board_supported_conf.h).
//
// Threads: loop() publishes a GuiSnapshot (plain data, no Strings) with guiSubmit() and the alarm
// log with guiSubmitLog(); an lv_timer running in the LVGL task copies them and updates the
// screen. Touch actions go back to loop() as command text through a small queue (guiTakeCommand
// -> handleCommand), so the UI never touches the sensor table or settings itself and behaves
// exactly like the serial commands.
//
// Main screen: wheels seen from above with the vehicles driving to the left. Columns run left to
// right: car axle 1 (front) .. car spare, then trailer axle 1 .. trailer spare, then tyres not
// yet placed. The top row is the right-hand side, so car front right is top left. Columns shrink
// to fit; when more than GUI_MAX_COLS are needed the vehicles are split over pages (< >).
//
// Menu (header button): tabs Display / RF unit / Repeater / Sensors / Limits / Log. On/off
// settings are switches; choices (radios, repeater mode) are segmented buttons. Scan results and
// the Sensors list open a picture of the vehicle: tap a wheel to put the sensor there.
// First boot (no vehicle set up yet) opens a setup wizard; "wizard" on serial opens it again.
#include "wheelstat_gui_cfg.h"
#include <Arduino.h>

#define WS_GUI_MAX_TYRES  12
#define WS_GUI_TEXT_LEN   48
#define WS_GUI_KEY_LEN    24
#define WS_GUI_MAX_FOUND  30
#define WS_GUI_MAX_RPT    6
#define WS_GUI_CMD_LEN    72
#define WS_GUI_CMDQ       12
#define WS_LOG_LEN        40
#define WS_GUI_POS_CENTER 10   // first centre position (bikes), same as POS_CENTER in the sketch (checked there)
#define WS_WEB_SSID       "WheelStat"   // the web page's Wi-Fi network (wheelstat_web.h)
#define WS_WEB_PASS_MAX   60            // "web pass <password>" must fit WS_GUI_CMD_LEN (WPA2 allows 63)

// Vehicle set-ups. Saved in flash as a number: append only.
enum GuiVehType : uint8_t { VT_NONE = 0, VT_BIKE = 1, VT_CAR = 2, VT_CAR_TRAILER = 3 };

// One tyre as the UI sees it. Alarm bit numbers follow the sketch's AlarmBit (checked there).
struct GuiTyre {
  uint8_t  idx;                 // index in the sketch's sensor list (for "ack <idx> ...")
  uint8_t  vehicle;             // 0 none, 1 car (or bike), 2 trailer
  uint8_t  pos;                 // 0 none, 1 spare, 2 + (axle - 1) * 2 + (right ? 1 : 0), 10.. centre
  uint8_t  alarms;              // active alarms (AlarmBit mask)
  uint8_t  acked;               // acknowledged alarms
  bool     seen;                // heard at least once
  bool     decoded;             // has a decoded reading
  bool     parked;              // a trailer tyre while the trailer is off: not shown or checked
  char     key[WS_GUI_KEY_LEN]; // sensor key (MAC or 433 key)
  char     label[25];           // user's name, e.g. "Axle 1 Right"
  char     title[40];           // "Car Axle 1 Right"
  char     via[12];             // "LOCAL BLE", "RPT 433", "NONE"
  char     family[20];
  uint32_t lastSeenMs;          // millis() when the sensor itself was last heard
  float    psi;
  int16_t  tempC;
  float    battV;               // NAN if not reported
  float    battPct;             // NAN if not reported
  int16_t  rssi;
  uint32_t alarmAt[8];          // millis() when each alarm was raised
  char     alarmText[8][WS_GUI_TEXT_LEN];
};

// A device from the last scan (one row per key; heard directly and/or through the repeater)
struct GuiFound {
  char    key[WS_GUI_KEY_LEN];
  char    name[17];             // advertised BLE name ("" if none)
  char    family[20];
  char    via[12];              // "LOCAL", "RPT" or "LOCAL+RPT"
  char    radio[4];             // "BLE" or "433"
  int8_t  rssi;
  bool    tpms;                 // recognised as a TPMS sensor
  int8_t  sensor;               // index in t[] when already monitored, else -1
};

// A repeater heard on the air (for pairing)
struct GuiRpt {
  uint8_t  slot;                // index for "repeater add <idx>"
  char     mac[18];
  char     name[13];
  int8_t   rssi;
  uint16_t ageS;
  bool     paired;
};

struct GuiSnapshot {
  uint32_t seq;
  uint8_t  count;
  bool     monitoring;
  bool     statusWarn;          // show the status text in amber
  bool     statusError;         // RF unit or repeater fault: the status box flashes...
  bool     statusFlash;         // ...until it is tapped ("ack status")
  uint32_t staleMs;             // a reading older than this is stale
  char     status[48];          // header status, e.g. "Repeater OK"
  GuiTyre  t[WS_GUI_MAX_TYRES];

  // Settings
  uint8_t  radioMode;           // 1 BLE, 2 433, 3 both
  bool     filterOn;            // TPMS filter (scan lists only recognised sensors)
  uint8_t  vehType;             // GuiVehType; VT_NONE = not set up yet (wizard)
  uint8_t  trailerAxles;
  bool     spares;
  bool     trailerOn;           // car + trailer: the trailer is switched on (the slider in the header)
  bool     dimOn;               // touchscreen dimmed (Dim in the header, "dim on|off")
  uint8_t  dimPct;              // its brightness when dimmed, % ("dim <10-90>")
  uint8_t  wizardReq;          // changes when "wizard" is typed: show the setup wizard
  float    lim[7];              // alarm limits, NAN = off (order: GUI_LIMIT_WORD)
  float    limDef[7];           // their defaults
  uint32_t uptimeS;

  // Web page (Wi-Fi access point on this unit, network WS_WEB_SSID)
  bool     webAvail;           // built in (WS_ENABLE_WEB)
  bool     webOn;               // access point up
  uint8_t  webClients;          // phones connected
  char     webPass[64];         // shown on the touchscreen only, never sent to the page

  // RF unit (builds that receive through it)
  bool     link;
  bool     rfConn;
  uint32_t rfUpS;
  uint8_t  rfRadio;             // what the RF unit reports (0 = no heartbeat yet)
  bool     rfBleOk, rf433Ok, rfFilterOff;
  uint8_t  rfSensors;
  uint16_t rfAgeS;              // newest TPMS packet, 0xFFFF = none

  // Repeater
  uint8_t  rptMode;             // 0 off, 1 auto, 2 on
  uint8_t  rptState;            // 0 disabled, 1 not paired, 2 searching, 3 active
  bool     rptPaired;
  char     rptName[13];
  char     rptMac[18];
  uint32_t rptAgeS;             // since last heard, 0xFFFFFFFF = never
  uint32_t rptUpS;
  uint8_t  rptRadio;            // what the repeater reports (0 = no heartbeat yet)
  bool     rptBleOk, rpt433Ok, rptFilterOff;
  uint8_t  rptSensors;
  int8_t   rptRssi;
  uint16_t rptMv;
  uint8_t  rptCount;
  GuiRpt   rptList[WS_GUI_MAX_RPT];
  uint32_t rptScanSeq;          // changes when "repeater scan" finishes

  // Last scan
  uint32_t foundSeq;            // changes when a scan finishes
  uint8_t  foundCount;
  uint8_t  foundTotal;          // before the cap
  GuiFound found[WS_GUI_MAX_FOUND];

  // Message for the user from the last command (shown for a few seconds)
  uint32_t noteSeq;
  char     note[100];
};

// Alarm log since start-up: when each alarm was raised, acknowledged and cleared
struct GuiLogEntry {
  uint32_t raisedMs, ackedMs, clearedMs;
  bool     acked, cleared;
  uint8_t  bit;                 // AlarmBit; 0 = unit fault (RF unit / repeater)
  char     key[WS_GUI_KEY_LEN]; // sensor key, "" for unit faults
  char     who[40];             // "Car Axle 1 Right", "Repeater"
  char     what[24];            // "LOW PRESSURE"
  char     detail[WS_GUI_TEXT_LEN];
};
struct GuiLog {
  uint32_t    seq;
  uint8_t     count, head;      // ring buffer: head = next slot to write
  GuiLogEntry e[WS_LOG_LEN];
};
// i = 0 is the oldest entry
inline const GuiLogEntry& guiLogAt(const GuiLog& l, uint8_t i) {
  return l.e[(l.head + WS_LOG_LEN - l.count + i) % WS_LOG_LEN];
}

// Alarm names by bit number, same order as AlarmBit in the sketch
static const char* const GUI_ALARM_NAME[8] = {
  "HIGH PRESSURE", "LOW PRESSURE", "FAST PRESSURE LOSS", "HIGH TEMPERATURE",
  "LOW BATTERY", "LOW SIGNAL", "SENSOR ALARM FLAG", "SIGNAL LOST" };
// Words "ack <idx> <word>" understands, same order
static const char* const GUI_ALARM_WORD[8] = {
  "high", "low", "loss", "temp", "batt", "signal", "flag", "lost" };

// Alarm limits as "limit <word> <value|off>" names them (order of GuiSnapshot::lim)
static const char* const GUI_LIMIT_WORD[7] = { "high", "low", "loss", "temp", "batt", "signal", "lost" };

// Large plain-data buffers (screen and web snapshots, alarm logs: about 80 KB together) live in
// PSRAM when the board has it. On the S3 the on-chip RAM is needed by Wi-Fi, the LVGL draw buffer
// and the RGB panel's bounce buffers; these are only copied a few times a second, so they add
// almost no PSRAM traffic. Called while globals are set up: PSRAM is already in the heap then
// (CONFIG_SPIRAM_BOOT_INIT). Boards without PSRAM get on-chip RAM, as before. Zeroed like a global.
#include <esp_heap_caps.h>
template <typename T> static T& wsBigBuffer() {
  void* p = heap_caps_calloc_prefer(1, sizeof(T), 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_8BIT);
  if (!p) abort();   // can't happen at start-up with this much free RAM; a reset says so loudly
  return *static_cast<T*>(p);
}

#if WS_ENABLE_GUI

#include <lvgl.h>
#include "lvgl_v8_port.h"
#include <esp_memory_utils.h>
#include <variant>

// ------------------------------------------------------------------
// Look and layout
// ------------------------------------------------------------------
static const uint32_t GUI_COL_BG      = 0xD3D3D3;  // light grey background
static const uint32_t GUI_COL_TILE    = 0xF4F4F4;
static const uint32_t GUI_COL_TILE_AL = 0xFFE0E0;  // alarm highlight
static const uint32_t GUI_COL_HEADER  = 0xBDBDBD;
static const uint32_t GUI_COL_TEXT    = 0x000000;  // normal
static const uint32_t GUI_COL_DIM     = 0x555555;  // secondary text
static const uint32_t GUI_COL_STALE   = 0xC87800;  // amber, dark enough to read on light grey
static const uint32_t GUI_COL_ALARM   = 0xD00000;  // red
static const uint32_t GUI_COL_BUTTON  = 0x505050;
static const uint32_t GUI_COL_ON      = 0x34C759;  // switch "on" green
static const uint32_t GUI_COL_PANEL   = 0xFFFFFF;
static const uint32_t GUI_COL_BODY    = 0x9AA4AE;  // vehicle body in the wheel picture

static const int GUI_W          = 1024;
static const int GUI_H          = 600;
static const int GUI_HEADER_H   = 52;
static const int GUI_BAR_H      = 64;
static const int GUI_MARGIN     = 8;
static const int GUI_GROUP_H    = 30;    // vehicle name above its columns
static const int GUI_COL_GAP    = 8;
static const int GUI_GROUP_GAP  = 24;
static const int GUI_ROW_GAP    = 10;
static const int GUI_MIN_TILE_W = 150;   // narrower than this and the vehicles go on separate pages
static const int GUI_MAX_TILE_W = 300;   // wider than this looks empty
static const int GUI_MAX_COLS   =
  (GUI_W - 2 * GUI_MARGIN - 2 * GUI_GROUP_GAP + GUI_COL_GAP) / (GUI_MIN_TILE_W + GUI_COL_GAP);
static const int GUI_OVL_H      = GUI_H - GUI_BAR_H;   // overlays leave the alarm bar usable
static const uint32_t GUI_TICK_MS     = 250;
static const uint32_t GUI_ACK_WAIT_MS = 5000;  // hide an alarm this long after a tap while loop() catches up
static const uint32_t GUI_HOLD_MS     = 4000;  // a control keeps the user's choice this long while loop() applies it
static const uint32_t GUI_HOLD_RPT_MS = 12000; // repeater settings come back in its 5 s heartbeat
static const uint32_t GUI_SCAN_SEC    = 10;
static const uint32_t GUI_TOAST_MS    = 5000;

// ------------------------------------------------------------------
// Data exchange with loop()
// ------------------------------------------------------------------
static SemaphoreHandle_t guiSnapMux = nullptr;
static GuiSnapshot& guiShared    = wsBigBuffer<GuiSnapshot>();  // written by loop() (guiSubmit), read by the LVGL timer
static GuiSnapshot& guiView      = wsBigBuffer<GuiSnapshot>();  // the LVGL task's own copy
static GuiLog&      guiLogShared = wsBigBuffer<GuiLog>();       // same for the alarm log
static GuiLog&      guiLogView   = wsBigBuffer<GuiLog>();
static portMUX_TYPE guiCmdMux = portMUX_INITIALIZER_UNLOCKED;
static char     guiCmdQ[WS_GUI_CMDQ][WS_GUI_CMD_LEN];
static uint8_t  guiCmdHead = 0, guiCmdCount = 0;
static bool     guiReady = false;

// loop(): hand over the latest data (copied; never blocks for long)
void guiSubmit(const GuiSnapshot& s) {
  if (!guiReady) return;
  if (xSemaphoreTake(guiSnapMux, pdMS_TO_TICKS(20)) == pdTRUE) {
    memcpy(&guiShared, &s, sizeof(GuiSnapshot));
    xSemaphoreGive(guiSnapMux);
  }
}

// loop(): hand over the alarm log when it changed
bool guiSubmitLog(const GuiLog& l) {
  if (!guiReady) return true;
  if (xSemaphoreTake(guiSnapMux, pdMS_TO_TICKS(20)) != pdTRUE) return false;
  memcpy(&guiLogShared, &l, sizeof(GuiLog));
  xSemaphoreGive(guiSnapMux);
  return true;
}

// loop(): the next command from a touch action, if any (oldest first)
bool guiTakeCommand(char* out, size_t n) {
  bool got = false;
  portENTER_CRITICAL(&guiCmdMux);
  if (guiCmdCount) {
    strlcpy(out, guiCmdQ[guiCmdHead], n);
    guiCmdHead = (uint8_t)((guiCmdHead + 1) % WS_GUI_CMDQ);
    guiCmdCount--;
    got = true;
  }
  portEXIT_CRITICAL(&guiCmdMux);
  return got;
}

// Queued, so a set of commands (the wizard) all arrive in order; when full the oldest goes
static void guiSendCommand(const char* c) {
  portENTER_CRITICAL(&guiCmdMux);
  if (guiCmdCount >= WS_GUI_CMDQ) { guiCmdHead = (uint8_t)((guiCmdHead + 1) % WS_GUI_CMDQ); guiCmdCount--; }
  strlcpy(guiCmdQ[(guiCmdHead + guiCmdCount) % WS_GUI_CMDQ], c, WS_GUI_CMD_LEN);
  guiCmdCount++;
  portEXIT_CRITICAL(&guiCmdMux);
}

static void guiSendf(const char* fmt, ...) {
  char c[WS_GUI_CMD_LEN];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(c, sizeof(c), fmt, ap);
  va_end(ap);
  guiSendCommand(c);
}

// ------------------------------------------------------------------
// UI state (LVGL task only)
// ------------------------------------------------------------------
struct UiTile {
  lv_obj_t* box;
  lv_obj_t* name;
  lv_obj_t* psi;
  lv_obj_t* unit;
  lv_obj_t* info;
  lv_obj_t* status;
  int8_t    ti;         // index into guiView.t
  int8_t    state;      // -1 not styled yet, 0 normal, 1 stale, 2 alarm
};

struct UiCol  { uint8_t group; int8_t top, bottom, mid; };   // tyre indices, -1 = empty
struct UiPage { uint8_t first, count; };

static lv_obj_t* uiTitle;
static lv_obj_t* uiMenuBtn;
static lv_obj_t* uiPrev;
static lv_obj_t* uiNext;
static lv_obj_t* uiPageLabel;
static lv_obj_t* uiTrailerBox;      // "Trailer" + switch in the header (car + trailer only)
static lv_obj_t* uiTrailerSw;
static uint32_t  uiTrailerHold = 0; // keeps the user's choice while loop() applies it
static lv_obj_t* uiDimBtn;          // "Dim" in the header
static lv_obj_t* uiDimLayer;        // black veil over everything (system layer) while dimmed
static uint32_t  uiDimHold = 0;
static bool      uiDimOn = false;   // what is shown now
static uint8_t   uiDimPct = 0;
static lv_obj_t* uiStatusBox;
static lv_obj_t* uiStatus;
static lv_obj_t* uiArea;
static lv_obj_t* uiEmpty;
static lv_obj_t* uiBar;
static lv_obj_t* uiBarLabel;
static lv_obj_t* uiToast;

static UiTile   uiTiles[WS_GUI_MAX_TYRES];
static uint8_t  uiTileCount = 0;
static UiCol    uiCols[WS_GUI_MAX_TYRES];
static uint8_t  uiColCount = 0;
static UiPage   uiPages[WS_GUI_MAX_TYRES];
static uint8_t  uiPageCount = 0;
static uint8_t  uiPage = 0;
static uint32_t uiLayoutSig = 0;
static bool     uiNeedRebuild = true;
static uint32_t uiStatusAckUntil = 0;   // status box tapped: stop flashing while loop() confirms
static uint32_t uiNoteSeq = 0;
static uint32_t uiToastUntil = 0;

// Taps not yet confirmed by a snapshot, per tyre key
static char     uiPendKey[WS_GUI_MAX_TYRES][WS_GUI_KEY_LEN];
static uint8_t  uiPendMask[WS_GUI_MAX_TYRES];
static uint32_t uiPendAt[WS_GUI_MAX_TYRES];
// Alarms seen in the previous snapshot, per tyre key (to spot new ones)
static char     uiPrevKey[WS_GUI_MAX_TYRES][WS_GUI_KEY_LEN];
static uint8_t  uiPrevAlarms[WS_GUI_MAX_TYRES];
static uint8_t  uiPrevCount = 0;

// Close-up window
static lv_obj_t* popOverlay = nullptr;
static lv_obj_t* popPanel;
static lv_obj_t* popBanner;
static lv_obj_t* popBannerName;
static lv_obj_t* popBannerText;
static lv_obj_t* popTitle;
static lv_obj_t* popPsi;
static lv_obj_t* popUnit;
static lv_obj_t* popInfo;
static lv_obj_t* popAlarms;
static lv_obj_t* popAckBtn;
static char      popKey[WS_GUI_KEY_LEN] = {0};
static bool      popAlarmed = false;   // it showed an alarm: close it when the tyre is back to normal

// ------------------------------------------------------------------
// Helpers
// ------------------------------------------------------------------
static bool    guiPosCenter(uint8_t p) { return p >= WS_GUI_POS_CENTER; }
static uint8_t guiPosAxle(uint8_t p) {
  if (guiPosCenter(p)) return (uint8_t)(p - WS_GUI_POS_CENTER + 1);
  return p >= 2 ? (uint8_t)((p - 2) / 2 + 1) : 0;
}
static bool    guiPosRight(uint8_t p) { return p >= 2 && !guiPosCenter(p) && ((p - 2) & 1); }
static uint8_t guiPosMake(uint8_t axle, bool right) { return (uint8_t)(2 + (axle - 1) * 2 + (right ? 1 : 0)); }
static uint8_t guiPosMakeCenter(uint8_t axle) { return (uint8_t)(WS_GUI_POS_CENTER + axle - 1); }

// Position as "pos"/"place" take it: "1L", "2R", "1C", "spare"
static void uiPosCode(uint8_t p, char* out, size_t n) {
  if (p == 1)               strlcpy(out, "spare", n);
  else if (guiPosCenter(p)) snprintf(out, n, "%uC", (unsigned)guiPosAxle(p));
  else if (p >= 2)          snprintf(out, n, "%u%c", (unsigned)guiPosAxle(p), guiPosRight(p) ? 'R' : 'L');
  else                      strlcpy(out, "none", n);
}

static bool uiHeld(uint32_t until, uint32_t now) { return (int32_t)(until - now) > 0; }

// Append to a fixed buffer; never runs past the end however long the text gets
static void uiCat(char* buf, size_t cap, size_t& n, const char* fmt, ...) {
  if (n + 1 >= cap) return;
  va_list ap;
  va_start(ap, fmt);
  int r = vsnprintf(buf + n, cap - n, fmt, ap);
  va_end(ap);
  if (r > 0) n = (n + (size_t)r < cap - 1) ? n + (size_t)r : cap - 1;
}

static void uiSetText(lv_obj_t* l, const char* s) {
  if (strcmp(lv_label_get_text(l), s) != 0) lv_label_set_text(l, s);
}

static lv_obj_t* uiLabel(lv_obj_t* parent, const lv_font_t* font, uint32_t color) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  lv_label_set_text(l, "");
  return l;
}

// Plain box without the theme's padding, scrollbars or shadows
static lv_obj_t* uiBox(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

static lv_obj_t* uiButton(lv_obj_t* parent, const char* text, int w, int h, lv_event_cb_t cb,
                          void* user = nullptr) {
  lv_obj_t* b = lv_btn_create(parent);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_bg_color(b, lv_color_hex(GUI_COL_BUTTON), 0);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
  lv_obj_t* l = lv_label_create(b);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
  lv_label_set_text(l, text);
  lv_obj_center(l);
  return b;
}

static void uiButtonText(lv_obj_t* b, const char* text) { uiSetText(lv_obj_get_child(b, 0), text); }

static void uiShow(lv_obj_t* o, bool show) {
  if (show) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
  else      lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

// iPhone-style on/off switch
static lv_obj_t* uiSwitch(lv_obj_t* parent, lv_event_cb_t cb, void* user = nullptr) {
  lv_obj_t* s = lv_switch_create(parent);
  lv_obj_set_size(s, 96, 50);
  lv_obj_set_style_bg_color(s, lv_color_hex(GUI_COL_ON), LV_PART_INDICATOR | LV_STATE_CHECKED);
  lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, user);
  return s;
}

static void uiSwitchSet(lv_obj_t* s, bool on) {
  if (on == lv_obj_has_state(s, LV_STATE_CHECKED)) return;
  if (on) lv_obj_add_state(s, LV_STATE_CHECKED);
  else    lv_obj_clear_state(s, LV_STATE_CHECKED);
}

static bool uiSwitchOn(lv_event_t* e) { return lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED); }

// Segmented choice (one button checked); the map must stay valid (static)
static lv_obj_t* uiSegment(lv_obj_t* parent, const char** map, int w, lv_event_cb_t cb) {
  lv_obj_t* m = lv_btnmatrix_create(parent);
  lv_btnmatrix_set_map(m, map);
  lv_btnmatrix_set_btn_ctrl_all(m, LV_BTNMATRIX_CTRL_CHECKABLE);
  lv_btnmatrix_set_one_checked(m, true);
  lv_obj_set_size(m, w, 66);
  lv_obj_set_style_pad_all(m, 4, 0);
  lv_obj_set_style_text_font(m, &lv_font_montserrat_20, 0);
  lv_obj_set_style_bg_color(m, lv_color_hex(GUI_COL_ON), LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_add_event_cb(m, cb, LV_EVENT_VALUE_CHANGED, nullptr);
  return m;
}

static void uiSegmentSet(lv_obj_t* m, int id) {
  if (id >= 0 && lv_btnmatrix_has_btn_ctrl(m, (uint16_t)id, LV_BTNMATRIX_CTRL_CHECKED)) return;
  lv_btnmatrix_clear_btn_ctrl_all(m, LV_BTNMATRIX_CTRL_CHECKED);
  if (id >= 0) lv_btnmatrix_set_btn_ctrl(m, (uint16_t)id, LV_BTNMATRIX_CTRL_CHECKED);
}

static int uiSegmentGet(lv_event_t* e) {
  return (int)lv_btnmatrix_get_selected_btn(lv_event_get_target(e));
}

// A white settings row: title and explanation on the left, control(s) added on the right
static lv_obj_t* uiRow(lv_obj_t* parent, const char* title, const char* sub, lv_obj_t** subOut = nullptr) {
  lv_obj_t* r = uiBox(parent);
  lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_style_min_height(r, 80, 0);
  lv_obj_set_style_bg_color(r, lv_color_hex(GUI_COL_PANEL), 0);
  lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(r, 10, 0);
  lv_obj_set_style_pad_all(r, 12, 0);
  lv_obj_set_style_pad_column(r, 12, 0);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_t* col = uiBox(r);
  lv_obj_set_height(col, LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(col, 1);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(col, 4, 0);
  lv_obj_t* t = uiLabel(col, &lv_font_montserrat_24, GUI_COL_TEXT);
  lv_label_set_text(t, title);
  lv_obj_t* s = uiLabel(col, &lv_font_montserrat_16, GUI_COL_DIM);
  lv_obj_set_width(s, lv_pct(100));
  lv_label_set_long_mode(s, LV_LABEL_LONG_WRAP);
  lv_label_set_text(s, sub ? sub : "");
  if (!sub) uiShow(s, false);
  if (subOut) { *subOut = s; uiShow(s, true); }
  return r;
}

// Full-size overlay (everything but the alarm bar) with a title and a Close button
static lv_obj_t* uiOverlay(const char* title, lv_obj_t** titleOut, lv_event_cb_t onClose) {
  lv_obj_t* o = uiBox(lv_scr_act());
  lv_obj_set_pos(o, 0, 0);
  lv_obj_set_size(o, GUI_W, GUI_OVL_H);
  lv_obj_set_style_bg_color(o, lv_color_hex(GUI_COL_BG), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t* hdr = uiBox(o);
  lv_obj_set_size(hdr, GUI_W, GUI_HEADER_H + 8);
  lv_obj_set_style_bg_color(hdr, lv_color_hex(GUI_COL_HEADER), 0);
  lv_obj_set_style_bg_opa(hdr, LV_OPA_COVER, 0);
  lv_obj_t* t = uiLabel(hdr, &lv_font_montserrat_28, GUI_COL_TEXT);
  lv_label_set_text(t, title);
  lv_obj_align(t, LV_ALIGN_LEFT_MID, 14, 0);
  if (titleOut) *titleOut = t;
  if (onClose) {
    lv_obj_t* c = uiButton(hdr, LV_SYMBOL_CLOSE " Close", 160, 48, onClose);
    lv_obj_align(c, LV_ALIGN_RIGHT_MID, -8, 0);
  }
  return o;
}

static void uiAge(char* out, size_t n, uint32_t ageMs) {
  uint32_t s = ageMs / 1000;
  if (s < 120)        snprintf(out, n, "%lu s ago", (unsigned long)s);
  else if (s < 7200)  snprintf(out, n, "%lu min ago", (unsigned long)(s / 60));
  else                snprintf(out, n, "%lu h ago", (unsigned long)(s / 3600));
}

static void uiSpan(char* out, size_t n, uint32_t ms) {
  uint32_t s = ms / 1000;
  if (s < 120)        snprintf(out, n, "%lu s", (unsigned long)s);
  else if (s < 7200)  snprintf(out, n, "%lu min", (unsigned long)(s / 60));
  else                snprintf(out, n, "%lu h %lu min", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60));
}

// Time since start-up as h:mm:ss (there is no clock on this board)
static void uiClock(char* out, size_t n, uint32_t ms) {
  uint32_t s = ms / 1000;
  snprintf(out, n, "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
}

// Alarms still to be acknowledged, leaving out ones just tapped
static uint8_t uiOpenAlarms(const GuiTyre& t) {
  uint8_t m = t.alarms & (uint8_t)~t.acked;
  for (uint8_t k = 0; k < WS_GUI_MAX_TYRES; k++) {
    if (uiPendMask[k] && strcmp(uiPendKey[k], t.key) == 0) m &= (uint8_t)~uiPendMask[k];
  }
  return m;
}

static bool uiStale(const GuiTyre& t, uint32_t now) {
  return !t.seen || !t.decoded || (now - t.lastSeenMs) > guiView.staleMs;
}

static int uiTyreState(const GuiTyre& t, uint32_t now) {
  if (t.alarms) return 2;
  return uiStale(t, now) ? 1 : 0;
}

static uint32_t uiStateColor(int st) {
  return st == 2 ? GUI_COL_ALARM : (st == 1 ? GUI_COL_STALE : GUI_COL_TEXT);
}

static int uiFindTyre(const char* key) {
  for (uint8_t i = 0; i < guiView.count; i++) if (strcmp(guiView.t[i].key, key) == 0) return i;
  return -1;
}

static uint8_t uiNewestBit(const GuiTyre& t, uint8_t mask) {
  uint8_t best = 0;
  uint32_t bestAt = 0;
  for (uint8_t b = 0; b < 8; b++) {
    if (!(mask & (1 << b))) continue;
    if (!best || (int32_t)(t.alarmAt[b] - bestAt) > 0) { best = (uint8_t)(1 << b); bestAt = t.alarmAt[b]; }
  }
  return best;
}

static uint8_t uiBitIndex(uint8_t bit) { return (uint8_t)__builtin_ctz(bit); }

// Remember alarms just acknowledged by a tap, so they leave the screen straight away
static void uiMarkPending(const char* key, uint8_t mask) {
  int slot = -1;
  for (uint8_t k = 0; k < WS_GUI_MAX_TYRES; k++) if (uiPendMask[k] && strcmp(uiPendKey[k], key) == 0) slot = k;
  for (uint8_t k = 0; k < WS_GUI_MAX_TYRES && slot < 0; k++) if (!uiPendMask[k]) slot = k;
  if (slot < 0) return;
  strlcpy(uiPendKey[slot], key, WS_GUI_KEY_LEN);
  uiPendMask[slot] |= mask;
  uiPendAt[slot] = millis();
}

static const char* uiVehicleName(uint8_t g, bool upper) {
  if (g == 1) {
    if (guiView.vehType == VT_BIKE) return upper ? "BIKE" : "Bike";
    return upper ? "CAR" : "Car";
  }
  if (g == 2) return upper ? "TRAILER" : "Trailer";
  return upper ? "NOT PLACED YET" : "Not placed";
}

// Layout signature over what decides tile layout and names
static uint32_t uiCalcSig() {
  uint32_t h = 2166136261u;   // FNV-1a
  auto mix = [&h](uint8_t b) { h = (h ^ b) * 16777619u; };
  mix(guiView.count);
  mix(guiView.vehType);
  for (uint8_t i = 0; i < guiView.count; i++) {
    const GuiTyre& t = guiView.t[i];
    mix(t.vehicle);
    mix(t.pos);
    mix(t.parked);
    for (const char* c = t.key; *c; c++) mix((uint8_t)*c);
    for (const char* c = t.label; *c; c++) mix((uint8_t)*c);
  }
  return h;
}

// ------------------------------------------------------------------
// Toast (short message above the alarm bar) and confirmation box
// ------------------------------------------------------------------
static void uiToastShow(const char* text) {
  uiSetText(uiToast, text);
  uiShow(uiToast, true);
  lv_obj_move_foreground(uiToast);
  uiToastUntil = millis() + GUI_TOAST_MS;
}

static lv_obj_t* cfOverlay = nullptr;
static lv_obj_t* cfText;
static lv_obj_t* cfYes;
static char      cfCmd[WS_GUI_CMD_LEN];
static void (*cfAfter)() = nullptr;

static void cfClose(lv_event_t* e) { (void)e; uiShow(cfOverlay, false); }
static void cfYesClicked(lv_event_t* e) {
  (void)e;
  uiShow(cfOverlay, false);
  if (cfCmd[0]) guiSendCommand(cfCmd);
  if (cfAfter) cfAfter();
}

// Asks before a command that can't be undone
static void uiConfirm(const char* text, const char* yesText, const char* cmd, void (*after)() = nullptr) {
  if (!cfOverlay) {
    cfOverlay = uiBox(lv_layer_top());
    lv_obj_set_size(cfOverlay, GUI_W, GUI_H);
    lv_obj_set_style_bg_color(cfOverlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(cfOverlay, LV_OPA_50, 0);
    lv_obj_add_flag(cfOverlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t* p = uiBox(cfOverlay);
    lv_obj_set_size(p, 640, 300);
    lv_obj_center(p);
    lv_obj_set_style_bg_color(p, lv_color_hex(GUI_COL_PANEL), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, 14, 0);
    lv_obj_set_style_pad_all(p, 24, 0);
    cfText = uiLabel(p, &lv_font_montserrat_24, GUI_COL_TEXT);
    lv_obj_set_width(cfText, 592);
    lv_label_set_long_mode(cfText, LV_LABEL_LONG_WRAP);
    lv_obj_align(cfText, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_t* no = uiButton(p, "Cancel", 200, 60, cfClose);
    lv_obj_align(no, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    cfYes = uiButton(p, "", 260, 60, cfYesClicked);
    lv_obj_set_style_bg_color(cfYes, lv_color_hex(GUI_COL_ALARM), 0);
    lv_obj_align(cfYes, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
  }
  lv_label_set_text(cfText, text);
  uiButtonText(cfYes, yesText);
  strlcpy(cfCmd, cmd ? cmd : "", sizeof(cfCmd));
  cfAfter = after;
  uiShow(cfOverlay, true);
  lv_obj_move_foreground(cfOverlay);
}

// ------------------------------------------------------------------
// Close-up window (opens by itself on a new alarm)
// ------------------------------------------------------------------
static void uiPopClose(lv_event_t* e) {
  (void)e;
  if (popOverlay) uiShow(popOverlay, false);
  popKey[0] = 0;
  popAlarmed = false;
}

static void uiPopAck(lv_event_t* e) {
  (void)e;
  int i = uiFindTyre(popKey);
  if (i < 0) return;
  const GuiTyre& t = guiView.t[i];
  uint8_t open = uiOpenAlarms(t);
  if (!open) return;
  guiSendf("ack %u", (unsigned)t.idx);
  uiMarkPending(t.key, open);
}

static void uiPopCreate() {
  // The overlay stops taps reaching the tyres but leaves the alarm bar usable
  popOverlay = uiBox(lv_scr_act());
  lv_obj_set_pos(popOverlay, 0, 0);
  lv_obj_set_size(popOverlay, GUI_W, GUI_OVL_H);
  lv_obj_set_style_bg_color(popOverlay, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(popOverlay, LV_OPA_40, 0);
  lv_obj_add_flag(popOverlay, LV_OBJ_FLAG_CLICKABLE);

  popPanel = uiBox(popOverlay);
  lv_obj_set_size(popPanel, 920, 520);
  lv_obj_align(popPanel, LV_ALIGN_CENTER, 0, 0);
  lv_obj_set_style_bg_color(popPanel, lv_color_hex(GUI_COL_PANEL), 0);
  lv_obj_set_style_bg_opa(popPanel, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(popPanel, 12, 0);
  lv_obj_set_style_border_width(popPanel, 4, 0);
  lv_obj_set_style_pad_all(popPanel, 20, 0);

  // Large header with the newest alarm
  popBanner = uiBox(popPanel);
  lv_obj_set_size(popBanner, 872, 116);
  lv_obj_set_pos(popBanner, 0, 0);
  lv_obj_set_style_bg_color(popBanner, lv_color_hex(GUI_COL_ALARM), 0);
  lv_obj_set_style_bg_opa(popBanner, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(popBanner, 8, 0);
  popBannerName = uiLabel(popBanner, &lv_font_montserrat_48, 0xFFFFFF);
  lv_obj_set_width(popBannerName, 840);
  lv_label_set_long_mode(popBannerName, LV_LABEL_LONG_DOT);
  lv_obj_align(popBannerName, LV_ALIGN_TOP_LEFT, 16, 8);
  popBannerText = uiLabel(popBanner, &lv_font_montserrat_24, 0xFFFFFF);
  lv_obj_set_width(popBannerText, 840);
  lv_label_set_long_mode(popBannerText, LV_LABEL_LONG_DOT);
  lv_obj_align(popBannerText, LV_ALIGN_TOP_LEFT, 16, 74);

  popTitle = uiLabel(popPanel, &lv_font_montserrat_28, GUI_COL_TEXT);
  lv_obj_set_width(popTitle, 872);
  lv_label_set_long_mode(popTitle, LV_LABEL_LONG_DOT);

  popPsi = uiLabel(popPanel, &lv_font_montserrat_48, GUI_COL_TEXT);
  popUnit = uiLabel(popPanel, &lv_font_montserrat_28, GUI_COL_TEXT);
  popInfo = uiLabel(popPanel, &lv_font_montserrat_20, GUI_COL_TEXT);
  lv_obj_set_width(popInfo, 872);

  popAlarms = uiLabel(popPanel, &lv_font_montserrat_20, GUI_COL_ALARM);
  lv_obj_set_width(popAlarms, 480);
  lv_label_set_long_mode(popAlarms, LV_LABEL_LONG_WRAP);

  lv_obj_t* closeBtn = uiButton(popPanel, "Close", 150, 60, uiPopClose);
  lv_obj_align(closeBtn, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
  popAckBtn = uiButton(popPanel, "Acknowledge", 220, 60, uiPopAck);
  lv_obj_set_style_bg_color(popAckBtn, lv_color_hex(GUI_COL_ALARM), 0);
  lv_obj_align(popAckBtn, LV_ALIGN_BOTTOM_RIGHT, -166, 0);
}

static void uiPopUpdate(uint32_t now) {
  if (!popOverlay || popKey[0] == 0) return;
  int i = uiFindTyre(popKey);
  if (i < 0) { uiPopClose(nullptr); return; }
  const GuiTyre& t = guiView.t[i];
  // An alarm pop-up closes by itself once the tyre is back in range
  if (popAlarmed && !t.alarms) { uiPopClose(nullptr); return; }
  if (t.alarms) popAlarmed = true;

  int st = uiTyreState(t, now);
  uint32_t col = uiStateColor(st);
  char buf[512];

  // Banner: the newest alarm, large
  int y0 = 0;
  if (t.alarms) {
    uint8_t bit = uiNewestBit(t, t.alarms);
    uint8_t b = uiBitIndex(bit);
    char since[24];
    uiAge(since, sizeof(since), now - t.alarmAt[b]);
    uiSetText(popBannerName, GUI_ALARM_NAME[b]);
    snprintf(buf, sizeof(buf), "%s - %s, %s%s", t.title, t.alarmText[b], since,
             (t.acked & bit) ? " (acknowledged)" : "");
    uiSetText(popBannerText, buf);
    uiShow(popBanner, true);
    y0 = 128;
  } else {
    uiShow(popBanner, false);
  }
  lv_obj_set_pos(popTitle, 0, y0);
  lv_obj_set_pos(popPsi, 0, y0 + 40);
  lv_obj_set_pos(popInfo, 0, y0 + 104);
  lv_obj_set_pos(popAlarms, 0, y0 + 236);
  uiShow(popAckBtn, uiOpenAlarms(t) != 0);

  lv_obj_set_style_border_color(popPanel, lv_color_hex(col), 0);
  lv_obj_set_style_text_color(popTitle, lv_color_hex(col), 0);
  lv_obj_set_style_text_color(popPsi, lv_color_hex(col), 0);
  lv_obj_set_style_text_color(popUnit, lv_color_hex(col), 0);
  lv_obj_set_style_text_color(popInfo, lv_color_hex(st == 1 ? GUI_COL_STALE : GUI_COL_TEXT), 0);
  uiSetText(popTitle, t.title);

  if (t.decoded) {
    snprintf(buf, sizeof(buf), "%.1f", t.psi);
    uiSetText(popPsi, buf);
    snprintf(buf, sizeof(buf), "psi   (%.2f bar)", t.psi * 0.0689476f);
    uiSetText(popUnit, buf);
  } else {
    uiSetText(popPsi, "--.-");
    uiSetText(popUnit, t.seen ? "psi   (not decoded)" : "psi");
  }
  lv_obj_align_to(popUnit, popPsi, LV_ALIGN_OUT_RIGHT_BOTTOM, 16, -6);

  char age[24], batt[24];
  if (t.seen) uiAge(age, sizeof(age), now - t.lastSeenMs);
  else        strlcpy(age, "not heard yet", sizeof(age));
  if (!isnan(t.battPct))    snprintf(batt, sizeof(batt), "%.0f %%", t.battPct);
  else if (!isnan(t.battV)) snprintf(batt, sizeof(batt), "%.2f V", t.battV);
  else                      strlcpy(batt, "-", sizeof(batt));
  size_t n = 0;
  buf[0] = 0;
  if (t.decoded) uiCat(buf, sizeof(buf), n, "Temperature:  %d C      ", t.tempC);
  else           uiCat(buf, sizeof(buf), n, "Temperature:  -      ");
  uiCat(buf, sizeof(buf), n, "Battery:  %s      ", batt);
  if (t.seen) uiCat(buf, sizeof(buf), n, "Signal:  %d dBm\n", t.rssi);
  else        uiCat(buf, sizeof(buf), n, "Signal:  -\n");
  uiCat(buf, sizeof(buf), n, "Last heard:  %s%s  (%s)\n", age,
        (t.seen && uiStale(t, now)) ? " - STALE" : "", t.via);
  uiCat(buf, sizeof(buf), n, "Sensor:  %s  %s", t.family, t.key);
  uiSetText(popInfo, buf);

  // Every active alarm, newest first
  n = 0;
  buf[0] = 0;
  uint8_t left = t.alarms;
  while (left) {
    uint8_t bit = uiNewestBit(t, left);
    left &= (uint8_t)~bit;
    uint8_t b = uiBitIndex(bit);
    char since[24];
    uiAge(since, sizeof(since), now - t.alarmAt[b]);
    uiCat(buf, sizeof(buf), n, "%s%s: %s  (raised %s)%s", n ? "\n" : "", GUI_ALARM_NAME[b],
          t.alarmText[b], since, (t.acked & bit) ? "  - acknowledged" : "");
  }
  uiSetText(popAlarms, t.alarms ? buf : "No alarms");
  lv_obj_set_style_text_color(popAlarms, lv_color_hex(t.alarms ? GUI_COL_ALARM : GUI_COL_TEXT), 0);
}

static void uiPopOpen(const char* key) {
  if (!popOverlay) uiPopCreate();
  strlcpy(popKey, key, sizeof(popKey));
  popAlarmed = false;
  uiShow(popOverlay, true);
  lv_obj_move_foreground(popOverlay);
  uiPopUpdate(millis());
}

// ------------------------------------------------------------------
// Main screen layout: columns, pages, tiles
// ------------------------------------------------------------------
static void uiAddCol(uint8_t group, int8_t top, int8_t bottom, int8_t mid) {
  if (uiColCount >= WS_GUI_MAX_TYRES) return;
  uiCols[uiColCount++] = { group, top, bottom, mid };
}

static void uiBuildColumns() {
  bool placed[WS_GUI_MAX_TYRES] = {false};
  for (uint8_t i = 0; i < guiView.count; i++) placed[i] = guiView.t[i].parked;   // trailer off: no tile
  uiColCount = 0;
  static const uint8_t GROUPS[] = { 1, 2, 0 };   // car, trailer, not assigned
  for (uint8_t g : GROUPS) {
    if (g != 0) {
      for (uint8_t axle = 1; axle <= 4; axle++) {      // axle columns, front first
        int8_t top = -1, bottom = -1, mid = -1;
        for (uint8_t i = 0; i < guiView.count; i++) {
          const GuiTyre& t = guiView.t[i];
          if (placed[i] || t.vehicle != g || guiPosAxle(t.pos) != axle) continue;
          if (guiPosCenter(t.pos)) { if (mid < 0) { mid = i; placed[i] = true; } continue; }
          if (guiPosRight(t.pos) && top < 0)    { top = i;    placed[i] = true; }
          if (!guiPosRight(t.pos) && bottom < 0 && !placed[i]) { bottom = i; placed[i] = true; }
        }
        if (top >= 0 || bottom >= 0) uiAddCol(g, top, bottom, -1);
        if (mid >= 0) uiAddCol(g, -1, -1, mid);          // single-track (bike) wheel
      }
      int8_t sp[2] = { -1, -1 };                         // spares after the axles
      uint8_t ns = 0;
      for (uint8_t i = 0; i < guiView.count; i++) {
        const GuiTyre& t = guiView.t[i];
        if (placed[i] || t.vehicle != g || t.pos != 1) continue;
        sp[ns++] = i;
        placed[i] = true;
        if (ns == 2) { uiAddCol(g, sp[0], sp[1], -1); ns = 0; sp[0] = sp[1] = -1; }
      }
      if (ns == 1) uiAddCol(g, -1, -1, sp[0]);
    }
    int8_t pend = -1;                                    // anything left: two per column
    for (uint8_t i = 0; i < guiView.count; i++) {
      if (placed[i] || guiView.t[i].vehicle != g) continue;
      placed[i] = true;
      if (pend < 0) pend = i;
      else { uiAddCol(g, pend, i, -1); pend = -1; }
    }
    if (pend >= 0) uiAddCol(g, pend, -1, -1);
  }

  // Pages: keep a vehicle together when it fits, split it only when it alone is too wide
  uiPageCount = 0;
  uint8_t c = 0;
  while (c < uiColCount) {
    uint8_t g = uiCols[c].group;
    uint8_t len = 0;
    while (c + len < uiColCount && uiCols[c + len].group == g) len++;
    if (uiPageCount && uiPages[uiPageCount - 1].count + len <= GUI_MAX_COLS) {
      uiPages[uiPageCount - 1].count += len;
    } else {
      for (uint8_t off = 0; off < len; off += GUI_MAX_COLS) {
        uint8_t take = (uint8_t)((len - off) < GUI_MAX_COLS ? (len - off) : GUI_MAX_COLS);
        uiPages[uiPageCount++] = { (uint8_t)(c + off), take };
      }
    }
    c += len;
  }
  if (uiPage >= uiPageCount) uiPage = 0;
}

static void uiTileClicked(lv_event_t* e) {
  int k = (int)(intptr_t)lv_event_get_user_data(e);
  if (k >= 0 && k < uiTileCount && uiTiles[k].ti >= 0) uiPopOpen(guiView.t[uiTiles[k].ti].key);
}

static void uiMakeTile(int ti, int x, int y, int w, int h) {
  if (uiTileCount >= WS_GUI_MAX_TYRES) return;
  UiTile& u = uiTiles[uiTileCount];
  bool wide = w >= 220;
  u.ti = (int8_t)ti;
  u.state = -1;
  u.box = uiBox(uiArea);
  lv_obj_set_pos(u.box, x, y);
  lv_obj_set_size(u.box, w, h);
  lv_obj_set_style_bg_color(u.box, lv_color_hex(GUI_COL_TILE), 0);
  lv_obj_set_style_bg_opa(u.box, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(u.box, 14, 0);
  lv_obj_set_style_border_width(u.box, 2, 0);
  lv_obj_set_style_pad_all(u.box, 6, 0);
  lv_obj_add_flag(u.box, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(u.box, uiTileClicked, LV_EVENT_CLICKED, (void*)(intptr_t)uiTileCount);
  lv_obj_set_flex_flow(u.box, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(u.box, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  const lv_font_t* small = wide ? &lv_font_montserrat_24 : &lv_font_montserrat_20;
  u.name   = uiLabel(u.box, small, GUI_COL_TEXT);
  u.psi    = uiLabel(u.box, &lv_font_montserrat_48, GUI_COL_TEXT);
  u.unit   = uiLabel(u.box, small, GUI_COL_TEXT);
  u.info   = uiLabel(u.box, small, GUI_COL_TEXT);
  u.status = uiLabel(u.box, wide ? &lv_font_montserrat_20 : &lv_font_montserrat_16, GUI_COL_TEXT);
  lv_obj_t* labels[] = { u.name, u.unit, u.info, u.status };
  for (lv_obj_t* l : labels) {
    lv_obj_set_width(l, w - 16);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  }
  uiTileCount++;
}

static void uiPageButton(lv_event_t* e) {
  if (uiPageCount < 2) return;
  if (lv_event_get_target(e) == uiPrev) uiPage = (uint8_t)((uiPage + uiPageCount - 1) % uiPageCount);
  else                                  uiPage = (uint8_t)((uiPage + 1) % uiPageCount);
  uiNeedRebuild = true;
}

static void uiRebuild() {
  uiNeedRebuild = false;
  lv_obj_clean(uiArea);
  uiTileCount = 0;

  if (guiView.count == 0 || uiColCount == 0) {
    uiSetText(uiEmpty, guiView.count == 0
      ? "No tyres set up yet.\n\nTap  " LV_SYMBOL_SETTINGS " Menu  >  RF unit  >  Scan for sensors,\n"
        "then tap a sensor in the list and the wheel it is on."
      : "The trailer is off, so its tyres are not shown or checked.\n\n"
        "Turn it on with the Trailer switch at the top.");
    uiShow(uiEmpty, true);
    uiShow(uiPrev, false);
    uiShow(uiNext, false);
    uiSetText(uiPageLabel, "");
    return;
  }
  uiShow(uiEmpty, false);

  bool paged = uiPageCount > 1;
  uiShow(uiPrev, paged);
  uiShow(uiNext, paged);
  char buf[24];
  if (paged) snprintf(buf, sizeof(buf), "%u / %u", (unsigned)(uiPage + 1), (unsigned)uiPageCount);
  else       buf[0] = 0;
  uiSetText(uiPageLabel, buf);

  const UiPage& pg = uiPages[uiPage];
  int groups = 0;
  for (uint8_t k = 0; k < pg.count; k++)
    if (k == 0 || uiCols[pg.first + k].group != uiCols[pg.first + k - 1].group) groups++;

  int areaW = GUI_W - 2 * GUI_MARGIN;
  int areaH = GUI_H - GUI_HEADER_H - GUI_BAR_H - 2 * GUI_MARGIN;
  int tileW = (areaW - (pg.count - 1) * GUI_COL_GAP - (groups - 1) * (GUI_GROUP_GAP - GUI_COL_GAP)) / pg.count;
  if (tileW > GUI_MAX_TILE_W) tileW = GUI_MAX_TILE_W;
  int usedW = pg.count * tileW + (pg.count - 1) * GUI_COL_GAP + (groups - 1) * (GUI_GROUP_GAP - GUI_COL_GAP);
  int tileH = (areaH - GUI_GROUP_H - GUI_ROW_GAP) / 2;
  int x = (areaW - usedW) / 2;
  int y0 = GUI_GROUP_H;

  int groupX = x;
  for (uint8_t k = 0; k < pg.count; k++) {
    const UiCol& col = uiCols[pg.first + k];
    bool firstOfGroup = (k == 0 || col.group != uiCols[pg.first + k - 1].group);
    if (firstOfGroup && k > 0) x += GUI_GROUP_GAP - GUI_COL_GAP;
    if (firstOfGroup) groupX = x;
    if (col.top >= 0)    uiMakeTile(col.top,    x, y0, tileW, tileH);
    if (col.bottom >= 0) uiMakeTile(col.bottom, x, y0 + tileH + GUI_ROW_GAP, tileW, tileH);
    if (col.mid >= 0)    uiMakeTile(col.mid,    x, y0 + (tileH + GUI_ROW_GAP) / 2, tileW, tileH);
    bool lastOfGroup = (k == pg.count - 1 || uiCols[pg.first + k + 1].group != col.group);
    if (lastOfGroup) {                                    // vehicle name over its columns
      lv_obj_t* gl = uiLabel(uiArea, &lv_font_montserrat_20, GUI_COL_TEXT);
      lv_label_set_text(gl, uiVehicleName(col.group, true));
      lv_obj_set_width(gl, x + tileW - groupX);
      lv_obj_set_style_text_align(gl, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_set_pos(gl, groupX, 2);
    }
    x += tileW + GUI_COL_GAP;
  }
}

static void uiTileUpdate(UiTile& u, uint32_t now) {
  const GuiTyre& t = guiView.t[u.ti];
  int st = uiTyreState(t, now);
  if (st != u.state) {
    u.state = (int8_t)st;
    uint32_t col = uiStateColor(st);
    lv_obj_set_style_border_color(u.box, lv_color_hex(col), 0);
    lv_obj_set_style_border_width(u.box, st == 2 ? 5 : 2, 0);
    lv_obj_set_style_bg_color(u.box, lv_color_hex(st == 2 ? GUI_COL_TILE_AL : GUI_COL_TILE), 0);
    lv_obj_t* labels[] = { u.name, u.psi, u.unit, u.info, u.status };
    for (lv_obj_t* l : labels) lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
  }

  char buf[64];
  uiSetText(u.name, t.label);
  if (t.decoded) {
    snprintf(buf, sizeof(buf), "%.1f", t.psi);
    uiSetText(u.psi, buf);
    snprintf(buf, sizeof(buf), "psi  %.2f bar", t.psi * 0.0689476f);
    uiSetText(u.unit, buf);
    char batt[16] = "";
    if (!isnan(t.battPct))    snprintf(batt, sizeof(batt), "   %.0f%%", t.battPct);
    else if (!isnan(t.battV)) snprintf(batt, sizeof(batt), "   %.1f V", t.battV);
    snprintf(buf, sizeof(buf), "%d C%s", t.tempC, batt);
    uiSetText(u.info, buf);
  } else {
    uiSetText(u.psi, "--.-");
    uiSetText(u.unit, "psi");
    uiSetText(u.info, t.seen ? "not decoded" : "");
  }

  if (t.alarms) {
    uint8_t bit = uiNewestBit(t, t.alarms);
    uiSetText(u.status, GUI_ALARM_NAME[uiBitIndex(bit)]);
  } else if (!t.seen) {
    uiSetText(u.status, "not heard yet");
  } else {
    char age[24];
    uiAge(age, sizeof(age), now - t.lastSeenMs);
    if (uiStale(t, now)) {
      char s[40];
      snprintf(s, sizeof(s), "STALE %s", age);
      uiSetText(u.status, s);
    } else {
      uiSetText(u.status, age);
    }
  }
}

// ------------------------------------------------------------------
// Active alarm list (tap the alarm bar): every active alarm, newest first, in a scrolling list.
// Tapping one acknowledges it; "Acknowledge all" sends a plain "ack".
// ------------------------------------------------------------------
static const uint8_t AL_MAX_ROWS = 40;
struct AlItem { int8_t ti; uint8_t bit; uint32_t at; };

static lv_obj_t* alOverlay = nullptr;
static lv_obj_t* alList;
static lv_obj_t* alAckAll;
static lv_obj_t* alTitle[AL_MAX_ROWS];
static lv_obj_t* alSub[AL_MAX_ROWS];
static lv_obj_t* alTag[AL_MAX_ROWS];
static char      alKey[AL_MAX_ROWS][WS_GUI_KEY_LEN];
static uint8_t   alBit[AL_MAX_ROWS];
static uint8_t   alCount = 0;
static uint32_t  alSig = 0;

static void alRefresh(uint32_t now);

// Active alarms of the tyres on show (not a trailer that is off), newest first
static uint8_t alCollect(AlItem* out) {
  uint8_t n = 0;
  for (uint8_t i = 0; i < guiView.count; i++) {
    const GuiTyre& t = guiView.t[i];
    if (t.parked) continue;
    for (uint8_t b = 0; b < 8 && n < AL_MAX_ROWS; b++)
      if (t.alarms & (1 << b)) out[n++] = { (int8_t)i, (uint8_t)(1 << b), t.alarmAt[b] };
  }
  for (uint8_t a = 1; a < n; a++) {             // insertion sort: few rows
    AlItem x = out[a];
    int b = a - 1;
    while (b >= 0 && (int32_t)(x.at - out[b].at) > 0) { out[b + 1] = out[b]; b--; }
    out[b + 1] = x;
  }
  return n;
}

static void alClose(lv_event_t* e) { (void)e; if (alOverlay) uiShow(alOverlay, false); }

static void alRowClicked(lv_event_t* e) {
  int k = (int)(intptr_t)lv_event_get_user_data(e);
  if (k < 0 || k >= alCount) return;
  int i = uiFindTyre(alKey[k]);
  if (i < 0) return;
  const GuiTyre& t = guiView.t[i];
  if (!(uiOpenAlarms(t) & alBit[k])) return;    // already acknowledged
  guiSendf("ack %u %s", (unsigned)t.idx, GUI_ALARM_WORD[uiBitIndex(alBit[k])]);
  uiMarkPending(t.key, alBit[k]);               // shown as acknowledged straight away; loop() confirms
  alRefresh(millis());
}

static void alAckAllClicked(lv_event_t* e) {
  (void)e;
  guiSendCommand("ack");                        // every alarm, and an RF unit / repeater fault
  for (uint8_t i = 0; i < guiView.count; i++) {
    uint8_t m = uiOpenAlarms(guiView.t[i]);
    if (m && !guiView.t[i].parked) uiMarkPending(guiView.t[i].key, m);
  }
  if (guiView.statusFlash) uiStatusAckUntil = millis() + GUI_ACK_WAIT_MS;
  alRefresh(millis());
}

static void alCreate() {
  alOverlay = uiOverlay(LV_SYMBOL_WARNING " Active alarms", nullptr, alClose);
  lv_obj_t* hdr = lv_obj_get_child(alOverlay, 0);
  alAckAll = uiButton(hdr, LV_SYMBOL_OK " Acknowledge all", 300, 48, alAckAllClicked);
  lv_obj_set_style_bg_color(alAckAll, lv_color_hex(GUI_COL_ALARM), 0);
  lv_obj_align(alAckAll, LV_ALIGN_RIGHT_MID, -180, 0);
  alList = uiBox(alOverlay);
  lv_obj_set_pos(alList, 0, GUI_HEADER_H + 8);
  lv_obj_set_size(alList, GUI_W, GUI_OVL_H - GUI_HEADER_H - 8);
  lv_obj_set_style_pad_all(alList, 12, 0);
  lv_obj_set_style_pad_row(alList, 10, 0);
  lv_obj_set_flex_flow(alList, LV_FLEX_FLOW_COLUMN);
  lv_obj_add_flag(alList, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(alList, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(alList, LV_SCROLLBAR_MODE_AUTO);
  lv_obj_set_style_bg_color(alList, lv_color_hex(GUI_COL_BUTTON), LV_PART_SCROLLBAR);   // uiBox dropped the theme's
  lv_obj_set_style_bg_opa(alList, LV_OPA_60, LV_PART_SCROLLBAR);
  lv_obj_set_style_width(alList, 8, LV_PART_SCROLLBAR);
  lv_obj_set_style_radius(alList, 4, LV_PART_SCROLLBAR);
}

static void alBuild(const AlItem* it, uint8_t n) {
  lv_obj_clean(alList);
  lv_obj_scroll_to_y(alList, 0, LV_ANIM_OFF);
  alCount = 0;
  if (!n) {
    lv_obj_t* l = uiLabel(alList, &lv_font_montserrat_24, GUI_COL_DIM);
    lv_label_set_text(l, "No active alarms.");
    return;
  }
  for (uint8_t k = 0; k < n; k++) {
    const GuiTyre& t = guiView.t[it[k].ti];
    char title[80];
    snprintf(title, sizeof(title), "%s - %s", t.title, GUI_ALARM_NAME[uiBitIndex(it[k].bit)]);
    lv_obj_t* r = uiRow(alList, title, "", &alSub[k]);
    alTitle[k] = lv_obj_get_child(lv_obj_get_child(r, 0), 0);
    lv_obj_set_width(alTitle[k], lv_pct(100));
    lv_label_set_long_mode(alTitle[k], LV_LABEL_LONG_DOT);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, alRowClicked, LV_EVENT_CLICKED, (void*)(intptr_t)k);
    alTag[k] = uiLabel(r, &lv_font_montserrat_20, GUI_COL_ALARM);
    lv_obj_set_width(alTag[k], 230);
    lv_obj_set_style_text_align(alTag[k], LV_TEXT_ALIGN_RIGHT, 0);
    strlcpy(alKey[k], t.key, WS_GUI_KEY_LEN);
    alBit[k] = it[k].bit;
    alCount++;
  }
}

// Rebuilt only when the set of alarms changes (so the list keeps its scroll position);
// the ages and acknowledged states are updated in place
static void alRefresh(uint32_t now) {
  static AlItem it[AL_MAX_ROWS];
  uint8_t n = alCollect(it);
  uint32_t h = 2166136261u;   // FNV-1a over the keys and alarm bits, in order
  auto mix = [&h](uint8_t b) { h = (h ^ b) * 16777619u; };
  mix(n);
  for (uint8_t k = 0; k < n; k++) {
    for (const char* c = guiView.t[it[k].ti].key; *c; c++) mix((uint8_t)*c);
    mix(it[k].bit);
  }
  if (h != alSig) { alSig = h; alBuild(it, n); }

  bool anyOpen = false;
  for (uint8_t k = 0; k < alCount; k++) {
    int i = uiFindTyre(alKey[k]);
    if (i < 0) continue;
    const GuiTyre& t = guiView.t[i];
    uint8_t b = uiBitIndex(alBit[k]);
    bool open = (uiOpenAlarms(t) & alBit[k]) != 0;
    anyOpen = anyOpen || open;
    char age[24], s[120];
    uiAge(age, sizeof(age), now - t.alarmAt[b]);
    snprintf(s, sizeof(s), "%s.  Raised %s.", t.alarmText[b], age);
    uiSetText(alSub[k], s);
    uiSetText(alTag[k], open ? "Tap to acknowledge" : LV_SYMBOL_OK " Acknowledged");
    lv_obj_set_style_text_color(alTag[k], lv_color_hex(open ? GUI_COL_ALARM : GUI_COL_DIM), 0);
    lv_obj_set_style_text_color(alTitle[k], lv_color_hex(open ? GUI_COL_ALARM : GUI_COL_TEXT), 0);
  }
  uiShow(alAckAll, anyOpen);
}

static void alOpen() {
  if (!alOverlay) alCreate();
  alSig = 0;                                    // rebuilt from the top
  alRefresh(millis());
  uiShow(alOverlay, true);
  lv_obj_move_foreground(alOverlay);
}

static void alUpdate(uint32_t now) {
  if (alOverlay && !lv_obj_has_flag(alOverlay, LV_OBJ_FLAG_HIDDEN)) alRefresh(now);
}

// ------------------------------------------------------------------
// Alarm bar: tap it for the list of active alarms
// ------------------------------------------------------------------
static void uiBarClicked(lv_event_t* e) {
  (void)e;
  for (uint8_t i = 0; i < guiView.count; i++) {
    if (guiView.t[i].alarms && !guiView.t[i].parked) { alOpen(); return; }
  }
}

// Shows the newest alarm not yet acknowledged; alarms that cleared are gone from the snapshot,
// so a fixed fault leaves the bar by itself
static void uiBarUpdate(uint32_t now) {
  int best = -1;
  uint8_t bestBit = 0;
  uint32_t bestAt = 0;
  int open = 0, active = 0;
  for (uint8_t i = 0; i < guiView.count; i++) {
    const GuiTyre& t = guiView.t[i];
    if (t.parked) continue;
    for (uint8_t b = 0; b < 8; b++) if (t.alarms & (1 << b)) active++;
    uint8_t m = uiOpenAlarms(t);
    for (uint8_t b = 0; b < 8; b++) {
      if (!(m & (1 << b))) continue;
      open++;
      if (best < 0 || (int32_t)(t.alarmAt[b] - bestAt) > 0) { best = i; bestBit = (uint8_t)(1 << b); bestAt = t.alarmAt[b]; }
    }
  }

  char buf[200];
  uint32_t col = GUI_COL_TEXT;
  if (best >= 0) {
    const GuiTyre& t = guiView.t[best];
    uint8_t b = uiBitIndex(bestBit);
    if (open > 1) snprintf(buf, sizeof(buf), "%s: %s - %s   (+%d more, tap for the list)", t.title, GUI_ALARM_NAME[b], t.alarmText[b], open - 1);
    else          snprintf(buf, sizeof(buf), "%s: %s - %s   (tap for the list)", t.title, GUI_ALARM_NAME[b], t.alarmText[b]);
    col = GUI_COL_ALARM;
  } else if (!guiView.monitoring) {
    strlcpy(buf, "Monitoring is OFF - alarms are not being checked", sizeof(buf));
    col = GUI_COL_STALE;
  } else if (active) {
    snprintf(buf, sizeof(buf), "No new alarms   (%d acknowledged, still active - tap to see them)", active);
  } else if (guiView.count) {
    strlcpy(buf, "All tyres OK", sizeof(buf));
  } else {
    buf[0] = 0;
  }
  uiSetText(uiBarLabel, buf);
  lv_obj_set_style_text_color(uiBarLabel, lv_color_hex(col), 0);
  lv_obj_set_style_border_color(uiBar, lv_color_hex(best >= 0 ? GUI_COL_ALARM : GUI_COL_HEADER), 0);
  (void)now;
}

// ------------------------------------------------------------------
// Night dimming. The 5B's backlight is switched by the CH422G expander (EXIO2): on or off, no
// PWM. So the picture is darkened instead, by a black veil on the system layer (above menus and
// pop-ups; not clickable, so taps go through to what is under it). The panel's light output goes
// roughly with the pixel value to the power 2.2, so for a brightness p the veil lets p^(1/2.2) of
// each pixel through: 60 % gives about the light a 60 % backlight would.
// ------------------------------------------------------------------
static void uiDimApply(bool on, uint8_t pct) {
  if (pct < 10 || pct > 100) pct = 60;
  if (on == uiDimOn && pct == uiDimPct) return;
  uiDimOn = on;
  uiDimPct = pct;
  float pass = powf(pct / 100.0f, 1.0f / 2.2f);
  lv_obj_set_style_bg_opa(uiDimLayer, (lv_opa_t)lroundf(255.0f * (1.0f - pass)), 0);
  uiShow(uiDimLayer, on);
  lv_obj_set_style_bg_color(uiDimBtn, lv_color_hex(on ? GUI_COL_ON : GUI_COL_BUTTON), 0);
}

// Header button: changes at once, loop() saves it
static void uiDimClicked(lv_event_t* e) {
  (void)e;
  bool on = !uiDimOn;
  uiDimApply(on, uiDimPct);
  guiSendf("dim %s", on ? "on" : "off");
  uiDimHold = millis() + GUI_HOLD_MS;
}

static void uiDimUpdate(uint32_t now) {
  if (!uiHeld(uiDimHold, now)) uiDimApply(guiView.dimOn, guiView.dimPct);
}

// Menus, scan, wheel picture and setup wizard
#include "wheelstat_gui_menu.h"

// ------------------------------------------------------------------
// Header status: flashes while an RF unit / repeater fault is not acknowledged
// ------------------------------------------------------------------
static void uiStatusClicked(lv_event_t* e) {
  (void)e;
  uint32_t now = millis();
  if (guiView.statusFlash && !uiHeld(uiStatusAckUntil, now)) {
    guiSendCommand("ack status");
    uiStatusAckUntil = now + GUI_ACK_WAIT_MS;
    return;
  }
  // Otherwise it is a shortcut to the settings it is about
  if (strstr(guiView.status, "RF unit"))       mnOpen(MN_TAB_RFUNIT);
  else if (strstr(guiView.status, "Repeater")) mnOpen(MN_TAB_RPT);
  else                                         mnOpen(MN_TAB_DISPLAY);
}

static void uiStatusUpdate(uint32_t now) {
  uiSetText(uiStatus, guiView.status);
  bool flash = guiView.statusFlash && !uiHeld(uiStatusAckUntil, now);
  bool on = flash && ((now / 500) & 1);
  uint32_t bg = on ? GUI_COL_ALARM : (flash ? 0xFFC0C0 : GUI_COL_HEADER);
  uint32_t fg = on ? 0xFFFFFF : (guiView.statusError ? GUI_COL_ALARM : (guiView.statusWarn ? GUI_COL_STALE : GUI_COL_TEXT));
  lv_obj_set_style_bg_color(uiStatusBox, lv_color_hex(bg), 0);
  lv_obj_set_style_text_color(uiStatus, lv_color_hex(fg), 0);
}

static void uiMenuClicked(lv_event_t* e) { (void)e; mnOpen(-1); }

// Trailer switch: on at once; off asks first, because it stops the trailer's alarms
static void uiTrailerOffDone() { uiTrailerHold = millis() + GUI_HOLD_MS; uiSwitchSet(uiTrailerSw, false); }
static void uiTrailerChanged(lv_event_t* e) {
  if (uiSwitchOn(e)) {
    guiSendCommand("trailer on");
    uiTrailerHold = millis() + GUI_HOLD_MS;
  } else {
    uiConfirm("Trailer unhitched?\nIts tyres are kept but no longer shown or checked, and the repeater is "
              "not used, until you turn the trailer back on.", "Turn off", "trailer off", uiTrailerOffDone);
    // no hold: the switch shows "on" again until the box is answered
  }
}

static void uiTrailerUpdate(uint32_t now) {
  uiShow(uiTrailerBox, guiView.vehType == VT_CAR_TRAILER);
  if (!uiHeld(uiTrailerHold, now)) uiSwitchSet(uiTrailerSw, guiView.trailerOn);
}

// ------------------------------------------------------------------
// Periodic update (LVGL task)
// ------------------------------------------------------------------
static void uiTick(lv_timer_t* tm) {
  (void)tm;
  uint32_t now = millis();
  bool fresh = false, freshLog = false;
  if (xSemaphoreTake(guiSnapMux, 0) == pdTRUE) {
    if (guiShared.seq != guiView.seq) { memcpy(&guiView, &guiShared, sizeof(GuiSnapshot)); fresh = true; }
    if (guiLogShared.seq != guiLogView.seq) { memcpy(&guiLogView, &guiLogShared, sizeof(GuiLog)); freshLog = true; }
    xSemaphoreGive(guiSnapMux);
  }

  if (fresh) {
    uint32_t sig = uiCalcSig();
    if (sig != uiLayoutSig) { uiLayoutSig = sig; uiBuildColumns(); uiNeedRebuild = true; }

    // Taps confirmed (or given up on)
    for (uint8_t k = 0; k < WS_GUI_MAX_TYRES; k++) {
      if (!uiPendMask[k]) continue;
      int i = uiFindTyre(uiPendKey[k]);
      if (i >= 0) uiPendMask[k] &= (uint8_t)~(guiView.t[i].acked | (uint8_t)~guiView.t[i].alarms);
      if (i < 0 || now - uiPendAt[k] > GUI_ACK_WAIT_MS) uiPendMask[k] = 0;
    }
    if (!guiView.statusFlash) uiStatusAckUntil = now;   // confirmed: no need to wait any longer

    // A new alarm opens the close-up of that tyre (the newest one if several) and shows its page
    int popTyre = -1;
    uint32_t popAt = 0;
    for (uint8_t i = 0; i < guiView.count; i++) {
      const GuiTyre& t = guiView.t[i];
      uint8_t before = 0;
      for (uint8_t k = 0; k < uiPrevCount; k++) if (strcmp(uiPrevKey[k], t.key) == 0) before = uiPrevAlarms[k];
      uint8_t added = t.alarms & (uint8_t)~before & (uint8_t)~t.acked;
      if (!added) continue;
      uint8_t bit = uiNewestBit(t, added);
      uint32_t at = t.alarmAt[uiBitIndex(bit)];
      if (popTyre < 0 || (int32_t)(at - popAt) > 0) { popTyre = i; popAt = at; }
    }
    uiPrevCount = guiView.count;
    for (uint8_t i = 0; i < guiView.count; i++) {
      strlcpy(uiPrevKey[i], guiView.t[i].key, WS_GUI_KEY_LEN);
      uiPrevAlarms[i] = guiView.t[i].alarms;
    }
    if (popTyre >= 0) {
      for (uint8_t p = 0; p < uiPageCount; p++) {
        for (uint8_t k = 0; k < uiPages[p].count; k++) {
          const UiCol& c = uiCols[uiPages[p].first + k];
          if ((c.top == popTyre || c.bottom == popTyre || c.mid == popTyre) && p != uiPage) { uiPage = p; uiNeedRebuild = true; }
        }
      }
    }
    if (uiNeedRebuild) uiRebuild();
    if (popTyre >= 0) uiPopOpen(guiView.t[popTyre].key);

    // A message from the last command
    if (guiView.noteSeq != uiNoteSeq) {
      bool first = uiNoteSeq == 0 && guiView.seq <= 2;
      uiNoteSeq = guiView.noteSeq;
      if (!first && guiView.note[0]) uiToastShow(guiView.note);
    }
    wzCheckOpen();
  } else if (uiNeedRebuild) {
    uiRebuild();
  }

  if (guiView.seq) { uiStatusUpdate(now); uiTrailerUpdate(now); uiDimUpdate(now); }
  if (uiToastUntil && !uiHeld(uiToastUntil, now)) { uiShow(uiToast, false); uiToastUntil = 0; }
  for (uint8_t k = 0; k < uiTileCount; k++) uiTileUpdate(uiTiles[k], now);
  uiBarUpdate(now);
  alUpdate(now);
  uiPopUpdate(now);
  mnUpdate(now, fresh, freshLog);
}

// ------------------------------------------------------------------
// Start-up (from setup(), before BLE)
// ------------------------------------------------------------------
static esp_panel::board::Board* guiBoard = nullptr;
static uint32_t guiLcdClockHz   = 0;   // pixel clock and bounce buffer in use (read back after start)
static uint32_t guiLcdBounceRows = 0;

// Bounce buffer heights the panel library accepts: they must divide half the frame (300 rows)
inline bool guiLcdBounceRowsValid(int rows) {
  return rows == 5 || rows == 6 || rows == 10 || rows == 12 || rows == 15 || rows == 20 || rows == 25 || rows == 30;
}

// "lcd": what the panel runs at now, and how the on-chip RAM is shared out
void guiLcdPrint(Print& out) {
  out.printf("Pixel clock    %.1f MHz (about %.0f frames/s)\n", guiLcdClockHz / 1e6,
             guiLcdClockHz / (double)((GUI_W + 24 + 160 + 160) * (GUI_H + 2 + 23 + 12)));
  out.printf("Bounce buffers 2 x %lu rows (%lu bytes of on-chip RAM)\n", (unsigned long)guiLcdBounceRows,
             (unsigned long)(2 * guiLcdBounceRows * GUI_W * 2));
  uint32_t onchip, psram, psramPeak;
  ws_lv_mem_stats(&onchip, &psram, &psramPeak);
  out.printf("LVGL memory    %lu bytes on chip, %lu in PSRAM (most ever in PSRAM: %lu)\n",
             (unsigned long)onchip, (unsigned long)psram, (unsigned long)psramPeak);
  out.printf("On-chip RAM    %lu bytes free, largest block %lu, lowest since start %lu\n",
             (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  out.printf("Snapshots      in %s\n", esp_ptr_external_ram(&guiView) ? "PSRAM" : "on-chip RAM");
}

// clockMHz / bounceRows: "lcd clock" / "lcd bounce" settings, 0 = the board's default (21 MHz, 10 rows)
bool guiBegin(uint8_t clockMHz, uint8_t bounceRows) {
  guiSnapMux = xSemaphoreCreateMutex();
  memset(&guiShared, 0, sizeof(guiShared));
  memset(&guiView, 0, sizeof(guiView));
  memset(&guiLogShared, 0, sizeof(guiLogShared));
  memset(&guiLogView, 0, sizeof(guiLogView));

  guiBoard = new esp_panel::board::Board();
  if (!guiBoard->init())  { Serial.println("Display: board init failed - running without the touchscreen"); return false; }

  // The RGB panel streams the whole frame from PSRAM through two on-chip bounce buffers. A lower
  // pixel clock needs less PSRAM bandwidth; taller bounce buffers give the refill more slack. Both
  // must be set between init() and begin().
  using esp_panel::drivers::BusRGB;
  auto* lcd = guiBoard->getLCD();
  BusRGB* rgb = nullptr;
  if (lcd && lcd->getBus() && lcd->getBus()->getBasicAttributes().type == ESP_PANEL_BUS_TYPE_RGB) {
    rgb = static_cast<BusRGB*>(lcd->getBus());
    if (clockMHz && !rgb->configRGB_FreqHz((uint32_t)clockMHz * 1000000UL))
      Serial.println("Display: could not set the pixel clock - using the board's default");
    if (bounceRows && guiLcdBounceRowsValid(bounceRows) &&
        !rgb->configRGB_BounceBufferSize((uint32_t)GUI_W * bounceRows))
      Serial.println("Display: could not set the bounce buffer size - using the board's default");
  }

  if (!guiBoard->begin()) { Serial.println("Display: board start failed - running without the touchscreen"); return false; }

  if (rgb) {
    const auto& rp = rgb->getConfig().refresh_panel;
    if (auto* full = std::get_if<BusRGB::RefreshPanelFullConfig>(&rp)) {
      guiLcdClockHz = full->timings.pclk_hz;
      guiLcdBounceRows = full->bounce_buffer_size_px / GUI_W;
    } else if (auto* part = std::get_if<BusRGB::RefreshPanelPartialConfig>(&rp)) {
      guiLcdClockHz = part->pclk_hz;
      guiLcdBounceRows = part->bounce_buffer_size_px / GUI_W;
    }
  }
  Serial.printf("Display: pixel clock %.1f MHz, bounce buffers %lu rows ('lcd' to change)\n",
                guiLcdClockHz / 1e6, (unsigned long)guiLcdBounceRows);
  if (!lvgl_port_init(guiBoard->getLCD(), guiBoard->getTouch())) {
    Serial.println("Display: LVGL start failed - running without the touchscreen");
    return false;
  }

  lvgl_port_lock(-1);
  lv_obj_t* scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_hex(GUI_COL_BG), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  // Header: name, menu button, trailer switch (car + trailer only), page buttons (only when
  // paged), Dim, status. x: title 14, menu 176-316, trailer 326-486, pages 496-656, dim 664-724,
  // status 732-1016.
  lv_obj_t* hdr = uiBox(scr);
  lv_obj_set_size(hdr, GUI_W, GUI_HEADER_H);
  lv_obj_set_pos(hdr, 0, 0);
  lv_obj_set_style_bg_color(hdr, lv_color_hex(GUI_COL_HEADER), 0);
  lv_obj_set_style_bg_opa(hdr, LV_OPA_COVER, 0);
  uiTitle = uiLabel(hdr, &lv_font_montserrat_28, GUI_COL_TEXT);
  lv_label_set_text(uiTitle, "WheelStat");
  lv_obj_align(uiTitle, LV_ALIGN_LEFT_MID, 14, 0);
  uiMenuBtn = uiButton(hdr, LV_SYMBOL_SETTINGS " Menu", 140, 44, uiMenuClicked);
  lv_obj_align(uiMenuBtn, LV_ALIGN_LEFT_MID, 176, 0);
  uiTrailerBox = uiBox(hdr);
  lv_obj_set_size(uiTrailerBox, 160, GUI_HEADER_H);
  lv_obj_align(uiTrailerBox, LV_ALIGN_LEFT_MID, 326, 0);
  lv_obj_t* tl = uiLabel(uiTrailerBox, &lv_font_montserrat_20, GUI_COL_TEXT);
  lv_label_set_text(tl, "Trailer");
  lv_obj_align(tl, LV_ALIGN_LEFT_MID, 0, 0);
  uiTrailerSw = uiSwitch(uiTrailerBox, uiTrailerChanged);
  lv_obj_set_size(uiTrailerSw, 80, 42);
  lv_obj_align(uiTrailerSw, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_obj_set_ext_click_area(uiTrailerSw, 4);
  uiShow(uiTrailerBox, false);
  uiPrev = uiButton(hdr, LV_SYMBOL_LEFT, 52, 42, uiPageButton);
  lv_obj_align(uiPrev, LV_ALIGN_LEFT_MID, 496, 0);
  uiNext = uiButton(hdr, LV_SYMBOL_RIGHT, 52, 42, uiPageButton);
  lv_obj_align(uiNext, LV_ALIGN_LEFT_MID, 604, 0);
  uiPageLabel = uiLabel(hdr, &lv_font_montserrat_24, GUI_COL_TEXT);
  lv_obj_set_width(uiPageLabel, 56);
  lv_obj_set_style_text_align(uiPageLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(uiPageLabel, LV_ALIGN_LEFT_MID, 548, 0);
  uiShow(uiPrev, false);
  uiShow(uiNext, false);
  uiDimBtn = uiButton(hdr, "Dim", 60, 42, uiDimClicked);
  lv_obj_align(uiDimBtn, LV_ALIGN_LEFT_MID, 664, 0);
  lv_obj_set_style_pad_hor(uiDimBtn, 0, 0);
  lv_obj_set_ext_click_area(uiDimBtn, 4);
  uiStatusBox = uiBox(hdr);
  lv_obj_set_size(uiStatusBox, 284, 44);
  lv_obj_align(uiStatusBox, LV_ALIGN_RIGHT_MID, -8, 0);
  lv_obj_set_style_bg_opa(uiStatusBox, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(uiStatusBox, lv_color_hex(GUI_COL_HEADER), 0);
  lv_obj_set_style_radius(uiStatusBox, 8, 0);
  lv_obj_add_flag(uiStatusBox, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(uiStatusBox, uiStatusClicked, LV_EVENT_CLICKED, nullptr);
  uiStatus = uiLabel(uiStatusBox, &lv_font_montserrat_20, GUI_COL_TEXT);
  lv_obj_set_width(uiStatus, 268);
  lv_label_set_long_mode(uiStatus, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(uiStatus, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_align(uiStatus, LV_ALIGN_RIGHT_MID, -8, 0);

  // Tyre area
  uiArea = uiBox(scr);
  lv_obj_set_pos(uiArea, GUI_MARGIN, GUI_HEADER_H + GUI_MARGIN);
  lv_obj_set_size(uiArea, GUI_W - 2 * GUI_MARGIN, GUI_H - GUI_HEADER_H - GUI_BAR_H - 2 * GUI_MARGIN);
  uiEmpty = uiLabel(scr, &lv_font_montserrat_24, GUI_COL_TEXT);
  lv_obj_set_style_text_align(uiEmpty, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(uiEmpty, "No tyres set up yet.\n\nTap  " LV_SYMBOL_SETTINGS " Menu  >  RF unit  >  Scan for sensors,\n"
                             "then tap a sensor in the list and the wheel it is on.");
  lv_obj_align(uiEmpty, LV_ALIGN_CENTER, 0, -10);

  // Alarm bar along the bottom: tap it for the list of active alarms
  uiBar = uiBox(scr);
  lv_obj_set_size(uiBar, GUI_W, GUI_BAR_H);
  lv_obj_set_pos(uiBar, 0, GUI_H - GUI_BAR_H);
  lv_obj_set_style_bg_color(uiBar, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_bg_opa(uiBar, LV_OPA_COVER, 0);
  lv_obj_set_style_border_side(uiBar, LV_BORDER_SIDE_TOP, 0);
  lv_obj_set_style_border_width(uiBar, 4, 0);
  lv_obj_set_style_border_color(uiBar, lv_color_hex(GUI_COL_HEADER), 0);
  lv_obj_add_flag(uiBar, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(uiBar, uiBarClicked, LV_EVENT_CLICKED, nullptr);
  uiBarLabel = uiLabel(uiBar, &lv_font_montserrat_24, GUI_COL_TEXT);
  lv_obj_set_width(uiBarLabel, GUI_W - 32);
  lv_label_set_long_mode(uiBarLabel, LV_LABEL_LONG_DOT);
  lv_obj_align(uiBarLabel, LV_ALIGN_LEFT_MID, 16, 2);
  lv_label_set_text(uiBarLabel, "Starting...");

  // Toast: messages from commands, just above the alarm bar, on top of everything
  uiToast = uiLabel(lv_layer_top(), &lv_font_montserrat_24, 0xFFFFFF);
  lv_obj_set_style_bg_color(uiToast, lv_color_hex(0x303030), 0);
  lv_obj_set_style_bg_opa(uiToast, LV_OPA_90, 0);
  lv_obj_set_style_radius(uiToast, 10, 0);
  lv_obj_set_style_pad_all(uiToast, 14, 0);
  lv_obj_set_style_max_width(uiToast, GUI_W - 80, 0);
  lv_label_set_long_mode(uiToast, LV_LABEL_LONG_WRAP);
  lv_obj_align(uiToast, LV_ALIGN_BOTTOM_MID, 0, -(GUI_BAR_H + 12));
  uiShow(uiToast, false);

  // Dimming veil over everything, including menus and the toast (see uiDimApply)
  uiDimLayer = uiBox(lv_layer_sys());
  lv_obj_set_size(uiDimLayer, GUI_W, GUI_H);
  lv_obj_set_pos(uiDimLayer, 0, 0);
  lv_obj_set_style_bg_color(uiDimLayer, lv_color_hex(0x000000), 0);
  lv_obj_clear_flag(uiDimLayer, LV_OBJ_FLAG_CLICKABLE);
  uiShow(uiDimLayer, false);

  lv_timer_create(uiTick, GUI_TICK_MS, nullptr);
  lvgl_port_unlock();

  guiReady = true;
  Serial.println("Display: ready");
  guiLcdPrint(Serial);   // RAM left for Wi-Fi, which starts next
  return true;
}

#else   // !WS_ENABLE_GUI

inline bool guiBegin(uint8_t, uint8_t) { return false; }
inline bool guiLcdBounceRowsValid(int) { return false; }
inline void guiLcdPrint(Print&) {}
inline void guiSubmit(const GuiSnapshot&) {}
inline bool guiSubmitLog(const GuiLog&) { return true; }
inline bool guiTakeCommand(char*, size_t) { return false; }

#endif  // WS_ENABLE_GUI
