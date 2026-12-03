#pragma once
// WheelStat relay core: listens for TPMS sensors on BLE and/or 433 MHz (CC1101) and hands
// the RAW payloads to the sketch for sending, plus a heartbeat with its status. All
// decoding and alarms stay on the display unit.
//
// Shared by the repeater (wheelstat_repeater, sends over ESP-NOW) and the RF unit
// (wheelstat_rfunit, sends over the RS485 link). Keep both copies identical.
//
// Remote console: the display unit can run any command of this unit ("rpt <command>" /
// "rf <command>" there). The sketch's transport hands such a command to relayQueueCommand();
// loop() runs it, and everything it prints goes to Serial AND back to the display as
// WsTextPkt packets (through relaySend), ending with one flagged WS_TEXT_END.
//
// The sketch provides, after including this file:
//   const RelayConfig RELAY = {...};                      see RelayConfig
//   bool relaySend(const uint8_t* pkt, size_t len);       send one packet; false = no room/failed
//   void relayPrintLink(Print& out);                      extra lines for "status"
// and calls relayBegin() from setup() and relayLoop() from loop().

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include <Preferences.h>
#include "wheelstat_filter.h"
#include "wheelstat_proto.h"
#include "wheelstat_433.h"

struct RelayConfig {
  const char* name;          // shown on the display unit (max WS_NAME_LEN characters)
  const char* unitName;      // "Repeater" / "RF unit", for messages
  uint8_t     role;          // WS_ROLE_REPEATER or WS_ROLE_RFUNIT
  uint32_t    heartbeatMs;
  // ESP-NOW broadcasts are not acknowledged, so the repeater re-sends each sensor's latest
  // reading every RELAY_RESEND_MS with its true age. The RS485 link acknowledges every
  // frame and repeats lost ones itself, so the RF unit does not need this.
  bool        resend;
  // Also send messages printed outside a remote command (e.g. "verbose" lines) to the
  // display. The RF unit does (it has no other console); the repeater does not (broadcast).
  bool        forwardLog;
};
extern const RelayConfig RELAY;
bool relaySend(const uint8_t* pkt, size_t len);
void relayPrintLink(Print& out);

// ------------------------------------------------------------------
// Config
// ------------------------------------------------------------------
static const uint32_t RELAY_MIN_FWD_MS     = 1500;   // forward each sensor at most this often
static const uint32_t RELAY_RESEND_MS      = 10000;  // re-send the latest reading this often (if RELAY.resend)
static const uint32_t RELAY_MAX_RESEND_AGE = 300000; // stop re-sending readings older than this (5 min)
static const uint32_t RF433_MAX_FWD_PER_S  = 5;      // cap on 433 packets per second (noise makes junk IDs)
static const uint32_t SEEN_WINDOW_MS       = 60000;  // "sensors seen" counts sensors heard in the last 60 s
static const int      SCAN_WINDOW_SEC      = 1;      // blocking BLE scan slice (commands run between slices)
static const uint32_t RELAY_FWD_TICK_MS    = 20;     // forwarding task period
static const uint16_t BLE_INTERVAL_MS      = 100;
static const uint16_t BLE_WINDOW_MS        = 70;
static const size_t   MAX_TRACK            = 48;     // distinct BLE devices tracked at once (filter off: all of them)
static const size_t   MAX_TRACK_433        = 16;     // distinct 433 MHz IDs tracked at once

// ------------------------------------------------------------------
// State
// ------------------------------------------------------------------
struct Tracked {                   // latest advert of one BLE device
  bool     used       = false;
  bool     dirty      = false;     // new data not yet forwarded
  uint8_t  mac[6]     = {0};
  uint8_t  family     = FAM_NONE;
  char     name[WS_DEV_NAME_LEN] = {0};   // last name it advertised (kept when an advert has none)
  uint8_t  data[WS_MAX_DATA] = {0};
  uint8_t  len        = 0;
  int8_t   rssi       = 0;
  uint32_t seenMs     = 0;
  uint32_t lastSentMs = 0;
};

