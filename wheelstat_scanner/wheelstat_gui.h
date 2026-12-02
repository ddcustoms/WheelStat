#pragma once
// WheelStat touchscreen UI: Waveshare ESP32-S3-Touch-LCD-5B (1024x600, landscape),
// LVGL 8.4 + ESP32_Display_Panel 2.x (board config in esp_panel_board_supported_conf.h).
//
// Threads: loop() publishes a GuiSnapshot (plain data, no Strings) with guiSubmit(); an lv_timer
// running in the LVGL task copies it and updates the screen. Touch actions go back to loop() as
// command text (guiTakeCommand -> handleCommand), so the UI never touches the sensor table or
// settings itself and behaves exactly like the serial commands.
//
// Layout: wheels seen from above with the vehicles driving to the left. Columns run left to right:
// car axle 1 (front) .. car spare, then trailer axle 1 .. trailer spare, then tyres not yet placed.
// The top row is the right-hand side, so car front right is top left and trailer rear left is
// bottom right. Columns shrink to fit; when more than GUI_MAX_COLS are needed the vehicles are
// split over pages (< > in the header).
#include "wheelstat_gui_cfg.h"
#include <Arduino.h>

#define WS_GUI_MAX_TYRES 12
#define WS_GUI_TEXT_LEN  48
#define WS_GUI_KEY_LEN   24

