#pragma once
// WheelStat touchscreen: menu tabs, scan results, the wheel picture for placing a sensor and the
// setup wizard. Included by wheelstat_gui.h (inside WS_ENABLE_GUI, after its helpers); runs in
// the LVGL task only. Everything it changes goes to loop() as serial command text.

enum { MN_TAB_DISPLAY = 0, MN_TAB_RFUNIT, MN_TAB_RPT, MN_TAB_SENSORS, MN_TAB_LIMITS, MN_TAB_LOG };

static const char* MN_RADIO_MAP[] = { "BLE", "433 MHz", "Both", "" };
static const char* const MN_RADIO_WORD[3] = { "ble", "433", "both" };
static const char* MN_RPT_MAP[]   = { "Off", "Auto", "On", "" };
static const char* const MN_RPT_WORD[3] = { "off", "auto", "on" };
static const char* MN_DIM_MAP[]   = { "80 %", "60 %", "40 %", "25 %", "" };
static const uint8_t MN_DIM_PCT[4] = { 80, 60, 40, 25 };

static const char* const MN_LIM_NAME[7] = { "High pressure", "Low pressure", "Fast pressure loss",
                                            "High temperature", "Low battery", "Low signal", "Sensor lost after" };
static const char* const MN_LIM_UNIT[7] = { "psi", "psi", "psi/min", "C", "V", "dBm", "s" };
static const float   MN_LIM_STEP[7] = { 1.0f, 1.0f, 0.5f, 5.0f, 0.1f, 5.0f, 30.0f };
static const float   MN_LIM_MIN[7]  = { 5.0f, 0.0f, 0.5f, 20.0f, 1.0f, -120.0f, 30.0f };
static const float   MN_LIM_MAX[7]  = { 150.0f, 120.0f, 30.0f, 150.0f, 4.0f, -30.0f, 3600.0f };
static const uint8_t MN_LIM_DEC[7]  = { 1, 1, 1, 0, 1, 0, 0 };

static const char* uiRadioText(uint8_t mode, bool on, bool ok, uint8_t bit) {
  if (!(mode & bit)) return "off";
  (void)on;
  return ok ? "OK" : (bit == 1 ? "FAULT" : "NOT RUNNING");
}

// ------------------------------------------------------------------
// Repeaters heard on the air, with a Pair button each (menu and wizard)
// ------------------------------------------------------------------
static uint32_t uiRptListSig() {
  uint32_t h = 2166136261u;
  auto mix = [&h](uint8_t b) { h = (h ^ b) * 16777619u; };
  mix(guiView.rptCount);
  mix(guiView.rptPaired);
  for (uint8_t i = 0; i < guiView.rptCount; i++) {
    const GuiRpt& r = guiView.rptList[i];
    for (const char* c = r.mac; *c; c++) mix((uint8_t)*c);
    for (const char* c = r.name; *c; c++) mix((uint8_t)*c);
    mix(r.paired);
  }
  return h;
}

static void uiRptPairClicked(lv_event_t* e) {
  unsigned slot = (unsigned)(uintptr_t)lv_event_get_user_data(e);
  guiSendf("repeater add %u", slot);
}

static void uiRptListBuild(lv_obj_t* list) {
  lv_obj_clean(list);
  if (guiView.rptCount == 0) {
    lv_obj_t* l = uiLabel(list, &lv_font_montserrat_20, GUI_COL_DIM);
    lv_label_set_text(l, "No repeater heard yet. Turn it on, wait a few seconds, then tap Search.");
    return;
  }
  for (uint8_t i = 0; i < guiView.rptCount; i++) {
    const GuiRpt& r = guiView.rptList[i];
    char t[80], s[80];
    snprintf(t, sizeof(t), "%s", r.name[0] ? r.name : "(unnamed repeater)");
    snprintf(s, sizeof(s), "%s   %d dBm", r.mac, r.rssi);   // no age: the row is only rebuilt when the list changes
    lv_obj_t* row = uiRow(list, t, s);
    if (r.paired) {
      lv_obj_t* l = uiLabel(row, &lv_font_montserrat_24, 0x1E8E3E);
      lv_label_set_text(l, LV_SYMBOL_OK " Paired");
    } else {
      uiButton(row, "Pair", 140, 56, uiRptPairClicked, (void*)(uintptr_t)r.slot);
    }
  }
}

// ------------------------------------------------------------------
// Wheel picture: tap the wheel a sensor is on
// ------------------------------------------------------------------
static lv_obj_t* asOverlay = nullptr;
static lv_obj_t* asTitle;
static lv_obj_t* asSub;
static lv_obj_t* asPic;
static lv_obj_t* asRemove;
static char      asKey[WS_GUI_KEY_LEN] = {0};
static char      asDesc[120];
static uint32_t  asSig = 0;

static const int AS_PIC_W = 900;
static const int AS_PIC_H = 300;

static void asCloseNow() {
  if (asOverlay) uiShow(asOverlay, false);
  asKey[0] = 0;
}
static void asClose(lv_event_t* e) { (void)e; asCloseNow(); }

static void asWheelClicked(lv_event_t* e) {
  uint32_t u = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
  uint8_t veh = (uint8_t)(u >> 8), pos = (uint8_t)(u & 0xFF);
  char code[8];
  uiPosCode(pos, code, sizeof(code));
  guiSendf("place %s %s %s", asKey, veh == 2 ? "trailer" : "car", code);
  asCloseNow();
}

static void asNoneClicked(lv_event_t* e) {
  (void)e;
  guiSendf("place %s none", asKey);
  asCloseNow();
}

static void asRemoveClicked(lv_event_t* e) {
  (void)e;
  char text[160], cmd[WS_GUI_CMD_LEN];
  int i = uiFindTyre(asKey);
  snprintf(text, sizeof(text), "Remove %s (%s)?\nIt will no longer be monitored.", i >= 0 ? guiView.t[i].title : "this sensor", asKey);
  snprintf(cmd, sizeof(cmd), "remove %s", asKey);
  uiConfirm(text, "Remove", cmd, asCloseNow);
}

