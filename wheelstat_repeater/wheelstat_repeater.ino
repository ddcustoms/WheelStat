/*
  WheelStat repeater - runs in the caravan on a plain ESP32 (e.g. WROOM-32) or an ESP32-C3.

  Listens for TPMS sensors on BLE (same recognition rules as the display unit) and/or
  433 MHz (CC1101), and forwards what it hears RAW over ESP-NOW to the display unit, which
  does all decoding and alarms. It also broadcasts a heartbeat every 5 s, which the display
  unit uses to detect the repeater, auto-enable repeater mode and show the repeater's status.

  Setup:
    1. Flash this, open the Serial Monitor (115200, newline) and note the "Repeater MAC".
    2. On the display unit run:  repeater scan   (lists WheelStat repeaters in range, by name)
                                 repeater add <idx>
       or:                       repeater mac <MAC printed here>
    3. Keep wheelstat_proto.h, wheelstat_filter.h and wheelstat_433.h identical on both units.

  Serial commands:
    radio                 show radio mode and 433 MHz receiver status
    radio ble|433|both    choose the radios to listen on (saved in flash)
    radio profile <idx>   choose the 433 MHz profile (saved in flash)
    status                forwarding counters and the sensors heard recently
    verbose on|off        print every forwarded packet
    help

  Building without RadioLib: uncomment the WS_ENABLE_433 line below.
*/

// #define WS_ENABLE_433 0   // uncomment to build without RadioLib (433 MHz support disabled)

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include <Preferences.h>
#include "wheelstat_filter.h"
#include "wheelstat_proto.h"
#include "wheelstat_433.h"

// ------------------------------------------------------------------
// Config
// ------------------------------------------------------------------
static const char*    REPEATER_NAME       = "Caravan";  // shown on the display unit (max 12 characters)
static const uint32_t SERIAL_BAUD         = 115200;
static const uint32_t HEARTBEAT_MS        = 5000;   // display unit treats ~15 s of silence as "lost"
static const uint32_t MIN_FWD_INTERVAL_MS = 1500;   // forward each sensor at most this often
// ESP-NOW broadcasts are not acknowledged, so a lost packet would leave the display unit
// without that reading until the sensor transmits again (a minute or more for some sensors).
// The latest reading of every sensor is therefore re-sent this often, carrying its true age,
// so it never looks fresher than it is; the display unit ignores copies it already has.
static const uint32_t RESEND_MS           = 10000;
static const uint32_t MAX_RESEND_AGE_MS   = 300000; // stop re-sending readings older than this (5 min)
static const uint32_t RF433_MAX_FWD_PER_S = 5;      // cap on 433 packets per second (noise makes junk IDs)
static const uint32_t SEEN_WINDOW_MS      = 60000;  // "sensors seen" counts sensors heard in the last 60 s
static const int      SCAN_WINDOW_SEC     = 1;      // blocking BLE scan slice; forwarding runs between slices
static const uint16_t BLE_INTERVAL_MS     = 100;
static const uint16_t BLE_WINDOW_MS       = 70;
static const size_t   MAX_TRACK           = 24;     // distinct BLE sensors tracked at once
static const size_t   MAX_TRACK_433       = 16;     // distinct 433 MHz IDs tracked at once