struct Tracked433 {                // latest frame of one 433 MHz sensor (profile + ID bytes)
  bool     used       = false;
  bool     dirty      = false;
  uint8_t  profile    = 0;
  uint8_t  hits       = 0;         // frames heard with this ID (one-off IDs are usually noise)
  uint8_t  data[WS_MAX_DATA] = {0};
  uint8_t  len        = 0;
  int8_t   rssi       = 0;
  uint32_t seenMs     = 0;
  uint32_t lastSentMs = 0;
};

enum SendKind : uint8_t { SEND_NONE = 0, SEND_NEW, SEND_RESEND };

static Tracked      tracked[MAX_TRACK];
static Tracked433   tracked433[MAX_TRACK_433];
static portMUX_TYPE relayMux = portMUX_INITIALIZER_UNLOCKED;
static BLEScan*     pScan = nullptr;
static Preferences  prefs;
static volatile uint32_t forwardedTotal = 0;
static volatile uint32_t resentTotal    = 0;   // of which periodic re-sends of an unchanged reading
static volatile uint32_t forwarded433   = 0;
static volatile uint32_t dropped433     = 0;   // 433 packets held back by the rate cap
static volatile uint32_t sendFailed     = 0;   // relaySend() refused (no room / radio error)
static bool         bleOk          = false;
static volatile bool verbose       = false;    // print every forwarded packet
static volatile uint8_t radioMode  = WS_RADIO_BLE;
// TPMS filter: on = forward only adverts isKnownTpmsSensor() recognises; off = forward every
// BLE device, with or without manufacturer data (for finding an unknown sensor; busy).
static volatile bool relayFilter   = true;
static String       lineBuf;

// Remote command waiting for loop() (written by the transport, guarded by relayMux)
static uint8_t      cmdPendingId = 0;
static char         cmdPendingText[WS_CMD_MAX + 1];

// ------------------------------------------------------------------
// Console: everything this unit prints. Goes to Serial, and to the display as text packets
// while a remote command runs (and always when RELAY.forwardLog is set).
// ------------------------------------------------------------------
static SemaphoreHandle_t conLock = nullptr;
static volatile uint8_t  conTag  = 0;     // remote command being answered (0 = none)
static WsTextPkt         conPkt;
static size_t            conLen  = 0;

// Sends the text collected so far. Call with conLock held. While answering a command it
// waits for room (the output must not be lost); otherwise one try only.
static void conFlush(uint8_t flags) {
  if (conLen == 0 && flags == 0) return;
  wsInitHdr(conPkt.h, WS_PKT_TEXT);
  conPkt.cmdId = conTag;
  conPkt.flags = flags;
  size_t n = offsetof(WsTextPkt, text) + conLen;
  int tries = conTag ? 200 : 1;              // up to ~1 s for command output
  while (tries-- > 0) {
    if (relaySend((const uint8_t*)&conPkt, n)) break;
    if (tries > 0) delay(5);
  }
  conLen = 0;
}

class RelayConsole : public Print {
 public:
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* b, size_t n) override {
    Serial.write(b, n);
    if (!conLock) return n;
    xSemaphoreTake(conLock, portMAX_DELAY);
    if (conTag || RELAY.forwardLog) {
      for (size_t i = 0; i < n; i++) {
        conPkt.text[conLen++] = (char)b[i];
        // Command output goes in full packets; other messages a line at a time
        if (conLen >= WS_TEXT_MAX || (b[i] == '\n' && !conTag)) conFlush(0);
      }
    }
    xSemaphoreGive(conLock);
    return n;
  }
};
static RelayConsole relayCon;

// ------------------------------------------------------------------
// Helpers
// ------------------------------------------------------------------
static bool relayParseMac(const String& s, uint8_t* out) {
  if (s.length() != 17) return false;
  for (int i = 0; i < 6; i++)
    out[i] = (uint8_t)strtoul(s.substring(i * 3, i * 3 + 2).c_str(), nullptr, 16);
  return true;
}

