#pragma once
#include <Arduino.h>
#include "wheelstat_filter.h"
#include "wheelstat_proto.h"

// WheelStat 433 MHz receiver (CC1101 via RadioLib), shared by the display unit
// (wheelstat_scanner), the repeater (wheelstat_repeater) and the RF unit (wheelstat_rfunit).
// Keep all copies identical.
//
// The CC1101 is driven from its own FreeRTOS task because the BLE scan blocks loop()
// for seconds at a time. The task calls back once per received frame; the callback runs
// in that task, so it must stay short (copy under the mux, handle in loop()).
//
// Needs RadioLib 6.x, 7.x or 8.x (Library Manager: "RadioLib" by Jan Gromes); 8.x changed
// the CC1101 begin()/interrupt API, handled with RADIOLIB_VERSION_MAJOR below.
// Define WS_ENABLE_433 0 before including this file to build without RadioLib;
// the key helpers still work, the radio just reports "not built".

#ifndef WS_ENABLE_433
#define WS_ENABLE_433 1
#endif

#if WS_ENABLE_433
#include <SPI.h>
#include <RadioLib.h>
#endif

// ------------------------------------------------------------------
// Default CC1101 wiring per target. Define any of these before including this file to override.
// GDO0 is the "packet received" interrupt; GDO2 is not used (leave unconnected).
// ------------------------------------------------------------------
#ifndef WS_CC1101_SCK
  #if defined(CONFIG_IDF_TARGET_ESP32C3)
    #define WS_CC1101_SCK   4
    #define WS_CC1101_MISO  5
    #define WS_CC1101_MOSI  6
    #define WS_CC1101_CS    7
    #define WS_CC1101_GDO0  10
  #elif defined(CONFIG_IDF_TARGET_ESP32S3)
    // PLACEHOLDER: the Waveshare ESP32-S3-Touch-LCD-5 uses most GPIOs for the LCD.
    // Check the board schematic for free pins before wiring the CC1101.
    #define WS_CC1101_SCK   12
    #define WS_CC1101_MISO  13
    #define WS_CC1101_MOSI  11
    #define WS_CC1101_CS    10
    #define WS_CC1101_GDO0  9
  #else   // classic ESP32 (WROOM-32): VSPI pins
    #define WS_CC1101_SCK   18
    #define WS_CC1101_MISO  19
    #define WS_CC1101_MOSI  23
    #define WS_CC1101_CS    5
    #define WS_CC1101_GDO0  4
  #endif
#endif

// ------------------------------------------------------------------
// 433 MHz profiles: one CC1101 configuration each. The radio listens on one profile at a
// time ("radio profile <n>"). The profile index travels in WsRf433Pkt and is part of the
// sensor key, so the table must be identical on both units and only ever appended to.
// ------------------------------------------------------------------
struct Rf433Profile {
  const char* name;
  float    freqMHz;
  float    bitrateKbps;
  float    deviationKHz;   // FSK deviation (ignored when ook = true)
  float    rxBwKHz;
  uint16_t syncWord;       // 16-bit sync word, high byte first
  uint8_t  pktLen;         // fixed frame length in bytes after the sync word (max WS_MAX_DATA)
  bool     manchester;     // CC1101 hardware Manchester decoding
  bool     ook;            // true = OOK/ASK, false = 2-FSK
  uint8_t  idOffset;       // where the sensor ID sits in the frame...
  uint8_t  idLen;          // ...and how many bytes it has (1..8)
  TpmsFamily family;       // decoder used for sensors on this profile
};

static const Rf433Profile RF433_PROFILES[] = {
  // PLACEHOLDER template - set to match your sensor. Every RF value here is a guess:
  // work out frequency, modulation, bitrate, sync word and frame length for the actual
  // sensor first (e.g. with an SDR and rtl_433), then fill them in.
  { "433/A template", 433.92f, 19.2f, 40.0f, 203.0f, 0xD391, 10, false, false, 0, 4, FAM_RF433_A },
};
static const uint8_t RF433_PROFILE_COUNT = sizeof(RF433_PROFILES) / sizeof(RF433_PROFILES[0]);

inline const Rf433Profile* rf433Profile(uint8_t idx) {
  return (idx < RF433_PROFILE_COUNT) ? &RF433_PROFILES[idx] : nullptr;
}

// ------------------------------------------------------------------
// Sensor keys: "433:<profile index>:<id hex>", e.g. "433:0:a1b2c3d4" (lowercase hex)
// ------------------------------------------------------------------
inline bool isRf433Key(const String& k) { return k.startsWith("433:"); }