static const uint8_t BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// ------------------------------------------------------------------
// State
// ------------------------------------------------------------------
struct Tracked {                   // latest advert of one BLE sensor
  bool     used       = false;
  bool     dirty      = false;     // new data not yet forwarded
  uint8_t  mac[6]     = {0};
  uint8_t  family     = FAM_NONE;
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

// Declared up here (not next to sendKind()) because the Arduino IDE puts its generated
// function prototypes above the first function, and they need this type.
enum SendKind : uint8_t { SEND_NONE = 0, SEND_NEW, SEND_RESEND };

Tracked      tracked[MAX_TRACK];
Tracked433   tracked433[MAX_TRACK_433];
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
BLEScan*     pScan = nullptr;
Preferences  prefs;
uint32_t     forwardedTotal = 0;
uint32_t     resentTotal    = 0;    // of which periodic re-sends of an unchanged reading
uint32_t     forwarded433   = 0;
uint32_t     dropped433     = 0;    // 433 packets held back by the rate cap
bool         bleOk          = false;
bool         verbose        = true;
uint8_t      radioMode      = WS_RADIO_BLE;
String       lineBuf;

// ------------------------------------------------------------------
// Helpers
// ------------------------------------------------------------------
bool parseMac(const String& s, uint8_t* out) {
  if (s.length() != 17) return false;
  for (int i = 0; i < 6; i++)
    out[i] = (uint8_t)strtoul(s.substring(i * 3, i * 3 + 2).c_str(), nullptr, 16);
  return true;
}

String macStr(const uint8_t* m) {
  char b[18];
  snprintf(b, sizeof(b), "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(b);
}

String toHex(const uint8_t* d, size_t n) {
  String s;
  char b[4];
  for (size_t i = 0; i < n; i++) { snprintf(b, sizeof(b), "%02x", d[i]); s += b; }
  return s;
}

// Placeholder: wire a resistor divider to an ADC pin and return mV at the supply here.
uint16_t readSupplyMv() { return 0; }

void loadSettings() {
  prefs.begin("wheelstat", true);
  uint8_t m = prefs.getUChar("radio", WS_RADIO_BLE);
  radioMode = (m & (WS_RADIO_BLE | WS_RADIO_433)) ? (m & (WS_RADIO_BLE | WS_RADIO_433)) : WS_RADIO_BLE;
  uint8_t p = prefs.getUChar("rfprof", 0);
  prefs.end();
  rf433SetProfile(p < RF433_PROFILE_COUNT ? p : 0);
}

void saveSettings() {
  prefs.begin("wheelstat", false);
  prefs.putUChar("radio", radioMode);
  prefs.putUChar("rfprof", rf433ActiveProfile());
  prefs.end();
}

// Slot for a sensor: its own, else a free one, else the stalest (table full). Call with mux held.
int slotBle(const uint8_t* mac, uint32_t now) {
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

int slot433(uint8_t profile, const uint8_t* data, uint8_t len, uint32_t now) {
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
// BLE callback - just records the latest advert per sensor (keeps the callback fast)
// ------------------------------------------------------------------
class AdvCallbacks : public BLEAdvertisedDeviceCallbacks {
  void onResult(BLEAdvertisedDevice dev) override {
    if (!dev.haveManufacturerData()) return;
    auto md = dev.getManufacturerData();
    size_t n = md.length();
    if (n == 0) return;
    if (n > WS_MAX_DATA) n = WS_MAX_DATA;
    uint8_t mfg[WS_MAX_DATA];
    memcpy(mfg, (const uint8_t*)md.c_str(), n);

    String addr = String(dev.getAddress().toString().c_str());
    addr.toLowerCase();

    TpmsFamily fam = FAM_NONE;
    if (!isKnownTpmsSensor(dev, addr, mfg, n, &fam)) return;

    uint8_t mac[6];
    if (!parseMac(addr, mac)) return;
    int8_t   rssi = (int8_t)dev.getRSSI();
    uint32_t now  = millis();

    portENTER_CRITICAL(&mux);
    int idx = slotBle(mac, now);
    Tracked& t = tracked[idx];
    memcpy(t.mac, mac, 6);
    memcpy(t.data, mfg, n);
    t.len    = (uint8_t)n;
    t.family = (uint8_t)fam;
    t.rssi   = rssi;
    t.seenMs = now;
    t.dirty  = true;
    portEXIT_CRITICAL(&mux);
  }
};

// ------------------------------------------------------------------
// 433 MHz callback - runs in the radio task; same idea as the BLE callback
// ------------------------------------------------------------------
void onRf433(uint8_t profile, const uint8_t* data, uint8_t len, int8_t rssi) {
  const Rf433Profile* p = rf433Profile(profile);
  if (!p || (size_t)p->idOffset + p->idLen > len) return;     // too short to carry an ID
  if (len > WS_MAX_DATA) len = WS_MAX_DATA;
  uint32_t now = millis();

  portENTER_CRITICAL(&mux);
  int idx = slot433(profile, data, len, now);
  Tracked433& t = tracked433[idx];
  t.profile = profile;
  if (t.hits < 255) t.hits++;
  memcpy(t.data, data, len);
  t.len    = len;
  t.rssi   = rssi;
  t.seenMs = now;
  t.dirty  = true;
  portEXIT_CRITICAL(&mux);
}

// ------------------------------------------------------------------
// ESP-NOW sending (broadcast: no pairing needed on this side)
// ------------------------------------------------------------------
bool startEspNow() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(WS_NOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed");
    return false;
  }
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BROADCAST_MAC, 6);
  peer.channel = 0;                 // 0 = use the current channel
  peer.ifidx   = WIFI_IF_STA;
  peer.encrypt = false;
  if (esp_now_add_peer(&peer) != ESP_OK) {
    Serial.println("Failed to add broadcast peer");
    return false;
  }
  return true;
}

// Send rules shared by both tables: new data goes out at most every MIN_FWD_INTERVAL_MS; the
// latest reading is also re-sent every RESEND_MS while it is younger than MAX_RESEND_AGE_MS.
SendKind sendKind(bool dirty, uint32_t now, uint32_t seenMs, uint32_t lastSentMs, bool resendOk) {
  if (lastSentMs != 0 && now - lastSentMs < MIN_FWD_INTERVAL_MS) return SEND_NONE;
  if (dirty) return SEND_NEW;
  if (resendOk && lastSentMs != 0 && now - lastSentMs >= RESEND_MS && now - seenMs < MAX_RESEND_AGE_MS)
    return SEND_RESEND;
  return SEND_NONE;
}

void forwardBle() {
  uint32_t now = millis();
  for (size_t i = 0; i < MAX_TRACK; i++) {
    WsSensorPkt pkt;
    SendKind kind = SEND_NONE;

    portENTER_CRITICAL(&mux);
    Tracked& t = tracked[i];
    if (t.used) kind = sendKind(t.dirty, now, t.seenMs, t.lastSentMs, true);
    if (kind != SEND_NONE) {
      memset(&pkt, 0, sizeof(pkt));
      wsInitHdr(pkt.h, WS_PKT_SENSOR);
      memcpy(pkt.mac, t.mac, 6);
      pkt.rssi   = t.rssi;
      pkt.family = t.family;
      pkt.ageMs  = now - t.seenMs;
      pkt.len    = t.len;
      memcpy(pkt.data, t.data, t.len);
      t.dirty = false;
      t.lastSentMs = now;
    }
    portEXIT_CRITICAL(&mux);

    if (kind == SEND_NONE) continue;
    esp_now_send(BROADCAST_MAC, (const uint8_t*)&pkt, offsetof(WsSensorPkt, data) + pkt.len);
    forwardedTotal++;
    if (kind == SEND_RESEND) resentTotal++;
    else if (verbose) Serial.printf("fwd BLE %s %s rssi=%d len=%u age=%lums\n", macStr(pkt.mac).c_str(),
                                    familyName((TpmsFamily)pkt.family), pkt.rssi, pkt.len, (unsigned long)pkt.ageMs);
  }
}

void forward433() {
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

      portENTER_CRITICAL(&mux);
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
        t.dirty = false;
        t.lastSentMs = now;
        sentInWindow++;
      }
      portEXIT_CRITICAL(&mux);

      if (capped) dropped433++;
      if (kind == SEND_NONE) continue;
      esp_now_send(BROADCAST_MAC, (const uint8_t*)&pkt, offsetof(WsRf433Pkt, data) + pkt.len);
      forwardedTotal++;
      forwarded433++;
      if (kind == SEND_RESEND) resentTotal++;
      else if (verbose) Serial.printf("fwd 433 %s rssi=%d len=%u age=%lums data=%s\n",
                                      rf433Key(pkt.profile, pkt.data, pkt.len).c_str(), pkt.rssi, pkt.len,
                                      (unsigned long)pkt.ageMs, toHex(pkt.data, pkt.len).c_str());
    }
  }
  rr = (rr + 1) % MAX_TRACK_433;
}