static void asBody(int x, int y, int w, int h, int radius, const char* name) {
  lv_obj_t* b = uiBox(asPic);
  lv_obj_set_pos(b, x, y);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_bg_color(b, lv_color_hex(GUI_COL_BODY), 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(b, radius, 0);
  lv_obj_t* l = uiLabel(asPic, &lv_font_montserrat_20, GUI_COL_TEXT);
  lv_label_set_text(l, name);
  lv_obj_set_pos(l, x + 8, 8);
}

// One wheel: green = this sensor, amber = another sensor (it moves off when tapped), dark = free
static void asWheel(uint8_t veh, uint8_t pos, int cx, int cy, int w = 120, int h = 60) {
  const char* occ = nullptr;
  bool mine = false;
  for (uint8_t i = 0; i < guiView.count; i++) {
    const GuiTyre& t = guiView.t[i];
    if (t.vehicle != veh || t.pos != pos) continue;
    if (strcmp(t.key, asKey) == 0) mine = true;
    else if (!occ) occ = t.label;
  }
  lv_obj_t* b = lv_btn_create(asPic);
  lv_obj_set_size(b, w, h);
  lv_obj_set_pos(b, cx - w / 2, cy - h / 2);
  lv_obj_set_style_radius(b, 12, 0);
  lv_obj_set_style_pad_all(b, 2, 0);
  uint32_t bg = mine ? GUI_COL_ON : (occ ? 0xF2B33D : 0x202020);
  lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
  lv_obj_add_event_cb(b, asWheelClicked, LV_EVENT_CLICKED, (void*)(uintptr_t)(((uint32_t)veh << 8) | pos));
  char code[8], txt[48];
  uiPosCode(pos, code, sizeof(code));
  if (pos == 1) strlcpy(code, "Spare", sizeof(code));
  else if (guiPosCenter(pos)) strlcpy(code, guiPosAxle(pos) == 1 ? "Front" : "Rear", sizeof(code));
  snprintf(txt, sizeof(txt), "%s\n%s", code, mine ? "this one" : (occ ? occ : "free"));
  lv_obj_t* l = uiLabel(b, &lv_font_montserrat_16, (mine || occ) ? GUI_COL_TEXT : 0xFFFFFF);
  lv_obj_set_width(l, w - 6);
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(l, txt);
  lv_obj_center(l);
}

static void asBuildPic() {
  lv_obj_clean(asPic);
  asSig = uiLayoutSig;
  uint8_t vt = guiView.vehType ? guiView.vehType : (uint8_t)VT_CAR_TRAILER;
  bool spares = guiView.vehType ? guiView.spares : true;
  uint8_t ax = guiView.trailerAxles;
  if (ax < 1) ax = 2;
  if (ax > 3) ax = 3;
  const int cy = 150, top = 85, bot = 215;    // body from top to bot; wheels sit on its edges

  if (vt == VT_BIKE) {
    asBody(270, 132, 360, 36, 18, "BIKE");
    asWheel(1, guiPosMakeCenter(1), 190, cy);
    asWheel(1, guiPosMakeCenter(2), 710, cy);
  } else if (vt == VT_CAR) {
    asBody(220, top, 460, bot - top, 36, "CAR");
    asWheel(1, guiPosMake(1, true), 310, top);
    asWheel(1, guiPosMake(1, false), 310, bot);
    asWheel(1, guiPosMake(2, true), 590, top);
    asWheel(1, guiPosMake(2, false), 590, bot);
    if (spares) asWheel(1, 1, 450, cy);
  } else {
    asBody(10, top, 380, bot - top, 36, "CAR");
    asWheel(1, guiPosMake(1, true), 100, top);
    asWheel(1, guiPosMake(1, false), 100, bot);
    asWheel(1, guiPosMake(2, true), 300, top);
    asWheel(1, guiPosMake(2, false), 300, bot);
    if (spares) asWheel(1, 1, 200, cy);
    lv_obj_t* bar = uiBox(asPic);                    // drawbar
    lv_obj_set_pos(bar, 390, cy - 5);
    lv_obj_set_size(bar, 100, 10);
    lv_obj_set_style_bg_color(bar, lv_color_hex(GUI_COL_BODY), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    asBody(490, top, 400, bot - top, 12, "TRAILER");
    static const int X1[1] = { 740 }, X2[2] = { 690, 815 }, X3[3] = { 625, 740, 845 };
    const int* xs = ax == 1 ? X1 : (ax == 2 ? X2 : X3);
    int w = ax == 3 ? 110 : 120;
    for (uint8_t a = 1; a <= ax; a++) {
      asWheel(2, guiPosMake(a, true), xs[a - 1], top, w);
      asWheel(2, guiPosMake(a, false), xs[a - 1], bot, w);
    }
    if (spares) asWheel(2, 1, 560, cy, 110);
  }
  lv_obj_t* f = uiLabel(asPic, &lv_font_montserrat_20, GUI_COL_DIM);
  lv_label_set_text(f, LV_SYMBOL_LEFT " Front");
  lv_obj_set_pos(f, 4, AS_PIC_H - 28);
}

static void asOpen(const char* key, const char* desc) {
  if (!asOverlay) {
    asOverlay = uiBox(lv_scr_act());
    lv_obj_set_size(asOverlay, GUI_W, GUI_OVL_H);
    lv_obj_set_style_bg_color(asOverlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(asOverlay, LV_OPA_40, 0);
    lv_obj_add_flag(asOverlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t* p = uiBox(asOverlay);
    lv_obj_set_size(p, 980, 520);
    lv_obj_center(p);
    lv_obj_set_style_bg_color(p, lv_color_hex(GUI_COL_PANEL), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, 12, 0);
    lv_obj_set_style_pad_all(p, 16, 0);
    asTitle = uiLabel(p, &lv_font_montserrat_28, GUI_COL_TEXT);
    lv_label_set_text(asTitle, "Which wheel is this sensor on?");
    lv_obj_set_pos(asTitle, 0, 0);
    asSub = uiLabel(p, &lv_font_montserrat_16, GUI_COL_DIM);
    lv_obj_set_width(asSub, 948);
    lv_label_set_long_mode(asSub, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(asSub, 0, 38);
    asPic = uiBox(p);
    lv_obj_set_size(asPic, AS_PIC_W, AS_PIC_H);
    lv_obj_set_pos(asPic, 24, 92);
    lv_obj_t* none = uiButton(p, "Not on a wheel", 230, 60, asNoneClicked);
    lv_obj_align(none, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    asRemove = uiButton(p, LV_SYMBOL_TRASH " Remove sensor", 270, 60, asRemoveClicked);
    lv_obj_set_style_bg_color(asRemove, lv_color_hex(GUI_COL_ALARM), 0);
    lv_obj_align(asRemove, LV_ALIGN_BOTTOM_LEFT, 246, 0);
    lv_obj_t* cancel = uiButton(p, "Cancel", 170, 60, asClose);
    lv_obj_align(cancel, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
  }
  strlcpy(asKey, key, sizeof(asKey));
  snprintf(asDesc, sizeof(asDesc), "%s\nTap the wheel it is fitted to. A wheel already in use (amber) moves its old sensor to 'not placed'.", desc);
  uiSetText(asSub, asDesc);
  uiShow(asRemove, uiFindTyre(asKey) >= 0);
  asBuildPic();
  uiShow(asOverlay, true);
  lv_obj_move_foreground(asOverlay);
}

static void asUpdate(bool fresh) {
  if (!asOverlay || !asKey[0] || lv_obj_has_flag(asOverlay, LV_OBJ_FLAG_HIDDEN)) return;
  if (fresh && asSig != uiLayoutSig) {
    asBuildPic();
    uiShow(asRemove, uiFindTyre(asKey) >= 0);
  }
}

// ------------------------------------------------------------------
// Scan results
// ------------------------------------------------------------------
static lv_obj_t* scOverlay = nullptr;
static lv_obj_t* scInfo;
static lv_obj_t* scList;
static lv_obj_t* scAgain;
static lv_obj_t* scAllSw;
static bool      scBusy = false;
static uint32_t  scStartMs = 0, scStartSeq = 0, scShownSig = 0;
static uint32_t  scHoldFilter = 0;

static void scClose(lv_event_t* e) { (void)e; uiShow(scOverlay, false); }

static void scStart() {
  guiSendf("scan %u", (unsigned)GUI_SCAN_SEC);
  scBusy = true;
  scStartMs = millis();
  scStartSeq = guiView.foundSeq;
  lv_obj_clean(scList);
  scShownSig = 0;
}

static void scAgainClicked(lv_event_t* e) { (void)e; if (!scBusy) scStart(); }

static void scAllChanged(lv_event_t* e) {
  guiSendf("filter %s", uiSwitchOn(e) ? "off" : "on");   // "show all" = filter off
  scHoldFilter = millis() + GUI_HOLD_MS;
}

static void scRowClicked(lv_event_t* e) {
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  if (i < 0 || i >= guiView.foundCount) return;
  const GuiFound& f = guiView.found[i];
  char d[120];
  snprintf(d, sizeof(d), "%s  %s   %s   %s%s%s", f.radio, f.key, f.family, f.name[0] ? "\"" : "", f.name, f.name[0] ? "\"" : "");
  asOpen(f.key, d);
}

static void scBuildList() {
  lv_obj_clean(scList);
  scShownSig = guiView.foundSeq ^ uiLayoutSig;
  for (uint8_t i = 0; i < guiView.foundCount; i++) {
    const GuiFound& f = guiView.found[i];
    char t[64], s[120];
    if (f.sensor >= 0 && f.sensor < guiView.count) snprintf(t, sizeof(t), "%s", guiView.t[f.sensor].title);
    else if (f.tpms) snprintf(t, sizeof(t), "New TPMS sensor%s%s", f.name[0] ? " - " : "", f.name);
    else snprintf(t, sizeof(t), "%s", f.name[0] ? f.name : "Unknown device");
    snprintf(s, sizeof(s), "%s via %s    %s    %d dBm    %s", f.radio, f.via, f.key, f.rssi, f.family);
    lv_obj_t* row = uiRow(scList, t, s);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, scRowClicked, LV_EVENT_CLICKED, (void*)(intptr_t)i);
    lv_obj_t* tag = uiLabel(row, &lv_font_montserrat_20, f.sensor >= 0 ? 0x1E8E3E : (f.tpms ? GUI_COL_ALARM : GUI_COL_DIM));
    lv_label_set_text(tag, f.sensor >= 0 ? "In use " LV_SYMBOL_RIGHT : (f.tpms ? "NEW " LV_SYMBOL_RIGHT : LV_SYMBOL_RIGHT));
  }
}

static void scOpen(bool start) {
  if (!scOverlay) {
    scOverlay = uiOverlay("Find sensors", nullptr, scClose);
    lv_obj_t* top = uiBox(scOverlay);
    lv_obj_set_size(top, GUI_W - 24, 70);
    lv_obj_set_pos(top, 12, GUI_HEADER_H + 16);
    scInfo = uiLabel(top, &lv_font_montserrat_20, GUI_COL_TEXT);
    lv_obj_set_width(scInfo, 520);
    lv_label_set_long_mode(scInfo, LV_LABEL_LONG_WRAP);
    lv_obj_align(scInfo, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t* allL = uiLabel(top, &lv_font_montserrat_16, GUI_COL_TEXT);
    lv_label_set_text(allL, "Show every\nBLE device");
    lv_obj_align(allL, LV_ALIGN_RIGHT_MID, -330, 0);
    scAllSw = uiSwitch(top, scAllChanged);
    lv_obj_align(scAllSw, LV_ALIGN_RIGHT_MID, -224, 0);
    scAgain = uiButton(top, LV_SYMBOL_REFRESH " Scan", 200, 60, scAgainClicked);
    lv_obj_align(scAgain, LV_ALIGN_RIGHT_MID, 0, 0);
    scList = lv_obj_create(scOverlay);
    lv_obj_set_size(scList, GUI_W - 24, GUI_OVL_H - (GUI_HEADER_H + 96));
    lv_obj_set_pos(scList, 12, GUI_HEADER_H + 92);
    lv_obj_set_style_bg_opa(scList, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(scList, 0, 0);
    lv_obj_set_style_pad_all(scList, 0, 0);
    lv_obj_set_style_pad_row(scList, 8, 0);
    lv_obj_set_flex_flow(scList, LV_FLEX_FLOW_COLUMN);
  }
  uiShow(scOverlay, true);
  lv_obj_move_foreground(scOverlay);
  if (start && !scBusy) scStart();
  else scShownSig = 0;
}

static void scUpdate(uint32_t now, bool fresh) {
  if (!scOverlay || lv_obj_has_flag(scOverlay, LV_OBJ_FLAG_HIDDEN)) return;
  char buf[160];
  if (scBusy) {
    if (guiView.foundSeq != scStartSeq) scBusy = false;
    else if (now - scStartMs > (GUI_SCAN_SEC + 25) * 1000) {
      scBusy = false;
      uiSetText(scInfo, "The scan did not finish - tap Scan to try again.");
    }
  }
  if (scBusy) {
    uint32_t el = (now - scStartMs) / 1000;
    unsigned left = el < GUI_SCAN_SEC ? (unsigned)(GUI_SCAN_SEC - el) : 0;
    if (left) snprintf(buf, sizeof(buf), "Scanning... %u s left. Sensors that sleep wake up when the tyre pressure changes or the wheel turns.", left);
    else      snprintf(buf, sizeof(buf), "Finishing the scan...");
    uiSetText(scInfo, buf);
  } else if (fresh || scShownSig == 0) {
    if (scShownSig != (guiView.foundSeq ^ uiLayoutSig)) scBuildList();
    if (guiView.foundSeq == 0) snprintf(buf, sizeof(buf), "Tap Scan to listen for sensors for %u s.", (unsigned)GUI_SCAN_SEC);
    else if (guiView.foundCount == 0) snprintf(buf, sizeof(buf), "Nothing found. Check the radios (RF unit tab) and that the sensors are awake, then scan again.");
    else if (guiView.foundTotal > guiView.foundCount)
      snprintf(buf, sizeof(buf), "Found %u (showing the first %u). Tap one to choose its wheel.", guiView.foundTotal, guiView.foundCount);
    else snprintf(buf, sizeof(buf), "Found %u. Tap one to choose its wheel.", guiView.foundCount);
    uiSetText(scInfo, buf);
  }
  uiButtonText(scAgain, scBusy ? "Scanning" : LV_SYMBOL_REFRESH " Scan");
  if (!uiHeld(scHoldFilter, now)) uiSwitchSet(scAllSw, !guiView.filterOn);
}

// ------------------------------------------------------------------
// Setup wizard (first boot, or "wizard" / Menu > Display > Setup wizard)
// ------------------------------------------------------------------
static lv_obj_t* wzOverlay = nullptr;
static lv_obj_t* wzBody;
static lv_obj_t* wzBack;
static lv_obj_t* wzNext;
static lv_obj_t* wzStepLbl;
static lv_obj_t* wzSkip;
static lv_obj_t* wzRptList = nullptr;
static lv_obj_t* wzRptInfo = nullptr;
static uint32_t  wzRptSig = 0;
static uint8_t   wzStep = 0;
static uint8_t   wzType = VT_CAR_TRAILER, wzAxles = 2, wzRadio = 1, wzRptRadio = 1;
static bool      wzSpares = true, wzRpt = false, wzLimits = true;
static bool      wzStartChecked = false;
static uint8_t   wzSeenReq = 0;
static const uint8_t WZ_STEPS = 4;   // steps with Back/Next; step 4 is the "scan now?" question

static const char* WZ_AXLE_MAP[] = { "1 axle", "2 axles", "3 axles", "" };
static const char* WZ_YESNO_MAP[] = { "No", "Yes", "" };

static void wzBuild();

static void wzCloseNow() { if (wzOverlay) uiShow(wzOverlay, false); wzRptList = nullptr; wzRptInfo = nullptr; }

static const char* wzTypeWord(uint8_t t) {
  return t == VT_BIKE ? "bike" : (t == VT_CAR ? "car" : "car+trailer");
}

// The repeater is only used with a trailer: a car or bike set-up leaves its setting (and pairing) alone
static bool wzUsesRpt() { return wzType == VT_CAR_TRAILER && wzRpt; }

// Saves the choices: each line is an ordinary serial command
static void wzApply() {
  if (wzType == VT_CAR_TRAILER) guiSendf("vehicle %s %u %s", wzTypeWord(wzType), (unsigned)wzAxles, wzSpares ? "spare" : "nospare");
  else                          guiSendf("vehicle %s %s", wzTypeWord(wzType), (wzSpares && wzType != VT_BIKE) ? "spare" : "nospare");
  if (wzType == VT_CAR_TRAILER) guiSendf("repeater %s", wzRpt ? "auto" : "off");
  guiSendf("radio %s", MN_RADIO_WORD[(wzRadio - 1) % 3]);
  guiSendCommand("filter on");
  if (wzLimits) guiSendCommand("limit default");
  if (guiView.count) guiSendCommand("monitor on");
  if (wzUsesRpt() && guiView.rptPaired) guiSendf("rpt radio %s", MN_RADIO_WORD[(wzRptRadio - 1) % 3]);
}

static void wzSkipClicked(lv_event_t* e) {
  (void)e;
  // Not set up before: save the vehicle type alone so the wizard does not come back every start
  if (guiView.vehType == VT_NONE) guiSendf("vehicle %s", wzTypeWord(wzType));
  wzCloseNow();
}

static void wzBackClicked(lv_event_t* e) { (void)e; if (wzStep > 0) { wzStep--; wzBuild(); } }

static void wzNextClicked(lv_event_t* e) {
  (void)e;
  if (wzStep == 3) wzApply();
  if (wzStep < WZ_STEPS) { wzStep++; wzBuild(); }
}

// The page is rebuilt after the tap is finished: the tapped object is part of it
static void wzRebuildLater() { lv_async_call([](void*) { wzBuild(); }, nullptr); }

static void wzTypeClicked(lv_event_t* e) {
  wzType = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
  if (wzType == VT_CAR_TRAILER) wzRpt = true;
  wzRebuildLater();
}
static void wzAxlesChanged(lv_event_t* e) { int id = uiSegmentGet(e); if (id >= 0 && id < 3) wzAxles = (uint8_t)(id + 1); }
static void wzSparesChanged(lv_event_t* e) { wzSpares = uiSwitchOn(e); }
static void wzRptChanged(lv_event_t* e) { int id = uiSegmentGet(e); if (id >= 0 && id < 2) { wzRpt = id == 1; wzRebuildLater(); } }
static void wzRadioChanged(lv_event_t* e) { int id = uiSegmentGet(e); if (id >= 0 && id < 3) wzRadio = (uint8_t)(id + 1); }
static void wzRptRadioChanged(lv_event_t* e) { int id = uiSegmentGet(e); if (id >= 0 && id < 3) wzRptRadio = (uint8_t)(id + 1); }
static void wzLimitsChanged(lv_event_t* e) { wzLimits = uiSwitchOn(e); }
static void wzSearchClicked(lv_event_t* e) { (void)e; guiSendCommand("repeater scan"); if (wzRptInfo) uiSetText(wzRptInfo, "Searching for 7 s..."); }
static void wzScanYes(lv_event_t* e) { (void)e; wzCloseNow(); scOpen(true); }
static void wzScanNo(lv_event_t* e) { (void)e; wzCloseNow(); }

static lv_obj_t* wzHeading(const char* text, const char* sub) {
  lv_obj_t* t = uiLabel(wzBody, &lv_font_montserrat_28, GUI_COL_TEXT);
  lv_label_set_text(t, text);
  if (sub) {
    lv_obj_t* s = uiLabel(wzBody, &lv_font_montserrat_20, GUI_COL_DIM);
    lv_obj_set_width(s, lv_pct(100));
    lv_label_set_long_mode(s, LV_LABEL_LONG_WRAP);
    lv_label_set_text(s, sub);
  }
  return t;
}

static void wzCard(lv_obj_t* parent, const char* title, const char* sub, uint8_t type) {
  lv_obj_t* c = uiBox(parent);
  lv_obj_set_size(c, 290, 150);
  lv_obj_set_style_bg_color(c, lv_color_hex(GUI_COL_PANEL), 0);
  lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(c, 14, 0);
  bool sel = wzType == type;
  lv_obj_set_style_border_width(c, sel ? 6 : 2, 0);
  lv_obj_set_style_border_color(c, lv_color_hex(sel ? GUI_COL_ON : GUI_COL_HEADER), 0);
  lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(c, wzTypeClicked, LV_EVENT_CLICKED, (void*)(uintptr_t)type);
  lv_obj_t* t = uiLabel(c, &lv_font_montserrat_28, GUI_COL_TEXT);
  lv_label_set_text(t, title);
  lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 28);
  lv_obj_t* s = uiLabel(c, &lv_font_montserrat_20, GUI_COL_DIM);
  lv_label_set_text(s, sub);
  lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 80);
}

static void wzBuild() {
  lv_obj_clean(wzBody);
  wzRptList = nullptr;
  wzRptInfo = nullptr;
  char buf[200];

  if (wzStep == 0) {
    wzHeading("What are you monitoring?", nullptr);
    lv_obj_t* cards = uiBox(wzBody);
    lv_obj_set_size(cards, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(cards, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(cards, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    wzCard(cards, "Bike", "2 tyres", VT_BIKE);
    wzCard(cards, "Car", "4 tyres\n(+ spare)", VT_CAR);
    wzCard(cards, "Car + trailer", "caravan, camper,\nboat trailer", VT_CAR_TRAILER);
    if (wzType == VT_CAR_TRAILER) {
      lv_obj_t* r = uiRow(wzBody, "Trailer axles", nullptr);
      lv_obj_t* seg = uiSegment(r, WZ_AXLE_MAP, 420, wzAxlesChanged);
      uiSegmentSet(seg, wzAxles - 1);
    }
    if (wzType != VT_BIKE) {
      lv_obj_t* r = uiRow(wzBody, "Spare tyres have sensors", nullptr);
      lv_obj_t* sw = uiSwitch(r, wzSparesChanged);
      uiSwitchSet(sw, wzSpares);
    }
  } else if (wzStep == 1 && wzType != VT_CAR_TRAILER) {
    wzHeading("No repeater needed",
              "The repeater is only used with a trailer, so it stays off for a car or a bike. "
              "If one is paired, the pairing is kept for when you set up a trailer.");
  } else if (wzStep == 1) {
    wzHeading("Is there a WheelStat repeater?",
              "The repeater sits in the trailer and passes the trailer's tyres on to this display.");
    lv_obj_t* r = uiRow(wzBody, "Repeater fitted", nullptr);
    lv_obj_t* seg = uiSegment(r, WZ_YESNO_MAP, 300, wzRptChanged);
    uiSegmentSet(seg, wzRpt ? 1 : 0);
    if (wzRpt) {
      lv_obj_t* pr = uiRow(wzBody, "Pair it", "", &wzRptInfo);
      uiButton(pr, LV_SYMBOL_REFRESH " Search", 200, 60, wzSearchClicked);
      wzRptList = uiBox(wzBody);
      lv_obj_set_size(wzRptList, lv_pct(100), LV_SIZE_CONTENT);
      lv_obj_set_flex_flow(wzRptList, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_style_pad_row(wzRptList, 8, 0);
      wzRptSig = 0;
    }
  } else if (wzStep == 2) {
    wzHeading("Which radios do the sensors use?",
              "BLE: most clip-on and internal Bluetooth sensors. 433 MHz: sensors that need the CC1101 receiver. "
              "Both listens on both (433 MHz needs a CC1101 fitted).");
    lv_obj_t* r = uiRow(wzBody, guiView.link ? "Car sensors (RF unit)" : "Car sensors", nullptr);
    lv_obj_t* seg = uiSegment(r, MN_RADIO_MAP, 420, wzRadioChanged);
    uiSegmentSet(seg, wzRadio - 1);
    if (wzUsesRpt()) {
      lv_obj_t* r2 = uiRow(wzBody, "Trailer sensors (repeater)",
                           guiView.rptPaired ? nullptr : "The repeater is set once it is paired (Menu > Repeater).");
      lv_obj_t* seg2 = uiSegment(r2, MN_RADIO_MAP, 420, wzRptRadioChanged);
      uiSegmentSet(seg2, wzRptRadio - 1);
    }
  } else if (wzStep == 3) {
    wzHeading("Ready to save", nullptr);
    size_t n = 0;
    buf[0] = 0;
    uiCat(buf, sizeof(buf), n, "%s", wzType == VT_BIKE ? "Bike" : (wzType == VT_CAR ? "Car" : "Car + trailer"));
    if (wzType == VT_CAR_TRAILER) uiCat(buf, sizeof(buf), n, " (trailer with %u axle%s)", (unsigned)wzAxles, wzAxles > 1 ? "s" : "");
    if (wzType != VT_BIKE) uiCat(buf, sizeof(buf), n, ", %s", wzSpares ? "spare tyres" : "no spare tyres");
    uiCat(buf, sizeof(buf), n, "\nRepeater: %s\nRadios: %s",
          wzType != VT_CAR_TRAILER ? "not used (no trailer)" : (wzRpt ? (guiView.rptPaired ? "yes, paired" : "yes (pair it later)") : "none"),
          MN_RADIO_MAP[(wzRadio - 1) % 3]);
    if (wzUsesRpt()) uiCat(buf, sizeof(buf), n, " on the car, %s on the repeater", MN_RADIO_MAP[(wzRptRadio - 1) % 3]);
    uiCat(buf, sizeof(buf), n, "\nTPMS filter on, monitoring on once sensors are placed.");
    lv_obj_t* s = uiLabel(wzBody, &lv_font_montserrat_24, GUI_COL_TEXT);
    lv_obj_set_width(s, lv_pct(100));
    lv_label_set_long_mode(s, LV_LABEL_LONG_WRAP);
    lv_label_set_text(s, buf);
    lv_obj_t* r = uiRow(wzBody, "Reset the alarm limits to the defaults",
                        "45 psi high, 28 psi low, 3 psi/min loss, 70 C, low battery, -90 dBm, lost after 180 s.");
    lv_obj_t* sw = uiSwitch(r, wzLimitsChanged);
    uiSwitchSet(sw, wzLimits);
  } else {
    wzHeading("Setup saved", "Look for the tyre sensors now? Tap each sensor in the results, then the wheel it is on. "
                             "You can do this later from Menu > RF unit > Scan.");
    lv_obj_t* row = uiBox(wzBody);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 40, 0);
    lv_obj_t* yes = uiButton(row, "Yes, scan now", 300, 90, wzScanYes);
    lv_obj_set_style_bg_color(yes, lv_color_hex(GUI_COL_ON), 0);
    uiButton(row, "Not now", 300, 90, wzScanNo);
  }

  uiShow(wzBack, wzStep > 0 && wzStep < WZ_STEPS);
  uiShow(wzNext, wzStep < WZ_STEPS);
  uiShow(wzSkip, wzStep < WZ_STEPS);
  uiButtonText(wzNext, wzStep == 3 ? LV_SYMBOL_SAVE " Save" : "Next " LV_SYMBOL_RIGHT);
  if (wzStep < WZ_STEPS) snprintf(buf, sizeof(buf), "Step %u of %u", (unsigned)(wzStep + 1), (unsigned)WZ_STEPS);
  else buf[0] = 0;
  uiSetText(wzStepLbl, buf);
}

static void wzOpen() {
  if (!wzOverlay) {
    wzOverlay = uiOverlay("Setup", nullptr, nullptr);
    lv_obj_set_height(wzOverlay, GUI_H);                // the whole screen
    lv_obj_t* hdr = lv_obj_get_child(wzOverlay, 0);
    wzSkip = uiButton(hdr, "Skip", 140, 48, wzSkipClicked);
    lv_obj_align(wzSkip, LV_ALIGN_RIGHT_MID, -8, 0);
    wzBody = lv_obj_create(wzOverlay);
    lv_obj_set_size(wzBody, GUI_W - 24, GUI_H - GUI_HEADER_H - 8 - 104);
    lv_obj_set_pos(wzBody, 12, GUI_HEADER_H + 16);
    lv_obj_set_style_bg_opa(wzBody, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(wzBody, 0, 0);
    lv_obj_set_style_pad_all(wzBody, 4, 0);
    lv_obj_set_style_pad_row(wzBody, 14, 0);
    lv_obj_set_flex_flow(wzBody, LV_FLEX_FLOW_COLUMN);
    wzBack = uiButton(wzOverlay, LV_SYMBOL_LEFT " Back", 200, 70, wzBackClicked);
    lv_obj_align(wzBack, LV_ALIGN_BOTTOM_LEFT, 12, -12);
    wzNext = uiButton(wzOverlay, "Next", 220, 70, wzNextClicked);
    lv_obj_set_style_bg_color(wzNext, lv_color_hex(GUI_COL_ON), 0);
    lv_obj_align(wzNext, LV_ALIGN_BOTTOM_RIGHT, -12, -12);
    wzStepLbl = uiLabel(wzOverlay, &lv_font_montserrat_20, GUI_COL_DIM);
    lv_obj_align(wzStepLbl, LV_ALIGN_BOTTOM_MID, 0, -34);
  }
  // Start from what is set now (a first boot gets the 4WD + caravan defaults)
  bool anyTrailer = false;
  for (uint8_t i = 0; i < guiView.count; i++) if (guiView.t[i].vehicle == 2) anyTrailer = true;
  wzType     = guiView.vehType ? guiView.vehType : (uint8_t)VT_CAR_TRAILER;
  wzAxles    = (guiView.trailerAxles >= 1 && guiView.trailerAxles <= 3) ? guiView.trailerAxles : 2;
  wzSpares   = guiView.vehType ? guiView.spares : true;
  wzRpt      = guiView.rptMode != 0 || guiView.rptPaired || anyTrailer || wzType == VT_CAR_TRAILER;
  wzRadio    = (guiView.radioMode >= 1 && guiView.radioMode <= 3) ? guiView.radioMode : 1;
  wzRptRadio = (guiView.rptRadio >= 1 && guiView.rptRadio <= 3) ? guiView.rptRadio : 1;
  wzLimits   = guiView.vehType == VT_NONE;
  wzStep = 0;
  wzBuild();
  uiShow(wzOverlay, true);
  lv_obj_move_foreground(wzOverlay);
}

// Called on each new snapshot: first boot opens the wizard, so does "wizard" typed on serial
static void wzCheckOpen() {
  if (!wzStartChecked) {
    wzStartChecked = true;
    wzSeenReq = guiView.wizardReq;
    if (guiView.vehType == VT_NONE) wzOpen();
    return;
  }
  if (guiView.wizardReq != wzSeenReq) { wzSeenReq = guiView.wizardReq; wzOpen(); }
}

static void wzUpdate(bool fresh) {
  if (!wzOverlay || lv_obj_has_flag(wzOverlay, LV_OBJ_FLAG_HIDDEN) || !fresh) return;
  if (wzRptInfo) {
    char buf[80];
    if (guiView.rptPaired) snprintf(buf, sizeof(buf), "Paired with %s (%s)", guiView.rptName[0] ? guiView.rptName : "repeater", guiView.rptMac);
    else snprintf(buf, sizeof(buf), "Not paired yet. Turn the repeater on, tap Search, then Pair.");
    if (strncmp(lv_label_get_text(wzRptInfo), "Searching", 9) != 0 || guiView.rptPaired) uiSetText(wzRptInfo, buf);
  }
  if (wzRptList) {
    uint32_t sig = uiRptListSig() ^ guiView.rptScanSeq;
    if (sig != wzRptSig) {
      wzRptSig = sig;
      uiRptListBuild(wzRptList);
      if (wzRptInfo && strncmp(lv_label_get_text(wzRptInfo), "Searching", 9) == 0) uiSetText(wzRptInfo, "");
    }
  }
}

// ------------------------------------------------------------------
// Menu
// ------------------------------------------------------------------
enum { H_MON, H_RADIO, H_FILTER, H_RPTMODE, H_RPTRADIO, H_RPTFILTER, H_WEB, H_DIM, H_COUNT };

static lv_obj_t* mnOverlay = nullptr;
static lv_obj_t* mnTabs;
static uint32_t  mnHold[H_COUNT] = {0};
// Display tab
static lv_obj_t* mnMonSw;
static lv_obj_t* mnVehSub;
static lv_obj_t* mnSensSub;
static lv_obj_t* mnWebRow;
static lv_obj_t* mnWebSub;
static lv_obj_t* mnWebSw;
static lv_obj_t* mnWebPassBtn;
static lv_obj_t* mnDimSeg;
static lv_obj_t* mnAboutSub;
// Wi-Fi password dialog
static lv_obj_t* pwOverlay = nullptr;
static lv_obj_t* pwText;
static lv_obj_t* pwMsg;
// RF unit tab
static lv_obj_t* mnRfSub;
static lv_obj_t* mnRadioSeg;
static lv_obj_t* mnFilterSw;
// Repeater tab
static lv_obj_t* mnRptSub;
static lv_obj_t* mnRptModeSeg;
static lv_obj_t* mnRptPairSub;
static lv_obj_t* mnRptUnpair;
static lv_obj_t* mnRptList;
static lv_obj_t* mnRptRadioSeg;
static lv_obj_t* mnRptFilterSw;
static uint32_t  mnRptSig = 0;
static uint32_t  mnRptSearchUntil = 0;
// Sensors tab
static lv_obj_t* mnSensList;
static uint32_t  mnSensSig = 0;
// Limits tab
static lv_obj_t* mnLimVal[7];
static lv_obj_t* mnLimSw[7];
static float     mnLimLocal[7];
static bool      mnLimDirty[7] = {false};
static uint32_t  mnLimTouch[7] = {0};
static uint32_t  mnLimHold[7] = {0};
static bool      mnLimInit = false;
// Log tab
static lv_obj_t* mnLogList;
static uint32_t  mnLogShown = 0xFFFFFFFF;

static void mnClose(lv_event_t* e) { (void)e; uiShow(mnOverlay, false); }

static void mnMonChanged(lv_event_t* e)    { guiSendf("monitor %s", uiSwitchOn(e) ? "on" : "off"); mnHold[H_MON] = millis() + GUI_HOLD_MS; }
static void mnFilterChanged(lv_event_t* e) { guiSendf("filter %s", uiSwitchOn(e) ? "on" : "off"); mnHold[H_FILTER] = millis() + GUI_HOLD_MS; }
static void mnRadioChanged(lv_event_t* e) {
  int id = uiSegmentGet(e);
  if (id < 0 || id > 2) return;
  guiSendf("radio %s", MN_RADIO_WORD[id]);
  mnHold[H_RADIO] = millis() + GUI_HOLD_MS;
}
// Dimmed brightness: choosing one also dims now, so the effect is seen straight away
static void mnDimChanged(lv_event_t* e) {
  int id = uiSegmentGet(e);
  if (id < 0 || id > 3) return;
  guiSendf("dim %u", (unsigned)MN_DIM_PCT[id]);
  uiDimApply(true, MN_DIM_PCT[id]);
  uint32_t until = millis() + GUI_HOLD_MS;
  mnHold[H_DIM] = until;
  uiDimHold = until;
}
static void mnRptModeChanged(lv_event_t* e) {
  int id = uiSegmentGet(e);
  if (id < 0 || id > 2) return;
  guiSendf("repeater %s", MN_RPT_WORD[id]);
  mnHold[H_RPTMODE] = millis() + GUI_HOLD_MS;
}
static void mnRptRadioChanged(lv_event_t* e) {
  int id = uiSegmentGet(e);
  if (id < 0 || id > 2) return;
  guiSendf("rpt radio %s", MN_RADIO_WORD[id]);
  mnHold[H_RPTRADIO] = millis() + GUI_HOLD_RPT_MS;
}
static void mnRptFilterChanged(lv_event_t* e) {
  guiSendf("rpt filter %s", uiSwitchOn(e) ? "on" : "off");
  mnHold[H_RPTFILTER] = millis() + GUI_HOLD_RPT_MS;
}
static void mnRptSearch(lv_event_t* e) { (void)e; guiSendCommand("repeater scan"); mnRptSearchUntil = millis() + 9000; }
static void mnRptUnpairClicked(lv_event_t* e) {
  (void)e;
  uiConfirm("Forget the paired repeater?\nThe trailer's tyres are not received until a repeater is paired again.", "Unpair", "repeater unpair");
}
static void mnScanClicked(lv_event_t* e) { (void)e; scOpen(true); }
static void mnWizardClicked(lv_event_t* e) { (void)e; wzOpen(); }
static void mnClearClicked(lv_event_t* e) {
  (void)e;
  uiConfirm("Remove ALL sensors?\nEvery tyre has to be scanned and placed again.", "Remove all", "clear");
}
// Web page on/off. Turning it off while phones are connected asks first (they lose the page).
static void mnWebChanged(lv_event_t* e) {
  if (uiSwitchOn(e)) {
    guiSendCommand("web on");
    mnHold[H_WEB] = millis() + GUI_HOLD_MS;
  } else if (guiView.webClients) {
    uiConfirm("Turn the web page off?\nPhones connected to the WheelStat Wi-Fi lose the page.", "Turn off", "web off");
    // no hold: the switch shows "on" again until the box is answered
  } else {
    guiSendCommand("web off");
    mnHold[H_WEB] = millis() + GUI_HOLD_MS;
  }
}

// Password dialog: a text field and LVGL's on-screen keyboard
static void pwClose() { uiShow(pwOverlay, false); }
static void pwSave() {
  const char* p = lv_textarea_get_text(pwText);
  size_t n = strlen(p);
  bool ok = n >= 8 && n <= WS_WEB_PASS_MAX;
  for (size_t i = 0; ok && i < n; i++) if (p[i] <= ' ' || p[i] > '~') ok = false;
  if (!ok) {
    uiSetText(pwMsg, "8 to 60 characters, no spaces. Try again.");
    lv_obj_set_style_text_color(pwMsg, lv_color_hex(GUI_COL_ALARM), 0);
    return;
  }
  guiSendf("web pass %s", p);
  pwClose();
  uiToastShow("Wi-Fi password changed - phones must join again");
}
static void pwKeyboardEvent(lv_event_t* e) {
  lv_event_code_t c = lv_event_get_code(e);
  if (c == LV_EVENT_READY) pwSave();          // the keyboard's tick key
  else if (c == LV_EVENT_CANCEL) pwClose();   // its keyboard-hide key
}
static void pwCancelClicked(lv_event_t* e) { (void)e; pwClose(); }
static void pwSaveClicked(lv_event_t* e) { (void)e; pwSave(); }

static void mnWebPassClicked(lv_event_t* e) {
  (void)e;
  if (!pwOverlay) {
    pwOverlay = uiBox(lv_layer_top());
    lv_obj_set_size(pwOverlay, GUI_W, GUI_H);
    lv_obj_set_style_bg_color(pwOverlay, lv_color_hex(GUI_COL_BG), 0);
    lv_obj_set_style_bg_opa(pwOverlay, LV_OPA_COVER, 0);
    lv_obj_add_flag(pwOverlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t* t = uiLabel(pwOverlay, &lv_font_montserrat_28, GUI_COL_TEXT);
    lv_label_set_text(t, "New Wi-Fi password for the web page");
    lv_obj_set_pos(t, 20, 16);
    pwText = lv_textarea_create(pwOverlay);
    lv_textarea_set_one_line(pwText, true);
    lv_textarea_set_max_length(pwText, WS_WEB_PASS_MAX);
    lv_obj_set_style_text_font(pwText, &lv_font_montserrat_28, 0);
    lv_obj_set_size(pwText, 640, 64);
    lv_obj_set_pos(pwText, 20, 64);
    lv_obj_add_state(pwText, LV_STATE_FOCUSED);   // shows the cursor
    pwMsg = uiLabel(pwOverlay, &lv_font_montserrat_20, GUI_COL_DIM);
    lv_obj_set_pos(pwMsg, 20, 140);
    lv_obj_t* b = uiButton(pwOverlay, "Cancel", 150, 64, pwCancelClicked);
    lv_obj_set_pos(b, 680, 64);
    b = uiButton(pwOverlay, "Save", 150, 64, pwSaveClicked);
    lv_obj_set_style_bg_color(b, lv_color_hex(GUI_COL_ON), 0);
    lv_obj_set_pos(b, 846, 64);
    lv_obj_t* kb = lv_keyboard_create(pwOverlay);
    lv_obj_set_size(kb, GUI_W, GUI_H - 180);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_text_font(kb, &lv_font_montserrat_24, 0);
    lv_keyboard_set_textarea(kb, pwText);
    lv_obj_add_event_cb(kb, pwKeyboardEvent, LV_EVENT_ALL, nullptr);
  }
  lv_textarea_set_text(pwText, "");
  uiSetText(pwMsg, "8 to 60 characters, no spaces. Every phone has to join again with the new password.");
  lv_obj_set_style_text_color(pwMsg, lv_color_hex(GUI_COL_DIM), 0);
  uiShow(pwOverlay, true);
  lv_obj_move_foreground(pwOverlay);
}

static void mnLogClearClicked(lv_event_t* e) {
  (void)e;
  uiConfirm("Clear the alarm log?", "Clear", "log clear");
}

static void mnSensClicked(lv_event_t* e) {
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  if (i < 0 || i >= guiView.count) return;
  const GuiTyre& t = guiView.t[i];
  char d[120];
  snprintf(d, sizeof(d), "%s   %s   %s", t.title, t.key, t.family);
  asOpen(t.key, d);
}

static void mnLimShow(int i) {
  char buf[24];
  if (isnan(mnLimLocal[i])) strlcpy(buf, "off", sizeof(buf));
  else snprintf(buf, sizeof(buf), "%.*f %s", MN_LIM_DEC[i], mnLimLocal[i], MN_LIM_UNIT[i]);
  uiSetText(mnLimVal[i], buf);
  uiSwitchSet(mnLimSw[i], !isnan(mnLimLocal[i]));
}

static void mnLimStep(lv_event_t* e) {
  int u = (int)(intptr_t)lv_event_get_user_data(e);
  int i = u & 0x0F;
  float dir = (u & 0x10) ? 1.0f : -1.0f;
  if (isnan(mnLimLocal[i])) return;
  float v = mnLimLocal[i] + dir * MN_LIM_STEP[i];
  if (v < MN_LIM_MIN[i]) v = MN_LIM_MIN[i];
  if (v > MN_LIM_MAX[i]) v = MN_LIM_MAX[i];
  mnLimLocal[i] = v;
  mnLimDirty[i] = true;               // sent once the taps stop (see mnUpdate)
  mnLimTouch[i] = millis();
  mnLimShow(i);
}

static void mnLimToggle(lv_event_t* e) {
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  if (uiSwitchOn(e)) {
    float d = guiView.limDef[i];
    if (isnan(d)) d = (MN_LIM_MIN[i] + MN_LIM_MAX[i]) / 2;
    mnLimLocal[i] = d;
    guiSendf("limit %s %.*f", GUI_LIMIT_WORD[i], MN_LIM_DEC[i], d);
  } else {
    mnLimLocal[i] = NAN;
    guiSendf("limit %s off", GUI_LIMIT_WORD[i]);
  }
  mnLimDirty[i] = false;
  mnLimHold[i] = millis() + GUI_HOLD_MS;
  mnLimShow(i);
}

static lv_obj_t* mnPage(const char* name) {
  lv_obj_t* p = lv_tabview_add_tab(mnTabs, name);
  lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_all(p, 12, 0);
  lv_obj_set_style_pad_row(p, 10, 0);
  lv_obj_set_style_bg_color(p, lv_color_hex(GUI_COL_BG), 0);
  lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
  return p;
}

static lv_obj_t* mnList(lv_obj_t* parent) {
  lv_obj_t* l = uiBox(parent);
  lv_obj_set_size(l, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(l, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(l, 8, 0);
  return l;
}

static void mnCreate() {
  mnOverlay = uiOverlay(LV_SYMBOL_SETTINGS " Menu", nullptr, mnClose);
  mnTabs = lv_tabview_create(mnOverlay, LV_DIR_TOP, 60);
  lv_obj_set_pos(mnTabs, 0, GUI_HEADER_H + 8);
  lv_obj_set_size(mnTabs, GUI_W, GUI_OVL_H - GUI_HEADER_H - 8);
  lv_obj_set_style_text_font(lv_tabview_get_tab_btns(mnTabs), &lv_font_montserrat_20, 0);
  lv_obj_clear_flag(lv_tabview_get_content(mnTabs), LV_OBJ_FLAG_SCROLLABLE);   // no swiping between tabs

  // Display
  lv_obj_t* p = mnPage("Display");
  lv_obj_t* r = uiRow(p, "Monitoring", "Checks the tyres and raises alarms. Starts by itself at power-up once sensors are placed.");
  mnMonSw = uiSwitch(r, mnMonChanged);
  r = uiRow(p, "Vehicle", "", &mnVehSub);
  uiButton(r, "Setup wizard", 220, 60, mnWizardClicked);
  r = uiRow(p, "Sensors", "", &mnSensSub);
  lv_obj_t* b = uiButton(r, LV_SYMBOL_TRASH " Remove all", 220, 60, mnClearClicked);
  lv_obj_set_style_bg_color(b, lv_color_hex(GUI_COL_ALARM), 0);
  mnWebRow = uiRow(p, "Web page (Wi-Fi)", "", &mnWebSub);
  mnWebPassBtn = uiButton(mnWebRow, "Password", 190, 60, mnWebPassClicked);
  mnWebSw = uiSwitch(mnWebRow, mnWebChanged);
  r = uiRow(p, "Screen dimming", "Brightness when Dim (top of the main screen) is on. This board's backlight "
                                 "is only on or off, so the picture is darkened instead.");
  mnDimSeg = uiSegment(r, MN_DIM_MAP, 400, mnDimChanged);
  uiRow(p, "About", "", &mnAboutSub);

  // RF unit
  p = mnPage("RF unit");
  uiRow(p, "Receiver", "", &mnRfSub);
  r = uiRow(p, "Radios", "What the car's receiver listens on. Saved here; the RF unit follows it.");
  mnRadioSeg = uiSegment(r, MN_RADIO_MAP, 420, mnRadioChanged);
  r = uiRow(p, "TPMS filter", "On: only recognised TPMS sensors. Off: every BLE device, to find an unknown sensor "
                              "(it keeps the link busy, so turn it back on afterwards).");
  mnFilterSw = uiSwitch(r, mnFilterChanged);
  r = uiRow(p, "Find sensors", "Listens for 10 s on the RF unit and the repeater, then lists what it heard.");
  uiButton(r, LV_SYMBOL_REFRESH " Scan", 200, 60, mnScanClicked);

  // Repeater
  p = mnPage("Repeater");
  uiRow(p, "Repeater", "", &mnRptSub);
  r = uiRow(p, "Use the repeater", "Off: car only.  Auto: used whenever it is heard.  On: always expected, warns when it is lost.");
  mnRptModeSeg = uiSegment(r, MN_RPT_MAP, 360, mnRptModeChanged);
  r = uiRow(p, "Pairing", "", &mnRptPairSub);
  uiButton(r, LV_SYMBOL_REFRESH " Search", 190, 60, mnRptSearch);
  mnRptUnpair = uiButton(r, "Unpair", 150, 60, mnRptUnpairClicked);
  mnRptList = mnList(p);
  r = uiRow(p, "Repeater radios", "What the repeater listens on (sent to it; needs it in range).");
  mnRptRadioSeg = uiSegment(r, MN_RADIO_MAP, 420, mnRptRadioChanged);
  r = uiRow(p, "Repeater TPMS filter", "Off forwards every BLE device the repeater hears (only to find a sensor).");
  mnRptFilterSw = uiSwitch(r, mnRptFilterChanged);

  // Sensors
  p = mnPage("Sensors");
  r = uiRow(p, "Find sensors", "Tap a sensor below to move it to another wheel or remove it.");
  uiButton(r, LV_SYMBOL_REFRESH " Scan", 200, 60, mnScanClicked);
  mnSensList = mnList(p);

  // Limits
  p = mnPage("Limits");
  for (int i = 0; i < 7; i++) {
    char sub[48];
    snprintf(sub, sizeof(sub), "Alarm when %s", i == 0 ? "above" : (i == 3 ? "above" : (i == 2 ? "losing faster than" :
                                                (i == 6 ? "not heard for" : "below"))));
    r = uiRow(p, MN_LIM_NAME[i], sub);
    uiButton(r, LV_SYMBOL_MINUS, 70, 56, mnLimStep, (void*)(intptr_t)i);
    mnLimVal[i] = uiLabel(r, &lv_font_montserrat_24, GUI_COL_TEXT);
    lv_obj_set_width(mnLimVal[i], 160);
    lv_obj_set_style_text_align(mnLimVal[i], LV_TEXT_ALIGN_CENTER, 0);
    uiButton(r, LV_SYMBOL_PLUS, 70, 56, mnLimStep, (void*)(intptr_t)(i | 0x10));
    mnLimSw[i] = uiSwitch(r, mnLimToggle, (void*)(intptr_t)i);
  }

  // Log
  p = mnPage("Log");
  r = uiRow(p, "Alarm log", "Alarms and unit faults since start-up (newest first, last 40). Cleared at restart.");
  uiButton(r, "Clear", 140, 60, mnLogClearClicked);
  mnLogList = mnList(p);
}

static void mnBuildSensors() {
  lv_obj_clean(mnSensList);
  mnSensSig = uiLayoutSig;
  if (guiView.count == 0) {
    lv_obj_t* l = uiLabel(mnSensList, &lv_font_montserrat_20, GUI_COL_DIM);
    lv_label_set_text(l, "No sensors yet - tap Scan.");
    return;
  }
  for (uint8_t i = 0; i < guiView.count; i++) {
    const GuiTyre& t = guiView.t[i];
    char code[8], s[100];
    uiPosCode(t.pos, code, sizeof(code));
    snprintf(s, sizeof(s), "%s %s%s    %s    %s", uiVehicleName(t.vehicle, false), t.pos ? code : "",
             t.parked ? " (trailer off)" : "", t.key, t.family);
    lv_obj_t* row = uiRow(mnSensList, t.title, s);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, mnSensClicked, LV_EVENT_CLICKED, (void*)(intptr_t)i);
    lv_obj_t* tag = uiLabel(row, &lv_font_montserrat_24, GUI_COL_DIM);
    lv_label_set_text(tag, LV_SYMBOL_RIGHT);
  }
}

static void mnBuildLog(uint32_t now) {
  lv_obj_clean(mnLogList);
  mnLogShown = guiLogView.seq;
  if (guiLogView.count == 0) {
    lv_obj_t* l = uiLabel(mnLogList, &lv_font_montserrat_20, GUI_COL_DIM);
    lv_label_set_text(l, "No alarms since start-up.");
    return;
  }
  for (int i = guiLogView.count - 1; i >= 0; i--) {
    const GuiLogEntry& en = guiLogAt(guiLogView, (uint8_t)i);
    char at[16], t[120], s[200], span[24];
    uiClock(at, sizeof(at), en.raisedMs);
    snprintf(t, sizeof(t), "%s   %s - %s", at, en.who, en.what);
    size_t n = 0;
    s[0] = 0;
    if (en.detail[0]) uiCat(s, sizeof(s), n, "%s\n", en.detail);
    if (en.acked) { uiSpan(span, sizeof(span), en.ackedMs - en.raisedMs); uiCat(s, sizeof(s), n, "Acknowledged after %s", span); }
    else          uiCat(s, sizeof(s), n, "Not acknowledged");
    if (en.cleared) { uiSpan(span, sizeof(span), en.clearedMs - en.raisedMs); uiCat(s, sizeof(s), n, "   |   cleared after %s", span); }
    else            uiCat(s, sizeof(s), n, "   |   STILL ACTIVE");
    lv_obj_t* row = uiRow(mnLogList, t, s);
    lv_obj_t* title = lv_obj_get_child(lv_obj_get_child(row, 0), 0);
    lv_obj_set_style_text_color(title, lv_color_hex(en.cleared ? GUI_COL_TEXT : GUI_COL_ALARM), 0);
  }
  (void)now;
}

static void mnRefresh(uint32_t now) {
  const GuiSnapshot& v = guiView;
  char buf[320], up[24];
  size_t n;

  // Display
  if (!uiHeld(mnHold[H_MON], now)) uiSwitchSet(mnMonSw, v.monitoring);
  n = 0; buf[0] = 0;
  if (v.vehType == VT_NONE)      uiCat(buf, sizeof(buf), n, "Not set up yet - run the setup wizard.");
  else if (v.vehType == VT_BIKE) uiCat(buf, sizeof(buf), n, "Bike (front and rear tyre).");
  else {
    uiCat(buf, sizeof(buf), n, "%s", v.vehType == VT_CAR ? "Car" : "Car + trailer");
    if (v.vehType == VT_CAR_TRAILER) uiCat(buf, sizeof(buf), n, ", trailer with %u axle%s", (unsigned)v.trailerAxles, v.trailerAxles > 1 ? "s" : "");
    uiCat(buf, sizeof(buf), n, ", %s.", v.spares ? "spare tyres with sensors" : "no spare tyre sensors");
    if (v.vehType == VT_CAR_TRAILER)
      uiCat(buf, sizeof(buf), n, "\nTrailer %s (the Trailer switch at the top of the main screen).",
            v.trailerOn ? "on" : "OFF: its tyres are not shown or checked");
  }
  uiSetText(mnVehSub, buf);
  snprintf(buf, sizeof(buf), "%u tyre sensor%s monitored (max %u). Placed and named in the Sensors tab.",
           (unsigned)v.count, v.count == 1 ? "" : "s", (unsigned)WS_GUI_MAX_TYRES);
  uiSetText(mnSensSub, buf);
  if (!uiHeld(mnHold[H_DIM], now)) {
    int id = -1;
    for (int k = 0; k < 4; k++) if (MN_DIM_PCT[k] == v.dimPct) id = k;
    uiSegmentSet(mnDimSeg, id);
  }
  uiShow(mnWebRow, v.webAvail);
  if (!uiHeld(mnHold[H_WEB], now)) uiSwitchSet(mnWebSw, v.webOn);
  if (v.webOn)
    snprintf(buf, sizeof(buf), "On. Join the Wi-Fi \"%s\" (password %s), then open http://192.168.4.1/ "
             "in the browser. %u phone%s connected (max 2).", WS_WEB_SSID, v.webPass,
             (unsigned)v.webClients, v.webClients == 1 ? "" : "s");
  else
    snprintf(buf, sizeof(buf), "Off. Turn on to see the tyres and change settings on a phone or tablet, "
             "over this unit's own Wi-Fi \"%s\" (password %s).", WS_WEB_SSID, v.webPass);
  uiSetText(mnWebSub, buf);
  uiSpan(up, sizeof(up), v.uptimeS * 1000);
  snprintf(buf, sizeof(buf), "Running for %s. %s", up,
           v.link ? "Tyres are received by the RF unit (RS485) and the repeater (ESP-NOW)."
                  : "Tyres are received by this unit's own radios and the repeater (ESP-NOW).");
  uiSetText(mnAboutSub, buf);

  // RF unit
  n = 0; buf[0] = 0;
  if (!v.link) uiCat(buf, sizeof(buf), n, "This display receives with its own radios.");
  else if (!v.rfConn) uiCat(buf, sizeof(buf), n, "NOT CONNECTED - check the RF unit's power and the RS485 wiring (A-A, B-B, GND).");
  else {
    uiSpan(up, sizeof(up), v.rfUpS * 1000);
    uiCat(buf, sizeof(buf), n, "Connected, running for %s.", up);
    if (v.rfRadio) {
      uiCat(buf, sizeof(buf), n, "\nBLE %s, 433 MHz %s, filter %s.", uiRadioText(v.rfRadio, true, v.rfBleOk, 1),
            uiRadioText(v.rfRadio, true, v.rf433Ok, 2), v.rfFilterOff ? "OFF" : "on");
      if (v.rfAgeS == 0xFFFF) uiCat(buf, sizeof(buf), n, "\nNo TPMS sensor heard yet.");
      else uiCat(buf, sizeof(buf), n, "\n%u sensor%s heard in the last minute, newest %u s ago.", v.rfSensors, v.rfSensors == 1 ? "" : "s", v.rfAgeS);
    }
  }
  uiSetText(mnRfSub, buf);
  if (!uiHeld(mnHold[H_RADIO], now)) uiSegmentSet(mnRadioSeg, (v.radioMode >= 1 && v.radioMode <= 3) ? v.radioMode - 1 : -1);
  if (!uiHeld(mnHold[H_FILTER], now)) uiSwitchSet(mnFilterSw, v.filterOn);

  // Repeater
  n = 0; buf[0] = 0;
  const char* nm = v.rptName[0] ? v.rptName : "repeater";
  switch (v.rptState) {
    case 0:
      if (v.rptMode == 0)                  uiCat(buf, sizeof(buf), n, "Not used (Off): car only.");
      else if (v.vehType == VT_CAR_TRAILER) uiCat(buf, sizeof(buf), n, "Not used while the trailer is off (the Trailer switch at the top of the main screen).");
      else                                  uiCat(buf, sizeof(buf), n, "Not used: the vehicle has no trailer. The pairing is kept for when it has one.");
      break;
    case 1: uiCat(buf, sizeof(buf), n, "No repeater paired. Tap Search, then Pair."); break;
    case 2:
      if (v.rptAgeS == 0xFFFFFFFF) uiCat(buf, sizeof(buf), n, "%s: paired, NOT HEARD since start-up.", nm);
      else { uiSpan(up, sizeof(up), v.rptAgeS * 1000); uiCat(buf, sizeof(buf), n, "%s: paired, NOT HEARD for %s.", nm, up); }
      break;
    default:
      uiCat(buf, sizeof(buf), n, "%s: ACTIVE, heard %lu s ago", nm, (unsigned long)v.rptAgeS);
      if (v.rptRssi) uiCat(buf, sizeof(buf), n, ", link %d dBm", v.rptRssi);
      uiCat(buf, sizeof(buf), n, ".");
      if (v.rptRadio) uiCat(buf, sizeof(buf), n, "\nBLE %s, 433 MHz %s, filter %s.", uiRadioText(v.rptRadio, true, v.rptBleOk, 1),
                            uiRadioText(v.rptRadio, true, v.rpt433Ok, 2), v.rptFilterOff ? "OFF" : "on");
      uiCat(buf, sizeof(buf), n, "\n%u sensor%s heard in the last minute.", v.rptSensors, v.rptSensors == 1 ? "" : "s");
      if (v.rptMv) uiCat(buf, sizeof(buf), n, " Supply %.2f V.", v.rptMv / 1000.0f);
      break;
  }
  uiSetText(mnRptSub, buf);
  if (!uiHeld(mnHold[H_RPTMODE], now)) uiSegmentSet(mnRptModeSeg, v.rptMode <= 2 ? v.rptMode : -1);
  if (uiHeld(mnRptSearchUntil, now)) snprintf(buf, sizeof(buf), "Searching for repeaters (7 s)...");
  else if (v.rptPaired) snprintf(buf, sizeof(buf), "Paired with %s (%s).", nm, v.rptMac);
  else snprintf(buf, sizeof(buf), "Not paired. Turn the repeater on, tap Search, then Pair.");
  uiSetText(mnRptPairSub, buf);
  uiShow(mnRptUnpair, v.rptPaired);
  uint32_t sig = uiRptListSig() ^ v.rptScanSeq;
  if (sig != mnRptSig) { mnRptSig = sig; uiRptListBuild(mnRptList); }
  bool live = v.rptState == 3;
  lv_obj_t* rc[] = { mnRptRadioSeg, mnRptFilterSw };
  for (lv_obj_t* o : rc) { if (live) lv_obj_clear_state(o, LV_STATE_DISABLED); else lv_obj_add_state(o, LV_STATE_DISABLED); }
  if (!uiHeld(mnHold[H_RPTRADIO], now)) uiSegmentSet(mnRptRadioSeg, (live && v.rptRadio >= 1 && v.rptRadio <= 3) ? v.rptRadio - 1 : -1);
  if (!uiHeld(mnHold[H_RPTFILTER], now)) uiSwitchSet(mnRptFilterSw, live && !v.rptFilterOff);

  // Sensors
  if (mnSensSig != uiLayoutSig) mnBuildSensors();

  // Limits
  for (int i = 0; i < 7; i++) {
    if (!mnLimDirty[i] && !uiHeld(mnLimHold[i], now)) {
      if (!mnLimInit || !(mnLimLocal[i] == v.lim[i] || (isnan(mnLimLocal[i]) && isnan(v.lim[i])))) {
        mnLimLocal[i] = v.lim[i];
        mnLimShow(i);
      }
    }
  }
  mnLimInit = true;

  // Log (only while its tab is open: it can be 40 rows)
  if (lv_tabview_get_tab_act(mnTabs) == MN_TAB_LOG && mnLogShown != guiLogView.seq) mnBuildLog(now);
}

static void mnOpen(int tab) {
  if (!mnOverlay) mnCreate();
  if (tab >= 0) lv_tabview_set_act(mnTabs, (uint32_t)tab, LV_ANIM_OFF);
  uiShow(mnOverlay, true);
  lv_obj_move_foreground(mnOverlay);
  mnLimInit = false;
  mnLogShown = 0xFFFFFFFF;
  mnRefresh(millis());
}

// Every tick: limit edits are sent once the taps stop; the open screens follow the snapshot
static void mnUpdate(uint32_t now, bool fresh, bool freshLog) {
  for (int i = 0; i < 7; i++) {
    if (mnLimDirty[i] && now - mnLimTouch[i] > 900) {
      mnLimDirty[i] = false;
      mnLimHold[i] = now + GUI_HOLD_MS;
      guiSendf("limit %s %.*f", GUI_LIMIT_WORD[i], MN_LIM_DEC[i], mnLimLocal[i]);
    }
  }
  scUpdate(now, fresh);
  asUpdate(fresh);
  wzUpdate(fresh);
  if (!mnOverlay || lv_obj_has_flag(mnOverlay, LV_OBJ_FLAG_HIDDEN)) return;
  if (fresh || freshLog) mnRefresh(now);
  else if (lv_tabview_get_tab_act(mnTabs) == MN_TAB_LOG && mnLogShown != guiLogView.seq) mnBuildLog(now);
}