static String relayMacStr(const uint8_t* m) {
  char b[18];
  snprintf(b, sizeof(b), "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(b);
}

static String relayHex(const uint8_t* d, size_t n) {
  String s;
  char b[4];
  for (size_t i = 0; i < n; i++) { snprintf(b, sizeof(b), "%02x", d[i]); s += b; }
  return s;
}

// Placeholder: wire a resistor divider to an ADC pin and return mV at the supply here.
static uint16_t readSupplyMv() { return 0; }

static void relaySaveSettings() {
  prefs.begin("wheelstat", false);
  prefs.putUChar("radio", radioMode);
  prefs.putUChar("rfprof", rf433ActiveProfile());
  prefs.putBool("filter", relayFilter);
  prefs.end();
}

static void relayLoadSettings() {
  prefs.begin("wheelstat", true);
  uint8_t m = prefs.getUChar("radio", WS_RADIO_BLE);
  radioMode = (m & (WS_RADIO_BLE | WS_RADIO_433)) ? (m & (WS_RADIO_BLE | WS_RADIO_433)) : WS_RADIO_BLE;
  uint8_t p = prefs.getUChar("rfprof", 0);
  relayFilter = prefs.getBool("filter", true);
  prefs.end();
  rf433SetProfile(p < RF433_PROFILE_COUNT ? p : 0);
}

// Changes the radios and/or the 433 profile (call from loop()). mode 0 / profile 0xFF = keep.
// Returns true if anything changed (and was saved).
static bool relayApplyRadio(uint8_t mode, uint8_t profile) {
  bool changed = false;
  mode &= (WS_RADIO_BLE | WS_RADIO_433);
  if (mode && mode != radioMode) {
    radioMode = mode;
    rf433SetEnabled(mode & WS_RADIO_433);
    changed = true;
  }
  if (profile != 0xFF && profile < RF433_PROFILE_COUNT && profile != rf433ActiveProfile()) {
    rf433SetProfile(profile);
    changed = true;
  }
  if (changed) relaySaveSettings();
  return changed;
}

// Turns the TPMS filter on or off (saved). Returns true if it changed.
static bool relayApplyFilter(bool on) {
  if (on == relayFilter) return false;
  relayFilter = on;
  relaySaveSettings();
  return true;
}

// Hands a remote command to loop(). Any task; not from an ISR. Returns false if one is
// still waiting (the sender repeats it).
static bool relayQueueCommand(uint8_t id, const char* text, size_t len) {
  if (id == 0) return false;
  if (len > WS_CMD_MAX) len = WS_CMD_MAX;
  bool ok = false;
  portENTER_CRITICAL(&relayMux);
  if (cmdPendingId == 0) {
    memcpy(cmdPendingText, text, len);
    cmdPendingText[len] = 0;
    cmdPendingId = id;
    ok = true;
  }
  portEXIT_CRITICAL(&relayMux);
  return ok;
}

// Slot for a device: its own, else a free one, else the stalest (table full). Call with relayMux held.
static int slotBle(const uint8_t* mac, uint32_t now) {
  int freeSlot = -1, oldest = 0;
  uint32_t oldestAge = 0;
  for (size_t i = 0; i < MAX_TRACK; i++) {
    if (!tracked[i].used) { if (freeSlot < 0) freeSlot = (int)i; continue; }
    if (memcmp(tracked[i].mac, mac, 6) == 0) return (int)i;
    uint32_t age = now - tracked[i].seenMs;
    if (age >= oldestAge) { oldestAge = age; oldest = (int)i; }
  }
  int idx = (freeSlot >= 0) ? freeSlot : oldest;
  tracked[idx] = Tracked();
  tracked[idx].used = true;
  return idx;
}

static int slot433(uint8_t profile, const uint8_t* data, uint8_t len, uint32_t now) {
  int freeSlot = -1, oldest = 0;
  uint32_t oldestAge = 0;
  for (size_t i = 0; i < MAX_TRACK_433; i++) {
    Tracked433& t = tracked433[i];
    if (!t.used) { if (freeSlot < 0) freeSlot = (int)i; continue; }
    if (rf433SameSensor(t.profile, t.data, t.len, profile, data, len)) return (int)i;
    uint32_t age = now - t.seenMs;
    if (age >= oldestAge) { oldestAge = age; oldest = (int)i; }
  }
  int idx = (freeSlot >= 0) ? freeSlot : oldest;
  tracked433[idx] = Tracked433();
  tracked433[idx].used = true;
  return idx;
}

// ------------------------------------------------------------------
// BLE callback - just records the latest advert per device (keeps the callback fast)
// ------------------------------------------------------------------
class RelayAdvCallbacks : public BLEAdvertisedDeviceCallbacks {
  void onResult(BLEAdvertisedDevice dev) override {
    uint8_t mfg[WS_MAX_DATA];
    size_t n = 0;
    if (dev.haveManufacturerData()) {
      auto md = dev.getManufacturerData();
      n = md.length();
      if (n > WS_MAX_DATA) n = WS_MAX_DATA;
      memcpy(mfg, (const uint8_t*)md.c_str(), n);
    }

    String addr = String(dev.getAddress().toString().c_str());
    addr.toLowerCase();

    // Filter on: recognised TPMS sensors only (they always carry manufacturer data).
    // Filter off: every device, so an unknown sensor can be found with "scan".
    TpmsFamily fam = FAM_NONE;
    bool known = n > 0 && isKnownTpmsSensor(dev, addr, mfg, n, &fam);
    if (!known) {
      if (relayFilter) return;
      fam = FAM_NONE;
    }

    uint8_t mac[6];
    if (!relayParseMac(addr, mac)) return;
    char name[WS_DEV_NAME_LEN] = {0};
    if (dev.haveName()) strncpy(name, dev.getName().c_str(), WS_DEV_NAME_LEN);
    int8_t   rssi = (int8_t)dev.getRSSI();
    uint32_t now  = millis();

    portENTER_CRITICAL(&relayMux);
    int idx = slotBle(mac, now);
    Tracked& t = tracked[idx];
    memcpy(t.mac, mac, 6);
    if (n) memcpy(t.data, mfg, n);
    t.len    = (uint8_t)n;
    t.family = (uint8_t)fam;
    if (name[0]) memcpy(t.name, name, WS_DEV_NAME_LEN);
    t.rssi   = rssi;
    t.seenMs = now;
    t.dirty  = true;
    portEXIT_CRITICAL(&relayMux);
  }
};

// ------------------------------------------------------------------
// 433 MHz callback - runs in the radio task; same idea as the BLE callback
// ------------------------------------------------------------------
static void relayOnRf433(uint8_t profile, const uint8_t* data, uint8_t len, int8_t rssi) {
  const Rf433Profile* p = rf433Profile(profile);
  if (!p || (size_t)p->idOffset + p->idLen > len) return;     // too short to carry an ID
  if (len > WS_MAX_DATA) len = WS_MAX_DATA;
  uint32_t now = millis();

  portENTER_CRITICAL(&relayMux);
  int idx = slot433(profile, data, len, now);
  Tracked433& t = tracked433[idx];
  t.profile = profile;
  if (t.hits < 255) t.hits++;
  memcpy(t.data, data, len);
  t.len    = len;
  t.rssi   = rssi;
  t.seenMs = now;
  t.dirty  = true;
  portEXIT_CRITICAL(&relayMux);
}

// ------------------------------------------------------------------
// Forwarding (runs in its own task, so it is not held up by the blocking BLE scan slices)
// ------------------------------------------------------------------
// Send rules shared by both tables: new data goes out at most every RELAY_MIN_FWD_MS; with
// RELAY.resend the latest reading is also re-sent every RELAY_RESEND_MS while it is younger
// than RELAY_MAX_RESEND_AGE.
static SendKind sendKind(bool dirty, uint32_t now, uint32_t seenMs, uint32_t lastSentMs, bool resendOk) {
  if (lastSentMs != 0 && now - lastSentMs < RELAY_MIN_FWD_MS) return SEND_NONE;
  if (dirty) return SEND_NEW;
  if (RELAY.resend && resendOk && lastSentMs != 0 && now - lastSentMs >= RELAY_RESEND_MS &&
      now - seenMs < RELAY_MAX_RESEND_AGE)
    return SEND_RESEND;
  return SEND_NONE;
}

static void forwardBle() {
  uint32_t now = millis();
  for (size_t i = 0; i < MAX_TRACK; i++) {
    WsSensorPkt pkt;
    SendKind kind = SEND_NONE;
    uint32_t seenMs = 0;

    portENTER_CRITICAL(&relayMux);
    Tracked& t = tracked[i];
    if (t.used) kind = sendKind(t.dirty, now, t.seenMs, t.lastSentMs, t.len > 0);
    if (kind != SEND_NONE) {
      memset(&pkt, 0, sizeof(pkt));
      wsInitHdr(pkt.h, WS_PKT_SENSOR);
      memcpy(pkt.mac, t.mac, 6);
      pkt.rssi   = t.rssi;
      pkt.family = t.family;
      pkt.ageMs  = now - t.seenMs;
      memcpy(pkt.name, t.name, WS_DEV_NAME_LEN);
      pkt.len    = t.len;
      memcpy(pkt.data, t.data, t.len);
      seenMs = t.seenMs;
    }
    portEXIT_CRITICAL(&relayMux);

    if (kind == SEND_NONE) continue;
    if (!relaySend((const uint8_t*)&pkt, offsetof(WsSensorPkt, data) + pkt.len)) {
      sendFailed = sendFailed + 1;      // stays dirty: tried again on the next pass
      continue;
    }
    portENTER_CRITICAL(&relayMux);
    if (memcmp(tracked[i].mac, pkt.mac, 6) == 0) {
      if (tracked[i].seenMs == seenMs) tracked[i].dirty = false;   // nothing newer came in meanwhile
      tracked[i].lastSentMs = now;
    }
    portEXIT_CRITICAL(&relayMux);
    forwardedTotal = forwardedTotal + 1;
    if (kind == SEND_RESEND) resentTotal = resentTotal + 1;
    else if (verbose) {
      char nm[WS_DEV_NAME_LEN + 1];
      memcpy(nm, pkt.name, WS_DEV_NAME_LEN);
      nm[WS_DEV_NAME_LEN] = 0;
      relayCon.printf("fwd BLE %s %s rssi=%d len=%u age=%lums%s%s\n", relayMacStr(pkt.mac).c_str(),
                      familyName((TpmsFamily)pkt.family), pkt.rssi, pkt.len, (unsigned long)pkt.ageMs,
                      nm[0] ? " name=" : "", nm);
    }
  }
}

static void forward433() {
  static uint32_t windowStart = 0;
  static uint32_t sentInWindow = 0;
  static size_t   rr = 0;            // round-robin start, so a busy slot cannot starve the others
  uint32_t now = millis();
  if (now - windowStart >= 1000) { windowStart = now; sentInWindow = 0; }

  // Pass 0 sends new frames, pass 1 re-sends: under the cap, new data goes first
  for (int pass = 0; pass < 2; pass++) {
    for (size_t k = 0; k < MAX_TRACK_433; k++) {
      size_t i = (rr + k) % MAX_TRACK_433;
      WsRf433Pkt pkt;
      SendKind kind = SEND_NONE;
      bool capped = false;
      uint32_t seenMs = 0;

      portENTER_CRITICAL(&relayMux);
      Tracked433& t = tracked433[i];
      // Only IDs heard more than once are re-sent: one-off IDs are usually noise
      if (t.used) kind = sendKind(t.dirty, now, t.seenMs, t.lastSentMs, t.hits >= 2);
      if (kind != (pass == 0 ? SEND_NEW : SEND_RESEND)) {
        kind = SEND_NONE;
      } else if (sentInWindow >= RF433_MAX_FWD_PER_S) {
        capped = (kind == SEND_NEW);    // new frame stays dirty and goes out in a later window
        kind = SEND_NONE;
      } else {
        memset(&pkt, 0, sizeof(pkt));
        wsInitHdr(pkt.h, WS_PKT_RF433);
        pkt.profile = t.profile;
        pkt.rssi    = t.rssi;
        pkt.ageMs   = now - t.seenMs;
        pkt.len     = t.len;
        memcpy(pkt.data, t.data, t.len);
        seenMs = t.seenMs;
        sentInWindow++;
      }
      portEXIT_CRITICAL(&relayMux);

      if (capped) dropped433 = dropped433 + 1;
      if (kind == SEND_NONE) continue;
      if (!relaySend((const uint8_t*)&pkt, offsetof(WsRf433Pkt, data) + pkt.len)) {
        sendFailed = sendFailed + 1;
        continue;
      }
      portENTER_CRITICAL(&relayMux);
      if (tracked433[i].used && tracked433[i].seenMs == seenMs) tracked433[i].dirty = false;
      tracked433[i].lastSentMs = now;
      portEXIT_CRITICAL(&relayMux);
      forwardedTotal = forwardedTotal + 1;
      forwarded433 = forwarded433 + 1;
      if (kind == SEND_RESEND) resentTotal = resentTotal + 1;
      else if (verbose) relayCon.printf("fwd 433 %s rssi=%d len=%u age=%lums data=%s\n",
                                        rf433Key(pkt.profile, pkt.data, pkt.len).c_str(), pkt.rssi, pkt.len,
                                        (unsigned long)pkt.ageMs, relayHex(pkt.data, pkt.len).c_str());
    }
  }
  rr = (rr + 1) % MAX_TRACK_433;
}

static void sendHeartbeat() {
  uint32_t now = millis();
  uint8_t  seen = 0;
  bool     any = false;
  uint32_t newestAge = 0;

  portENTER_CRITICAL(&relayMux);
  for (size_t i = 0; i < MAX_TRACK + MAX_TRACK_433; i++) {
    bool used; uint32_t seenMs; bool tpms;
    if (i < MAX_TRACK) { used = tracked[i].used; seenMs = tracked[i].seenMs; tpms = tracked[i].family != FAM_NONE; }
    else               { used = tracked433[i - MAX_TRACK].used; seenMs = tracked433[i - MAX_TRACK].seenMs; tpms = true; }
    if (!used || !tpms) continue;      // with the filter off, other devices are not "sensors"
    uint32_t age = now - seenMs;
    if (age < SEEN_WINDOW_MS && seen < 255) seen++;
    if (!any || age < newestAge) { newestAge = age; any = true; }
  }
  portEXIT_CRITICAL(&relayMux);

  WsHeartbeat hb;
  memset(&hb, 0, sizeof(hb));
  wsInitHdr(hb.h, WS_PKT_HEARTBEAT);
  hb.uptimeS      = now / 1000;
  hb.forwarded    = forwardedTotal;
  hb.sensorsSeen  = seen;
  uint32_t ageS   = newestAge / 1000;
  hb.lastTpmsAgeS = any ? (uint16_t)(ageS > 65534 ? 65534 : ageS) : 0xFFFF;
  hb.supplyMv     = readSupplyMv();
  hb.flags        = ((bleOk && (radioMode & WS_RADIO_BLE)) ? WS_FLAG_BLE_OK : 0) |
                    (rf433Ok() ? WS_FLAG_RF433_OK : 0) |
                    (relayFilter ? 0 : WS_FLAG_FILTER_OFF);
  hb.role         = RELAY.role;
  strncpy(hb.name, RELAY.name, WS_NAME_LEN);
  hb.radioMode    = radioMode;
  hb.rfProfile    = rf433ActiveProfile();
  if (!relaySend((const uint8_t*)&hb, sizeof(hb))) sendFailed = sendFailed + 1;
}

static void relayFwdTask(void*) {
  uint32_t lastHb = 0;
  for (;;) {
    forwardBle();
    forward433();
    uint32_t now = millis();
    if (lastHb == 0 || now - lastHb >= RELAY.heartbeatMs) {
      lastHb = now;
      sendHeartbeat();
    }
    vTaskDelay(pdMS_TO_TICKS(RELAY_FWD_TICK_MS));
  }
}

// ------------------------------------------------------------------
// Commands (from Serial or from the display unit)
// ------------------------------------------------------------------
static String relayNextWord(String& rest) {
  rest.trim();
  int sp = rest.indexOf(' ');
  String w;
  if (sp < 0) { w = rest; rest = ""; }
  else        { w = rest.substring(0, sp); rest = rest.substring(sp + 1); rest.trim(); }
  return w;
}

static void printRadio() {
  relayCon.printf("Radio mode    : %s\n", wsRadioModeName(radioMode));
  relayCon.printf("TPMS filter   : %s\n", relayFilter ? "ON" : "OFF (forwarding every BLE device)");
  relayCon.printf("BLE scanner   : %s\n", !(radioMode & WS_RADIO_BLE) ? "off" : (bleOk ? "scanning" : "FAULT"));
  rf433PrintStatus(relayCon);
}

static void printStatus() {
  uint32_t now = millis();
  relayCon.printf("%s \"%s\"  up %lus  radios %s  filter %s  verbose %s\n", RELAY.unitName, RELAY.name,
                  (unsigned long)(now / 1000), wsRadioModeName(radioMode), relayFilter ? "on" : "OFF",
                  verbose ? "on" : "off");
  relayCon.printf("Forwarded %lu packets (%lu re-sends, %lu on 433 MHz, %lu held back by the 433 rate cap, %lu not sent)\n",
                  (unsigned long)forwardedTotal, (unsigned long)resentTotal, (unsigned long)forwarded433,
                  (unsigned long)dropped433, (unsigned long)sendFailed);
  relayCon.printf("433 MHz       : %s, %lu frames\n", rf433StateName(rf433State()), (unsigned long)rf433Frames());
  relayPrintLink(relayCon);

  static Tracked    b[MAX_TRACK];       // static: too big for loop()'s stack
  static Tracked433 r[MAX_TRACK_433];
  portENTER_CRITICAL(&relayMux);
  memcpy(b, tracked, sizeof(b));
  memcpy(r, tracked433, sizeof(r));
  portEXIT_CRITICAL(&relayMux);

  bool any = false;
  for (size_t i = 0; i < MAX_TRACK; i++) {
    if (!b[i].used || now - b[i].seenMs >= SEEN_WINDOW_MS) continue;
    any = true;
    char nm[WS_DEV_NAME_LEN + 1];
    memcpy(nm, b[i].name, WS_DEV_NAME_LEN);
    nm[WS_DEV_NAME_LEN] = 0;
    relayCon.printf("  BLE %-22s %4d  %-16s %3lus ago  %s\n", relayMacStr(b[i].mac).c_str(), b[i].rssi,
                    familyName((TpmsFamily)b[i].family), (unsigned long)((now - b[i].seenMs) / 1000), nm);
  }
  for (size_t i = 0; i < MAX_TRACK_433; i++) {
    if (!r[i].used || now - r[i].seenMs >= SEEN_WINDOW_MS) continue;
    any = true;
    relayCon.printf("  433 %-22s %4d  data=%s  %lus ago\n", rf433Key(r[i].profile, r[i].data, r[i].len).c_str(),
                    r[i].rssi, relayHex(r[i].data, r[i].len).c_str(), (unsigned long)((now - r[i].seenMs) / 1000));
  }
  if (!any) relayCon.println("  Nothing heard in the last 60 s.");
}

static void relayPrintHelp() {
  relayCon.println(F("Commands: radio [ble|433|both] | radio profile <idx> | filter [on|off] | status |\n"
                     "          verbose on|off | restart | help"));
}

static void relayHandleCommand(String line) {
  line.trim();
  if (line.length() == 0) return;
  String rest = line;
  String cmd = relayNextWord(rest);
  cmd.toLowerCase();

  if (cmd == "radio") {
    String sub = relayNextWord(rest);
    sub.toLowerCase();
    if (sub.length() == 0) { printRadio(); return; }
    if (sub == "profile") {
      int idx = rest.toInt();
      if (rest.length() == 0 || !isDigit(rest[0]) || idx >= RF433_PROFILE_COUNT) {
        relayCon.printf("Bad profile - use 0..%u\n", (unsigned)(RF433_PROFILE_COUNT - 1));
        return;
      }
      relayApplyRadio(0, (uint8_t)idx);
      relayCon.printf("433 MHz profile %d: %s\n", idx, RF433_PROFILES[idx].name);
      return;
    }
    uint8_t m = wsParseRadioMode(sub);
    if (!m) { relayCon.println("Usage: radio [ble|433|both] | radio profile <idx>"); return; }
    relayApplyRadio(m, 0xFF);
    relayCon.printf("Radio mode %s (saved)\n", wsRadioModeName(m));
  }
  else if (cmd == "status") printStatus();
  else if (cmd == "filter") {
    rest.toLowerCase();
    if (rest == "on" || rest == "off") relayApplyFilter(rest == "on");
    else if (rest.length()) { relayCon.println("Usage: filter [on|off]"); return; }
    relayCon.printf("TPMS filter %s (%s)\n", relayFilter ? "ON" : "OFF",
                    relayFilter ? "only recognised TPMS sensors are forwarded"
                                : "every BLE device is forwarded");
  }
  else if (cmd == "verbose") {
    rest.toLowerCase();
    if (rest == "on" || rest == "off") verbose = (rest == "on");
    relayCon.printf("Verbose %s\n", verbose ? "ON" : "OFF");
  }
  else if (cmd == "restart") {
    relayCon.println("Restarting...");
    if (conLock) { xSemaphoreTake(conLock, portMAX_DELAY); conFlush(WS_TEXT_END); xSemaphoreGive(conLock); }
    delay(300);
    ESP.restart();
  }
  else if (cmd == "help") relayPrintHelp();
  else relayCon.println("Unknown command. Type 'help'.");
}

// Runs a command from the display unit; its output goes back to it, then an end marker
static void relayRunRemote(uint8_t id, const char* text) {
  xSemaphoreTake(conLock, portMAX_DELAY);
  conLen = 0;
  conTag = id;
  xSemaphoreGive(conLock);
  Serial.printf("> %s   (from the display unit)\n", text);
  relayHandleCommand(String(text));
  xSemaphoreTake(conLock, portMAX_DELAY);
  conFlush(WS_TEXT_END);
  conTag = 0;
  xSemaphoreGive(conLock);
}

static void relayPollSerial() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (lineBuf.length()) { relayHandleCommand(lineBuf); lineBuf = ""; }
    } else if (lineBuf.length() < 120) {
      lineBuf += c;
    }
  }
}