void sendHeartbeat() {
  uint32_t now = millis();
  uint8_t  seen = 0;
  bool     any = false;
  uint32_t newestAge = 0;

  portENTER_CRITICAL(&mux);
  for (size_t i = 0; i < MAX_TRACK + MAX_TRACK_433; i++) {
    bool used; uint32_t seenMs;
    if (i < MAX_TRACK) { used = tracked[i].used; seenMs = tracked[i].seenMs; }
    else               { used = tracked433[i - MAX_TRACK].used; seenMs = tracked433[i - MAX_TRACK].seenMs; }
    if (!used) continue;
    uint32_t age = now - seenMs;
    if (age < SEEN_WINDOW_MS && seen < 255) seen++;
    if (!any || age < newestAge) { newestAge = age; any = true; }
  }
  portEXIT_CRITICAL(&mux);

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
                    (rf433Ok() ? WS_FLAG_RF433_OK : 0);
  hb.role         = WS_ROLE_REPEATER;     // identifies this as a WheelStat repeater
  strncpy(hb.name, REPEATER_NAME, WS_NAME_LEN);
  hb.radioMode    = radioMode;
  esp_now_send(BROADCAST_MAC, (const uint8_t*)&hb, sizeof(hb));
}

// ------------------------------------------------------------------
// Serial commands
// ------------------------------------------------------------------
String nextWord(String& rest) {
  rest.trim();
  int sp = rest.indexOf(' ');
  String w;
  if (sp < 0) { w = rest; rest = ""; }
  else        { w = rest.substring(0, sp); rest = rest.substring(sp + 1); rest.trim(); }
  return w;
}