// One tyre as the UI sees it. Alarm bit numbers follow the sketch's AlarmBit (checked there).
struct GuiTyre {
  uint8_t  idx;                 // index in the sketch's sensor list (for "ack <idx> ...")
  uint8_t  vehicle;             // 0 none, 1 car, 2 trailer
  uint8_t  pos;                 // 0 none, 1 spare, 2 + (axle - 1) * 2 + (right ? 1 : 0)
  uint8_t  alarms;              // active alarms (AlarmBit mask)
  uint8_t  acked;               // acknowledged alarms
  bool     seen;                // heard at least once
  bool     decoded;             // has a decoded reading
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

struct GuiSnapshot {
  uint32_t seq;
  uint8_t  count;
  bool     monitoring;
  bool     statusWarn;          // show the status text in amber
  uint32_t staleMs;             // a reading older than this is stale
  char     status[48];          // header status, e.g. "Repeater OK"
  GuiTyre  t[WS_GUI_MAX_TYRES];
};

// Alarm names by bit number, same order as AlarmBit in the sketch
static const char* const GUI_ALARM_NAME[8] = {
  "HIGH PRESSURE", "LOW PRESSURE", "FAST PRESSURE LOSS", "HIGH TEMPERATURE",
  "LOW BATTERY", "LOW SIGNAL", "SENSOR ALARM FLAG", "SIGNAL LOST" };
// Words "ack <idx> <word>" understands, same order
static const char* const GUI_ALARM_WORD[8] = {
  "high", "low", "loss", "temp", "batt", "signal", "flag", "lost" };

#if WS_ENABLE_GUI

#include <lvgl.h>
#include "lvgl_v8_port.h"

// ------------------------------------------------------------------
// Look and layout
// ------------------------------------------------------------------
static const uint32_t GUI_COL_BG      = 0xD3D3D3;  // light grey background
static const uint32_t GUI_COL_TILE    = 0xF4F4F4;
static const uint32_t GUI_COL_TILE_AL = 0xFFE0E0;  // alarm highlight
static const uint32_t GUI_COL_HEADER  = 0xBDBDBD;
static const uint32_t GUI_COL_TEXT    = 0x000000;  // normal
static const uint32_t GUI_COL_STALE   = 0xC87800;  // amber, dark enough to read on light grey
static const uint32_t GUI_COL_ALARM   = 0xD00000;  // red
static const uint32_t GUI_COL_BUTTON  = 0x505050;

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
static const uint32_t GUI_TICK_MS    = 250;
static const uint32_t GUI_ACK_WAIT_MS = 5000;  // hide an alarm this long after a tap while loop() catches up

// ------------------------------------------------------------------
// Data exchange with loop()
// ------------------------------------------------------------------
static SemaphoreHandle_t guiSnapMux = nullptr;
static GuiSnapshot guiShared;       // written by loop() (guiSubmit), read by the LVGL timer
static GuiSnapshot guiView;         // the LVGL task's own copy
static portMUX_TYPE guiCmdMux = portMUX_INITIALIZER_UNLOCKED;
static char guiCmd[48];
static bool guiCmdPending = false;
static bool guiReady = false;

// loop(): hand over the latest data (copied; never blocks for long)
void guiSubmit(const GuiSnapshot& s) {
  if (!guiReady) return;
  if (xSemaphoreTake(guiSnapMux, pdMS_TO_TICKS(20)) == pdTRUE) {
    memcpy(&guiShared, &s, sizeof(GuiSnapshot));
    xSemaphoreGive(guiSnapMux);
  }
}

// loop(): a command from a touch action, if any
bool guiTakeCommand(char* out, size_t n) {
  bool got = false;
  portENTER_CRITICAL(&guiCmdMux);
  if (guiCmdPending) {
    strlcpy(out, guiCmd, n);
    guiCmdPending = false;
    got = true;
  }
  portEXIT_CRITICAL(&guiCmdMux);
  return got;
}

static void guiSendCommand(const char* c) {
  portENTER_CRITICAL(&guiCmdMux);
  strlcpy(guiCmd, c, sizeof(guiCmd));   // one slot: a newer tap replaces one loop() has not taken yet
  guiCmdPending = true;
  portEXIT_CRITICAL(&guiCmdMux);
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
static lv_obj_t* uiPrev;
static lv_obj_t* uiNext;
static lv_obj_t* uiPageLabel;
static lv_obj_t* uiStatus;
static lv_obj_t* uiArea;
static lv_obj_t* uiEmpty;
static lv_obj_t* uiBar;
static lv_obj_t* uiBarLabel;

static UiTile   uiTiles[WS_GUI_MAX_TYRES];
static uint8_t  uiTileCount = 0;
static UiCol    uiCols[WS_GUI_MAX_TYRES];
static uint8_t  uiColCount = 0;
static UiPage   uiPages[WS_GUI_MAX_TYRES];
static uint8_t  uiPageCount = 0;
static uint8_t  uiPage = 0;
static uint32_t uiLayoutSig = 0;
static bool     uiNeedRebuild = true;

// Alarm bar: which alarm it shows (tap = acknowledge that one)
static int8_t   uiBarTyre = -1;
static uint8_t  uiBarBit  = 0;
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
static lv_obj_t* popTitle;
static lv_obj_t* popPsi;
static lv_obj_t* popUnit;
static lv_obj_t* popInfo;
static lv_obj_t* popAlarms;
static char      popKey[WS_GUI_KEY_LEN] = {0};

// ------------------------------------------------------------------
// Helpers
// ------------------------------------------------------------------
static uint8_t guiPosAxle(uint8_t p)  { return p >= 2 ? (uint8_t)((p - 2) / 2 + 1) : 0; }
static bool    guiPosRight(uint8_t p) { return p >= 2 && ((p - 2) & 1); }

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

static lv_obj_t* uiButton(lv_obj_t* parent, const char* text, int w, int h, lv_event_cb_t cb) {
  lv_obj_t* b = lv_btn_create(parent);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_bg_color(b, lv_color_hex(GUI_COL_BUTTON), 0);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* l = lv_label_create(b);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
  lv_label_set_text(l, text);
  lv_obj_center(l);
  return b;
}

static void uiAge(char* out, size_t n, uint32_t ageMs) {
  uint32_t s = ageMs / 1000;
  if (s < 120)        snprintf(out, n, "%lu s ago", (unsigned long)s);
  else if (s < 7200)  snprintf(out, n, "%lu min ago", (unsigned long)(s / 60));
  else                snprintf(out, n, "%lu h ago", (unsigned long)(s / 3600));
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

// ------------------------------------------------------------------
// Close-up window
// ------------------------------------------------------------------
static void uiPopClose(lv_event_t* e) {
  (void)e;
  if (popOverlay) lv_obj_add_flag(popOverlay, LV_OBJ_FLAG_HIDDEN);
  popKey[0] = 0;
}

static void uiPopCreate() {
  // The overlay stops taps reaching the tyres but leaves the alarm bar usable
  popOverlay = uiBox(lv_scr_act());
  lv_obj_set_pos(popOverlay, 0, 0);
  lv_obj_set_size(popOverlay, GUI_W, GUI_H - GUI_BAR_H);
  lv_obj_set_style_bg_color(popOverlay, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(popOverlay, LV_OPA_40, 0);
  lv_obj_add_flag(popOverlay, LV_OBJ_FLAG_CLICKABLE);

  popPanel = uiBox(popOverlay);
  lv_obj_set_size(popPanel, 800, 500);
  lv_obj_align(popPanel, LV_ALIGN_CENTER, 0, 0);
  lv_obj_set_style_bg_color(popPanel, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_bg_opa(popPanel, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(popPanel, 12, 0);
  lv_obj_set_style_border_width(popPanel, 4, 0);
  lv_obj_set_style_pad_all(popPanel, 20, 0);

  popTitle = uiLabel(popPanel, &lv_font_montserrat_28, GUI_COL_TEXT);
  lv_obj_set_width(popTitle, 580);
  lv_label_set_long_mode(popTitle, LV_LABEL_LONG_DOT);
  lv_obj_align(popTitle, LV_ALIGN_TOP_LEFT, 0, 6);

  lv_obj_t* closeBtn = uiButton(popPanel, "Close", 150, 56, uiPopClose);
  lv_obj_align(closeBtn, LV_ALIGN_TOP_RIGHT, 0, 0);

  popPsi = uiLabel(popPanel, &lv_font_montserrat_48, GUI_COL_TEXT);
  lv_obj_align(popPsi, LV_ALIGN_TOP_LEFT, 0, 70);
  popUnit = uiLabel(popPanel, &lv_font_montserrat_28, GUI_COL_TEXT);
  lv_obj_align_to(popUnit, popPsi, LV_ALIGN_OUT_RIGHT_BOTTOM, 16, -6);

  popInfo = uiLabel(popPanel, &lv_font_montserrat_20, GUI_COL_TEXT);
  lv_obj_set_width(popInfo, 756);
  lv_obj_align(popInfo, LV_ALIGN_TOP_LEFT, 0, 140);

  popAlarms = uiLabel(popPanel, &lv_font_montserrat_20, GUI_COL_ALARM);
  lv_obj_set_width(popAlarms, 756);
  lv_label_set_long_mode(popAlarms, LV_LABEL_LONG_WRAP);
  lv_obj_align(popAlarms, LV_ALIGN_TOP_LEFT, 0, 300);
}

static void uiPopUpdate(uint32_t now) {
  if (!popOverlay || popKey[0] == 0) return;
  int i = uiFindTyre(popKey);
  if (i < 0) { uiPopClose(nullptr); return; }
  const GuiTyre& t = guiView.t[i];
  int st = uiTyreState(t, now);
  uint32_t col = uiStateColor(st);
  char buf[512];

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
  if (t.decoded) uiCat(buf, sizeof(buf), n, "Temperature:  %d C\n", t.tempC);
  else           uiCat(buf, sizeof(buf), n, "Temperature:  -\n");
  uiCat(buf, sizeof(buf), n, "Battery:  %s\n", batt);
  if (t.seen) uiCat(buf, sizeof(buf), n, "Signal:  %d dBm\n", t.rssi);
  else        uiCat(buf, sizeof(buf), n, "Signal:  -\n");
  uiCat(buf, sizeof(buf), n, "Last heard:  %s%s  (%s)\n", age,
        (t.seen && uiStale(t, now)) ? " - STALE" : "", t.via);
  uiCat(buf, sizeof(buf), n, "Sensor:  %s  %s", t.family, t.key);
  uiSetText(popInfo, buf);

  // Full alarm text, newest first ("(since 2 min ago)" reads oddly, so "raised 2 min ago")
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
  lv_obj_clear_flag(popOverlay, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(popOverlay);
  uiPopUpdate(millis());
}

// ------------------------------------------------------------------
// Layout: columns, pages, tiles
// ------------------------------------------------------------------
static uint32_t uiCalcSig() {
  uint32_t h = 2166136261u;   // FNV-1a over what decides the layout
  auto mix = [&h](uint8_t b) { h = (h ^ b) * 16777619u; };
  mix(guiView.count);
  for (uint8_t i = 0; i < guiView.count; i++) {
    const GuiTyre& t = guiView.t[i];
    mix(t.vehicle);
    mix(t.pos);
    for (const char* c = t.key; *c; c++) mix((uint8_t)*c);
  }
  return h;
}

static void uiAddCol(uint8_t group, int8_t top, int8_t bottom, int8_t mid) {
  if (uiColCount >= WS_GUI_MAX_TYRES) return;
  uiCols[uiColCount++] = { group, top, bottom, mid };
}

static void uiBuildColumns() {
  bool placed[WS_GUI_MAX_TYRES] = {false};
  uiColCount = 0;
  static const uint8_t GROUPS[] = { 1, 2, 0 };   // car, trailer, not assigned
  for (uint8_t g : GROUPS) {
    if (g != 0) {
      for (uint8_t axle = 1; axle <= 4; axle++) {      // axle columns, front first
        int8_t top = -1, bottom = -1;
        for (uint8_t i = 0; i < guiView.count; i++) {
          const GuiTyre& t = guiView.t[i];
          if (placed[i] || t.vehicle != g || guiPosAxle(t.pos) != axle) continue;
          if (guiPosRight(t.pos) && top < 0)    { top = i;    placed[i] = true; }
          if (!guiPosRight(t.pos) && bottom < 0 && !placed[i]) { bottom = i; placed[i] = true; }
        }
        if (top >= 0 || bottom >= 0) uiAddCol(g, top, bottom, -1);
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

static const char* uiGroupName(uint8_t g) {
  return g == 1 ? "CAR" : (g == 2 ? "CARAVAN" : "NOT PLACED YET");
}

static void uiRebuild() {
  uiNeedRebuild = false;
  lv_obj_clean(uiArea);
  uiTileCount = 0;

  if (guiView.count == 0) {
    lv_obj_clear_flag(uiEmpty, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(uiPrev, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(uiNext, LV_OBJ_FLAG_HIDDEN);
    uiSetText(uiPageLabel, "");
    return;
  }
  lv_obj_add_flag(uiEmpty, LV_OBJ_FLAG_HIDDEN);

  bool paged = uiPageCount > 1;
  if (paged) { lv_obj_clear_flag(uiPrev, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(uiNext, LV_OBJ_FLAG_HIDDEN); }
  else       { lv_obj_add_flag(uiPrev, LV_OBJ_FLAG_HIDDEN);   lv_obj_add_flag(uiNext, LV_OBJ_FLAG_HIDDEN); }
  char buf[24];
  if (paged) snprintf(buf, sizeof(buf), "Page %u of %u", (unsigned)(uiPage + 1), (unsigned)uiPageCount);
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
      lv_label_set_text(gl, uiGroupName(col.group));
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
// Alarm bar
// ------------------------------------------------------------------
static void uiBarClicked(lv_event_t* e) {
  (void)e;
  if (uiBarTyre < 0 || uiBarTyre >= guiView.count || !uiBarBit) return;
  const GuiTyre& t = guiView.t[uiBarTyre];
  char c[48];
  snprintf(c, sizeof(c), "ack %u %s", (unsigned)t.idx, GUI_ALARM_WORD[uiBitIndex(uiBarBit)]);
  guiSendCommand(c);
  // Hide it straight away; loop() confirms within a scan window or two
  int slot = -1;
  for (uint8_t k = 0; k < WS_GUI_MAX_TYRES; k++) if (uiPendMask[k] && strcmp(uiPendKey[k], t.key) == 0) slot = k;
  for (uint8_t k = 0; k < WS_GUI_MAX_TYRES && slot < 0; k++) if (!uiPendMask[k]) slot = k;
  if (slot >= 0) {
    strlcpy(uiPendKey[slot], t.key, WS_GUI_KEY_LEN);
    uiPendMask[slot] |= uiBarBit;
    uiPendAt[slot] = millis();
  }
}

static void uiBarUpdate(uint32_t now) {
  // Newest alarm not yet acknowledged
  int best = -1;
  uint8_t bestBit = 0;
  uint32_t bestAt = 0;
  int open = 0, active = 0;
  for (uint8_t i = 0; i < guiView.count; i++) {
    const GuiTyre& t = guiView.t[i];
    for (uint8_t b = 0; b < 8; b++) if (t.alarms & (1 << b)) active++;
    uint8_t m = uiOpenAlarms(t);
    for (uint8_t b = 0; b < 8; b++) {
      if (!(m & (1 << b))) continue;
      open++;
      if (best < 0 || (int32_t)(t.alarmAt[b] - bestAt) > 0) { best = i; bestBit = (uint8_t)(1 << b); bestAt = t.alarmAt[b]; }
    }
  }
  uiBarTyre = (int8_t)best;
  uiBarBit  = bestBit;

  char buf[200];
  uint32_t col = GUI_COL_TEXT;
  if (best >= 0) {
    const GuiTyre& t = guiView.t[best];
    uint8_t b = uiBitIndex(bestBit);
    if (open > 1) snprintf(buf, sizeof(buf), "%s: %s - %s   (+%d more, tap to acknowledge)", t.title, GUI_ALARM_NAME[b], t.alarmText[b], open - 1);
    else          snprintf(buf, sizeof(buf), "%s: %s - %s   (tap to acknowledge)", t.title, GUI_ALARM_NAME[b], t.alarmText[b]);
    col = GUI_COL_ALARM;
  } else if (!guiView.monitoring) {
    strlcpy(buf, "Monitoring is OFF - alarms are not being checked", sizeof(buf));
    col = GUI_COL_STALE;
  } else if (active) {
    snprintf(buf, sizeof(buf), "No new alarms   (%d acknowledged, still active)", active);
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
// Periodic update (LVGL task)
// ------------------------------------------------------------------
static void uiTick(lv_timer_t* tm) {
  (void)tm;
  uint32_t now = millis();
  bool fresh = false;
  if (xSemaphoreTake(guiSnapMux, 0) == pdTRUE) {
    if (guiShared.seq != guiView.seq) { memcpy(&guiView, &guiShared, sizeof(GuiSnapshot)); fresh = true; }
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

    uiSetText(uiStatus, guiView.status);
    lv_obj_set_style_text_color(uiStatus, lv_color_hex(guiView.statusWarn ? GUI_COL_STALE : GUI_COL_TEXT), 0);
  } else if (uiNeedRebuild) {
    uiRebuild();
  }

  for (uint8_t k = 0; k < uiTileCount; k++) uiTileUpdate(uiTiles[k], now);
  uiBarUpdate(now);
  uiPopUpdate(now);
}

// ------------------------------------------------------------------
// Start-up (from setup(), before BLE)
// ------------------------------------------------------------------
static esp_panel::board::Board* guiBoard = nullptr;

bool guiBegin() {
  guiSnapMux = xSemaphoreCreateMutex();
  memset(&guiShared, 0, sizeof(guiShared));
  memset(&guiView, 0, sizeof(guiView));

  guiBoard = new esp_panel::board::Board();
  if (!guiBoard->init())  { Serial.println("Display: board init failed - running without the touchscreen"); return false; }
  if (!guiBoard->begin()) { Serial.println("Display: board start failed - running without the touchscreen"); return false; }
  if (!lvgl_port_init(guiBoard->getLCD(), guiBoard->getTouch())) {
    Serial.println("Display: LVGL start failed - running without the touchscreen");
    return false;
  }

  lvgl_port_lock(-1);
  lv_obj_t* scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_hex(GUI_COL_BG), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  // Header: name, page buttons (only when paged), status
  lv_obj_t* hdr = uiBox(scr);
  lv_obj_set_size(hdr, GUI_W, GUI_HEADER_H);
  lv_obj_set_pos(hdr, 0, 0);
  lv_obj_set_style_bg_color(hdr, lv_color_hex(GUI_COL_HEADER), 0);
  lv_obj_set_style_bg_opa(hdr, LV_OPA_COVER, 0);
  uiTitle = uiLabel(hdr, &lv_font_montserrat_28, GUI_COL_TEXT);
  lv_label_set_text(uiTitle, "WheelStat");
  lv_obj_align(uiTitle, LV_ALIGN_LEFT_MID, 14, 0);
  uiPrev = uiButton(hdr, LV_SYMBOL_LEFT, 70, 42, uiPageButton);
  lv_obj_align(uiPrev, LV_ALIGN_CENTER, -150, 0);
  uiNext = uiButton(hdr, LV_SYMBOL_RIGHT, 70, 42, uiPageButton);
  lv_obj_align(uiNext, LV_ALIGN_CENTER, 150, 0);
  uiPageLabel = uiLabel(hdr, &lv_font_montserrat_24, GUI_COL_TEXT);
  lv_obj_align(uiPageLabel, LV_ALIGN_CENTER, 0, 0);
  lv_obj_set_width(uiPageLabel, 200);
  lv_obj_set_style_text_align(uiPageLabel, LV_TEXT_ALIGN_CENTER, 0);
  uiStatus = uiLabel(hdr, &lv_font_montserrat_20, GUI_COL_TEXT);
  lv_obj_set_width(uiStatus, 300);
  lv_obj_set_style_text_align(uiStatus, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_align(uiStatus, LV_ALIGN_RIGHT_MID, -14, 0);
  lv_obj_add_flag(uiPrev, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(uiNext, LV_OBJ_FLAG_HIDDEN);

  // Tyre area
  uiArea = uiBox(scr);
  lv_obj_set_pos(uiArea, GUI_MARGIN, GUI_HEADER_H + GUI_MARGIN);
  lv_obj_set_size(uiArea, GUI_W - 2 * GUI_MARGIN, GUI_H - GUI_HEADER_H - GUI_BAR_H - 2 * GUI_MARGIN);
  uiEmpty = uiLabel(scr, &lv_font_montserrat_24, GUI_COL_TEXT);
  lv_obj_set_style_text_align(uiEmpty, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(uiEmpty, "No tyres set up yet.\n\nOver serial:  scan,  add <idx>,\nassign <idx> car|trailer,  pos <idx> 1R");
  lv_obj_align(uiEmpty, LV_ALIGN_CENTER, 0, -10);

  // Alarm bar along the bottom: tap to acknowledge the alarm shown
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

  lv_timer_create(uiTick, GUI_TICK_MS, nullptr);
  lvgl_port_unlock();

  guiReady = true;
  Serial.println("Display: ready");
  return true;
}

#else   // !WS_ENABLE_GUI

inline bool guiBegin() { return false; }
inline void guiSubmit(const GuiSnapshot&) {}
inline bool guiTakeCommand(char*, size_t) { return false; }

#endif  // WS_ENABLE_GUI