// Builds the key from a received frame; "" if the profile is unknown or the frame is too short
inline String rf433Key(uint8_t profile, const uint8_t* frame, size_t len) {
  const Rf433Profile* p = rf433Profile(profile);
  if (!p || p->idLen == 0 || p->idLen > 8 || (size_t)p->idOffset + p->idLen > len) return "";
  String k = "433:" + String((unsigned)profile) + ":";
  char b[3];
  for (uint8_t i = 0; i < p->idLen; i++) {
    snprintf(b, sizeof(b), "%02x", frame[p->idOffset + i]);
    k += b;
  }
  return k;
}

// Profile index of a well-formed key; false if the key is not valid for the current table
inline bool rf433KeyProfile(const String& k, uint8_t* profile) {
  if (!isRf433Key(k)) return false;
  int c2 = k.indexOf(':', 4);
  if (c2 <= 4 || c2 > 7) return false;                 // 1-3 digit profile index
  int prof = 0;
  for (int i = 4; i < c2; i++) {
    if (!isDigit(k[i])) return false;
    prof = prof * 10 + (k[i] - '0');
  }
  if (prof >= RF433_PROFILE_COUNT) return false;
  const Rf433Profile* p = &RF433_PROFILES[prof];
  int hexLen = (int)k.length() - c2 - 1;
  if (hexLen != p->idLen * 2) return false;           // ID length must match the profile
  for (int i = c2 + 1; i < (int)k.length(); i++) {
    char c = k[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  if (profile) *profile = (uint8_t)prof;
  return true;
}

inline bool rf433KeyValid(const String& k) { return rf433KeyProfile(k, nullptr); }

inline TpmsFamily rf433FamilyFromKey(const String& k) {
  uint8_t prof;
  return rf433KeyProfile(k, &prof) ? RF433_PROFILES[prof].family : FAM_NONE;
}

// Same ID bytes on the same profile = same sensor (used by the repeater to dedupe frames)
inline bool rf433SameSensor(uint8_t profA, const uint8_t* a, size_t lenA,
                            uint8_t profB, const uint8_t* b, size_t lenB) {
  if (profA != profB) return false;
  const Rf433Profile* p = rf433Profile(profA);
  if (!p || (size_t)p->idOffset + p->idLen > lenA || (size_t)p->idOffset + p->idLen > lenB) return false;
  return memcmp(a + p->idOffset, b + p->idOffset, p->idLen) == 0;
}

// ------------------------------------------------------------------
// Radio mode (WS_RADIO_* bitmask), shared by the "radio" command on both units
// ------------------------------------------------------------------
inline const char* wsRadioModeName(uint8_t m) {
  switch (m & (WS_RADIO_BLE | WS_RADIO_433)) {
    case WS_RADIO_BLE:                return "BLE";
    case WS_RADIO_433:                return "433";
    case WS_RADIO_BLE | WS_RADIO_433: return "BOTH";
  }
  return "NONE";
}

// "ble" / "433" / "both" -> mode bits; 0 if not recognised
inline uint8_t wsParseRadioMode(String s) {
  s.trim();
  s.toLowerCase();
  if (s == "ble")  return WS_RADIO_BLE;
  if (s == "433")  return WS_RADIO_433;
  if (s == "both") return WS_RADIO_BLE | WS_RADIO_433;
  return 0;
}

// ------------------------------------------------------------------
// CC1101 task
// ------------------------------------------------------------------
enum Rf433State : uint8_t {
  RF_NOT_BUILT = 0,   // compiled with WS_ENABLE_433 0
  RF_OFF,             // 433 disabled in the radio mode
  RF_STARTING,
  RF_RUNNING,         // CC1101 found and listening
  RF_NOT_FOUND,       // no CC1101 answered on SPI (retried every 10 s)
  RF_ERROR,           // CC1101 found but rejected a setting (see lastErr)
};

inline const char* rf433StateName(Rf433State s) {
  switch (s) {
    case RF_NOT_BUILT: return "not built (WS_ENABLE_433 0)";
    case RF_OFF:       return "off";
    case RF_STARTING:  return "starting";
    case RF_RUNNING:   return "listening";
    case RF_NOT_FOUND: return "CC1101 NOT FOUND (check wiring)";
    case RF_ERROR:     return "ERROR (CC1101 rejected a profile setting)";
  }
  return "?";
}

// Called in the radio task for every frame: keep it short
typedef void (*Rf433FrameCb)(uint8_t profile, const uint8_t* data, uint8_t len, int8_t rssi);

static volatile Rf433State rfState    = RF_NOT_BUILT;
static volatile bool       rfWantOn   = false;
static volatile uint8_t    rfProfile  = 0;
static volatile bool       rfReconfig = false;
static volatile uint32_t   rfFrames   = 0;     // frames received since boot
static volatile uint32_t   rfErrors   = 0;     // failed reads
static volatile int        rfLastErr  = 0;     // last RadioLib status code that was not OK

inline Rf433State rf433State()  { return rfState; }
inline uint32_t   rf433Frames() { return rfFrames; }
inline uint8_t    rf433ActiveProfile() { return rfProfile; }
inline bool       rf433Ok()     { return rfState == RF_RUNNING; }

inline void rf433SetEnabled(bool on) { rfWantOn = on; }
inline bool rf433SetProfile(uint8_t idx) {
  if (idx >= RF433_PROFILE_COUNT) return false;
  if (idx != rfProfile) { rfProfile = idx; rfReconfig = true; }
  return true;
}

#if WS_ENABLE_433

static Rf433FrameCb rfCb     = nullptr;
static TaskHandle_t rfTaskH  = nullptr;
static Module*      rfModule = nullptr;
static CC1101*      rfRadio  = nullptr;

// GDO0 "packet received" interrupt: just wake the task
static void IRAM_ATTR rf433Isr() {
  BaseType_t woken = pdFALSE;
  if (rfTaskH) vTaskNotifyGiveFromISR(rfTaskH, &woken);
  if (woken) portYIELD_FROM_ISR();
}

// Only detach the GDO0 interrupt if it was attached: detaching one that never was makes
// ESP-IDF log "GPIO isr service is not installed" (every retry while no CC1101 answers)
static bool rfIrqAttached = false;

// Applies a profile and starts listening. Returns a RadioLib status code.
// RadioLib 8 changed begin() to a config struct in Hz / bps and renamed the interrupt calls
#if RADIOLIB_VERSION_MAJOR >= 8
static void rf433SetIrq(void (*isr)(void)) {
  if (isr) { rfRadio->setIrqAction(isr); rfIrqAttached = true; }
  else if (rfIrqAttached) { rfRadio->clearIrqAction(); rfIrqAttached = false; }
}
static int  rf433BeginRadio(const Rf433Profile& p) {
  ConfigFSK_t cfg;
  cfg.frequency          = RADIOLIB_UNIT_MEGA_FLT(p.freqMHz);
  cfg.bitRate            = RADIOLIB_UNIT_KILO_FLT(p.bitrateKbps);
  cfg.frequencyDeviation = RADIOLIB_UNIT_KILO_FLT(p.deviationKHz);
  cfg.receiverBandwidth  = RADIOLIB_UNIT_KILO_FLT(p.rxBwKHz);
  cfg.power              = 10;   // receive only, but begin() sets it anyway
  cfg.preambleLength     = 16;
  return rfRadio->begin(cfg);
}
#else   // RadioLib 6.x / 7.x
static void rf433SetIrq(void (*isr)(void)) {
  if (isr) { rfRadio->setPacketReceivedAction(isr); rfIrqAttached = true; }
  else if (rfIrqAttached) { rfRadio->clearPacketReceivedAction(); rfIrqAttached = false; }
}
static int  rf433BeginRadio(const Rf433Profile& p) {
  return rfRadio->begin(p.freqMHz, p.bitrateKbps, p.deviationKHz, p.rxBwKHz, 10, 16);
}
#endif

static int rf433Configure(const Rf433Profile& p) {
  rf433SetIrq(nullptr);
  int st = rf433BeginRadio(p);
  if (st != RADIOLIB_ERR_NONE) return st;
  uint8_t len = p.pktLen;
  if (len == 0 || len > WS_MAX_DATA) len = WS_MAX_DATA;
  if ((st = rfRadio->setOOK(p.ook)) != RADIOLIB_ERR_NONE) return st;
  if ((st = rfRadio->setSyncWord((uint8_t)(p.syncWord >> 8), (uint8_t)(p.syncWord & 0xFF), 0, false)) != RADIOLIB_ERR_NONE) return st;
  if ((st = rfRadio->fixedPacketLengthMode(len)) != RADIOLIB_ERR_NONE) return st;
  // No CRC filtering: unknown sensors use their own checksums, so frames are passed on raw
  // and the decoder must validate them (noise will produce junk frames).
  if ((st = rfRadio->setCrcFiltering(false)) != RADIOLIB_ERR_NONE) return st;
  if ((st = rfRadio->setEncoding(p.manchester ? RADIOLIB_ENCODING_MANCHESTER : RADIOLIB_ENCODING_NRZ)) != RADIOLIB_ERR_NONE) return st;
  rf433SetIrq(rf433Isr);
  return rfRadio->startReceive();
}

static void rf433Task(void*) {
  uint32_t lastTry = 0;
  bool     tried   = false;
  for (;;) {
    // Start, stop or reconfigure as the radio mode / profile asks
    if (rfWantOn && rfState != RF_RUNNING) {
      if (!tried || millis() - lastTry >= 10000) {
        tried = true;
        lastTry = millis();
        rfReconfig = false;
        rfState = RF_STARTING;
        int st = rf433Configure(RF433_PROFILES[rfProfile]);
        if (st == RADIOLIB_ERR_NONE) rfState = RF_RUNNING;
        else { rfLastErr = st; rfState = (st == RADIOLIB_ERR_CHIP_NOT_FOUND) ? RF_NOT_FOUND : RF_ERROR; }
      }
    } else if (!rfWantOn && rfState != RF_OFF) {
      if (rfState == RF_RUNNING) { rf433SetIrq(nullptr); rfRadio->standby(); }
      rfState = RF_OFF;
      tried = false;                    // retry straight away when switched back on
    } else if (rfState == RF_RUNNING && rfReconfig) {
      rfReconfig = false;
      int st = rf433Configure(RF433_PROFILES[rfProfile]);
      if (st != RADIOLIB_ERR_NONE) { rfLastErr = st; rfState = RF_ERROR; lastTry = millis(); }
    }

    // Wait for a frame (or 100 ms, to service the mode flags above)
    if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100)) == 0 || rfState != RF_RUNNING) continue;

    uint8_t buf[WS_MAX_DATA];
    uint8_t len = RF433_PROFILES[rfProfile].pktLen;
    if (len == 0 || len > WS_MAX_DATA) len = WS_MAX_DATA;
    int st = rfRadio->readData(buf, len);
    float rssiF = rfRadio->getRSSI();
    rfRadio->startReceive();            // readData leaves the CC1101 idle
    if (st != RADIOLIB_ERR_NONE) { rfErrors = rfErrors + 1; rfLastErr = st; continue; }   // only this task writes them
    rfFrames = rfFrames + 1;
    int8_t rssi = (int8_t)constrain((int)lroundf(rssiF), -128, 0);
    if (rfCb) rfCb(rfProfile, buf, len, rssi);
  }
}