void printRadio() {
  Serial.printf("Radio mode    : %s\n", wsRadioModeName(radioMode));
  Serial.printf("BLE scanner   : %s\n", !(radioMode & WS_RADIO_BLE) ? "off" : (bleOk ? "scanning" : "FAULT"));
  rf433PrintStatus(Serial);
}

void printStatus() {
  uint32_t now = millis();
  Serial.printf("Repeater \"%s\"  MAC %s  up %lus  radios %s\n", REPEATER_NAME, WiFi.macAddress().c_str(),
                (unsigned long)(now / 1000), wsRadioModeName(radioMode));
  Serial.printf("Forwarded %lu packets (%lu re-sends, %lu on 433 MHz, %lu held back by the 433 rate cap)\n",
                (unsigned long)forwardedTotal, (unsigned long)resentTotal, (unsigned long)forwarded433,
                (unsigned long)dropped433);

  Tracked    b[MAX_TRACK];
  Tracked433 r[MAX_TRACK_433];
  portENTER_CRITICAL(&mux);
  memcpy(b, tracked, sizeof(b));
  memcpy(r, tracked433, sizeof(r));
  portEXIT_CRITICAL(&mux);

  bool any = false;
  for (size_t i = 0; i < MAX_TRACK; i++) {
    if (!b[i].used || now - b[i].seenMs >= SEEN_WINDOW_MS) continue;
    any = true;
    Serial.printf("  BLE %-22s %4d  %-16s %lus ago\n", macStr(b[i].mac).c_str(), b[i].rssi,
                  familyName((TpmsFamily)b[i].family), (unsigned long)((now - b[i].seenMs) / 1000));
  }
  for (size_t i = 0; i < MAX_TRACK_433; i++) {
    if (!r[i].used || now - r[i].seenMs >= SEEN_WINDOW_MS) continue;
    any = true;
    Serial.printf("  433 %-22s %4d  data=%s  %lus ago\n", rf433Key(r[i].profile, r[i].data, r[i].len).c_str(),
                  r[i].rssi, toHex(r[i].data, r[i].len).c_str(), (unsigned long)((now - r[i].seenMs) / 1000));
  }
  if (!any) Serial.println("  No sensors heard in the last 60 s.");
}

void printHelp() {
  Serial.println(F("Commands: radio [ble|433|both] | radio profile <idx> | status | verbose on|off | help"));
}