static void relayServiceRemote() {
  uint8_t id = 0;
  char text[WS_CMD_MAX + 1];
  portENTER_CRITICAL(&relayMux);
  if (cmdPendingId) {
    id = cmdPendingId;
    memcpy(text, cmdPendingText, sizeof(text));
    cmdPendingId = 0;
  }
  portEXIT_CRITICAL(&relayMux);
  if (id) relayRunRemote(id, text);
}

// ------------------------------------------------------------------
// Entry points for the sketch
// ------------------------------------------------------------------
static void relayBegin() {
  conLock = xSemaphoreCreateMutex();
  relayLoadSettings();
  // BLE is set up even when switched off, so "radio ble|both" works without a reboot
  BLEDevice::init("");
  pScan = BLEDevice::getScan();
  pScan->setAdvertisedDeviceCallbacks(new RelayAdvCallbacks(), true);  // want duplicates (repeat adverts)
  pScan->setActiveScan(false);
  pScan->setInterval(BLE_INTERVAL_MS);
  pScan->setWindow(BLE_WINDOW_MS);   // <100% duty leaves radio time for ESP-NOW
  bleOk = (pScan != nullptr);

  rf433Begin(relayOnRf433, radioMode & WS_RADIO_433, rf433ActiveProfile());
  xTaskCreate(relayFwdTask, "relayfwd", 4096, nullptr, 2, nullptr);
  Serial.printf("Radio mode %s, TPMS filter %s\n", wsRadioModeName(radioMode), relayFilter ? "on" : "OFF");
}

// One pass: commands (serial and remote), then a BLE scan slice (blocks ~1 s)
static void relayLoop() {
  static uint32_t lastStatus = 0;

  relayPollSerial();
  relayServiceRemote();

  if ((radioMode & WS_RADIO_BLE) && bleOk) {
    pScan->start(SCAN_WINDOW_SEC, false);   // blocking slice; forwarding and 433 run in their own tasks
    pScan->clearResults();
  } else {
    delay(50);
  }

  uint32_t now = millis();
  if (now - lastStatus >= 15000) {          // local serial only (not sent to the display)
    lastStatus = now;
    Serial.printf("[%lus] forwarded=%lu radios=%s 433=%s\n", (unsigned long)(now / 1000),
                  (unsigned long)forwardedTotal, wsRadioModeName(radioMode), rf433StateName(rf433State()));
  }
}