// Start the radio task once from setup(). enabled/profile come from the saved settings.
inline void rf433Begin(Rf433FrameCb cb, bool enabled, uint8_t profile) {
  if (rfTaskH) return;
  rfCb = cb;
  rfProfile = (profile < RF433_PROFILE_COUNT) ? profile : 0;
  rfWantOn = enabled;
  rfState = RF_OFF;
  SPI.begin(WS_CC1101_SCK, WS_CC1101_MISO, WS_CC1101_MOSI, WS_CC1101_CS);
  rfModule = new Module(WS_CC1101_CS, WS_CC1101_GDO0, RADIOLIB_NC, RADIOLIB_NC, SPI);
  rfRadio  = new CC1101(rfModule);
  xTaskCreate(rf433Task, "rf433", 4096, nullptr, 2, &rfTaskH);
}

#else   // WS_ENABLE_433 == 0: no radio, everything reports "not built"

inline void rf433Begin(Rf433FrameCb, bool, uint8_t) { rfState = RF_NOT_BUILT; }

#endif

// Status block for the "radio" command on either unit
inline void rf433PrintStatus(Print& out) {
  out.printf("433 MHz radio : %s\n", rf433StateName(rfState));
  if (rfState == RF_NOT_BUILT) return;
  if (rfLastErr != 0) out.printf("Last error    : RadioLib code %d\n", rfLastErr);
  out.printf("Frames        : %lu received, %lu bad reads\n", (unsigned long)rfFrames, (unsigned long)rfErrors);
  out.printf("CC1101 pins   : SCK %d MISO %d MOSI %d CS %d GDO0 %d\n",
             WS_CC1101_SCK, WS_CC1101_MISO, WS_CC1101_MOSI, WS_CC1101_CS, WS_CC1101_GDO0);
  out.println("Profiles (radio profile <idx>):");
  for (uint8_t i = 0; i < RF433_PROFILE_COUNT; i++) {
    const Rf433Profile& q = RF433_PROFILES[i];
    out.printf("  %c%u %-16s %.2f MHz %s %.1f kbps sync %04X len %u%s\n", i == rfProfile ? '*' : ' ', (unsigned)i,
               q.name, q.freqMHz, q.ook ? "OOK" : "FSK", q.bitrateKbps, q.syncWord, q.pktLen,
               q.manchester ? " manchester" : "");
  }
}