void handleCommand(String line) {
  line.trim();
  if (line.length() == 0) return;
  String rest = line;
  String cmd = nextWord(rest);
  cmd.toLowerCase();

  if (cmd == "radio") {
    String sub = nextWord(rest);
    sub.toLowerCase();
    if (sub.length() == 0) { printRadio(); return; }
    if (sub == "profile") {
      int idx = rest.toInt();
      if (rest.length() == 0 || !isDigit(rest[0]) || idx >= RF433_PROFILE_COUNT || !rf433SetProfile((uint8_t)idx)) {
        Serial.printf("Bad profile - use 0..%u\n", (unsigned)(RF433_PROFILE_COUNT - 1));
        return;
      }
      saveSettings();
      Serial.printf("433 MHz profile %d: %s\n", idx, RF433_PROFILES[idx].name);
      return;
    }
    uint8_t m = wsParseRadioMode(sub);
    if (!m) { Serial.println("Usage: radio [ble|433|both] | radio profile <idx>"); return; }
    radioMode = m;
    rf433SetEnabled(m & WS_RADIO_433);
    saveSettings();
    Serial.printf("Radio mode %s (saved)\n", wsRadioModeName(m));
  }
  else if (cmd == "status") printStatus();
  else if (cmd == "verbose") {
    rest.toLowerCase();
    if (rest == "on" || rest == "off") verbose = (rest == "on");
    Serial.printf("Verbose %s\n", verbose ? "ON" : "OFF");
  }
  else if (cmd == "help") printHelp();
  else Serial.println("Unknown command. Type 'help'.");
}

void pollSerial() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (lineBuf.length()) { handleCommand(lineBuf); lineBuf = ""; }
    } else if (lineBuf.length() < 120) {
      lineBuf += c;
    }
  }
}

// ------------------------------------------------------------------
// Arduino entry points
// ------------------------------------------------------------------
void setup() {
  Serial.begin(SERIAL_BAUD);
  delay(300);
  Serial.println("\nWheelStat repeater");

  loadSettings();
  bool nowOk = startEspNow();
  Serial.printf("Repeater \"%s\"  MAC: %s   (channel %d, net id 0x%02X)\n",
                REPEATER_NAME, WiFi.macAddress().c_str(), WS_NOW_CHANNEL, WS_NOW_NET_ID);
  if (!nowOk) Serial.println("WARNING: ESP-NOW not running - nothing will be forwarded");

  // BLE is set up even when switched off, so "radio ble|both" works without a reboot
  BLEDevice::init("");
  pScan = BLEDevice::getScan();
  pScan->setAdvertisedDeviceCallbacks(new AdvCallbacks(), true);  // want duplicates (repeat adverts)
  pScan->setActiveScan(false);
  pScan->setInterval(BLE_INTERVAL_MS);
  pScan->setWindow(BLE_WINDOW_MS);   // <100% duty leaves radio time for ESP-NOW
  bleOk = (pScan != nullptr);

  rf433Begin(onRf433, radioMode & WS_RADIO_433, rf433ActiveProfile());
  Serial.printf("Radio mode %s\n", wsRadioModeName(radioMode));
  printHelp();
}

void loop() {
  static uint32_t lastHb = 0;
  static uint32_t lastStatus = 0;

  pollSerial();

  if ((radioMode & WS_RADIO_BLE) && bleOk) {
    pScan->start(SCAN_WINDOW_SEC, false);   // blocking slice; 433 frames keep arriving in their own task
    pScan->clearResults();
  } else {
    delay(50);
  }

  forwardBle();
  forward433();

  uint32_t now = millis();
  if (now - lastHb >= HEARTBEAT_MS) {
    lastHb = now;
    sendHeartbeat();
  }
  if (now - lastStatus >= 15000) {
    lastStatus = now;
    Serial.printf("[%lus] forwarded=%lu radios=%s 433=%s\n", (unsigned long)(now / 1000),
                  (unsigned long)forwardedTotal, wsRadioModeName(radioMode), rf433StateName(rf433State()));
  }
}
