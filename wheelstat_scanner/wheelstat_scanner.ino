/*
  WheelStat display unit - BLE + 433 MHz (CC1101) TPMS receiver, alarms and serial UI.
  Developed on an ESP32 WROOM-32; target is the Waveshare ESP32-S3-Touch-LCD-5.

  Workflow (Serial Monitor, 115200 baud, newline line ending):
    scan [sec]      listen on all enabled radios plus the repeater and list what was heard
                    (default 5 s): radio (BLE/433), via (LOCAL/RPT), address/ID, RSSI, family
    list            show devices found in the last scan
    add <idx> [name]  add a device from the list to the monitored sensors
    addmac <key> [name]  add a sensor by key: BLE MAC (aa:bb:cc:dd:ee:ff) or 433 key (433:0:a1b2c3d4)
    name <idx> <name>    name a tyre, e.g.  name 0 Axle 1 Right   (max 24 characters, saved)
    assign <idx> car|trailer|none   put a tyre on the car or the trailer (saved; 'caravan' = trailer)
    pos <idx> 1L..4R|1C|spare|none  where the tyre sits: axle (1 = front) and side, centre (bike:
                                    1C = front, 2C = rear) or spare (saved; a default name follows it,
                                    e.g. "Axle 1 Right")
    place <key> car|trailer|none [pos]  add the sensor if needed and put it on a wheel in one go
                    (what tapping a wheel on the screen sends; a sensor already there is moved off)
    vehicle [bike|car|car+trailer [axles 1-4] [spare|nospare]]  what is monitored (wheel picture)
    wizard          open the setup wizard on the screen (it opens by itself until a vehicle is set)
    log [clear]     alarm log since start-up: raised, acknowledged, cleared (RAM only)
    ack status      acknowledge the RF unit / repeater fault flashing on the screen
    radio           show radio mode and 433 MHz receiver status
    radio ble|433|both  choose the local radios (saved);  radio profile <idx>  433 MHz profile
    remove <idx>    remove a monitored sensor
    sensors         show monitored sensors and their last readings
    monitor on|off  start/stop continuous monitoring
    limit           show alarm limits;  limit <name> <value|off> to change (saved to flash)
                      names: high low (psi) | loss (psi/min) | temp (C) | batt (V) |
                             signal (dBm) | lost (seconds without data);  limit default = reset
    alarms          list active alarms with details
    ack [idx [alarm]]  acknowledge alarms (all, one sensor's, or one: high low loss temp batt signal
                    flag lost); "sensor lost" reminders stop until data returns
    repeater        show repeater status (mode, link, what it reports)
    repeater auto|on|off  AUTO = use the paired repeater automatically when it is heard
                          ON = expect it (warn if lost), OFF = ignore it (car-only operation)
    repeater scan   list TPMS repeaters (from this project) currently in range
    repeater add <idx>  pair with one from that list; repeater unpair  forget it
    repeater mac <mac>  pair by MAC address instead
    rfunit          RS485 link status and what the RF unit reports (builds with WS_ENABLE_LINK 1,
                    the default on the ESP32-S3: sensors are then received by wheelstat_rfunit,
                    which follows the radio and filter settings saved here)
    rf <command>    run a command on the RF unit (its only console), e.g. rf status, rf verbose on
    rpt <command>   run a command on the paired repeater over ESP-NOW, e.g. rpt status
    save          store monitored sensors in flash (also done on add/remove)
    clear           remove all monitored sensors
    help

  Most BLE TPMS sensors advertise their data in the manufacturer data field,
  so we just match advertisements by MAC address - no connection required.
  If your sensors need a GATT connection instead, see the note at the bottom.

  433 MHz frames are matched by profile + ID bytes (see wheelstat_433.h) and shown in hex
  until a decoder for the sensor exists. Building without RadioLib: uncomment the line below.
*/

// #define WS_ENABLE_433 0   // uncomment to build without RadioLib (433 MHz support disabled)

#include <Arduino.h>

// WS_ENABLE_LINK 1: sensors are received by a separate RF unit (wheelstat_rfunit) connected
// over RS485 (wheelstat_link.h), and this unit's own BLE and CC1101 are not used. Default
// on the ESP32-S3 (Waveshare 5B: no free pins for a CC1101, and its radio is kept for
// Wi-Fi and ESP-NOW); 0 = receive with this board's own radios.
#ifndef WS_ENABLE_LINK
  #if defined(CONFIG_IDF_TARGET_ESP32S3)
    #define WS_ENABLE_LINK 1
  #else
    #define WS_ENABLE_LINK 0
  #endif
#endif

#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include <Preferences.h>
#include <vector>
#include "wheelstat_filter.h"
#include "wheelstat_decoders.h"
#include "wheelstat_proto.h"
#include "wheelstat_433.h"
#include "wheelstat_link.h"  // RS485 link to the RF unit (used when WS_ENABLE_LINK is 1)
#include "wheelstat_gui.h"   // touchscreen UI (ESP32-S3 / Waveshare 5B only; empty stubs otherwise)
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

// All command and status output goes through Con. It always writes to Serial; while a command
// from the web page's console runs, it also keeps a copy for the page. Only the
// task that started the capture is copied, so prints from other tasks can't race the buffer.
class Console : public Print {
 public:
  String*      capture     = nullptr;
  TaskHandle_t captureTask = nullptr;
  size_t write(uint8_t c) override {
    Serial.write(c);
    if (capturing() && capture->length() < 16384) *capture += (char)c;
    return 1;
  }
  size_t write(const uint8_t* b, size_t n) override {
    Serial.write(b, n);
    if (capturing()) for (size_t i = 0; i < n && capture->length() < 16384; i++) *capture += (char)b[i];
    return n;
  }
 private:
  bool capturing() const { return capture && xTaskGetCurrentTaskHandle() == captureTask; }
};
Console Con;

// Web page: a Wi-Fi access point on this unit serving the same screens as the touchscreen, built
// from the same snapshot and sending the same commands. Switched on and off at run time with
// "web on|off" or Menu > Display (saved; default on without a touchscreen, off with one).
// Build with -DWS_ENABLE_WEB=0 to leave it out altogether.
#ifndef WS_ENABLE_WEB
  #define WS_ENABLE_WEB 1
#endif
#if WS_ENABLE_WEB
  #include "wheelstat_web.h"
#endif   // else stubs further down (no function bodies up here: Arduino puts its generated
         // prototypes before the first one, ahead of the types)

// ------------------------------------------------------------------
// Config
// ------------------------------------------------------------------
static const uint32_t SERIAL_BAUD      = 115200;
static const int      DEFAULT_SCAN_SEC = 5;
static const int      MONITOR_SCAN_SEC = 2;    // length of each scan window while monitoring
static const size_t   MAX_FOUND        = 40;
static const size_t   MAX_SENSORS      = 12;
static const size_t   MAX_RAW          = 64;   // max manufacturer data bytes kept per sensor
static const size_t   RXQ_LEN          = 32;   // repeater packets + local 433 frames waiting for loop()
static const uint32_t STALE_MS         = 30000; // reading considered stale after this long
static const uint32_t RPT_DUP_MS       = 500;   // repeater copy within this of what we have = same reading
static const uint32_t REPEATER_TIMEOUT_MS = 15000; // repeater "lost" after this long without a packet (it beats every 5 s)
static const size_t   MAX_DISCOVERED   = 6;     // repeaters remembered while scanning
static const uint16_t BLE_SCAN_INTERVAL_MS = 100;
static const uint16_t BLE_SCAN_WINDOW_MS   = 60; // <100% duty leaves radio time for ESP-NOW
static const uint32_t LOST_REPEAT_MS   = 60000; // "sensor lost" alert repeats this often until acknowledged
static const uint32_t LOSS_WINDOW_MS   = 60000; // pressure-loss rate is measured over up to this long...
static const uint32_t LOSS_MIN_SPAN_MS = 20000; // ...but never over less than this
static const uint32_t HIST_SPACING_MS  = 5000;  // pressure history sample spacing
static const size_t   HIST_N           = 16;    // history samples kept per sensor
static const float    HYST_PSI         = 0.5f;  // alarm hysteresis (stops alarms flapping at the limit)
static const float    HYST_TEMP_C      = 2.0f;
static const float    HYST_BATT_V      = 0.1f;
// Sensors that report battery % instead of volts (Sysgration): fixed limit, so the
// saved Limits struct does not change. `limit batt off` disables this too.
static const float    LOW_BATT_PCT     = 20.0f;
static const float    HYST_BATT_PCT    = 5.0f;
static const float    HYST_RSSI_DB     = 3.0f;

// ------------------------------------------------------------------
// Data types
// ------------------------------------------------------------------
// Alarm limits. NAN = that alarm is disabled. All pressures in psi.
struct Limits {
  float highPsi    = 45.0f;
  float lowPsi     = 28.0f;
  float lossPsiMin = 3.0f;     // pressure loss rate, psi per minute
  float highTempC  = 70.0f;
  float lowBattV   = 2.5f;
  float lowRssiDbm = -90.0f;   // smoothed signal strength
  float lostSec    = 180.0f;   // sensor not heard for this long = lost
};

enum AlarmBit : uint8_t {
  AL_HIGH_P   = 0x01,
  AL_LOW_P    = 0x02,
  AL_LOSS     = 0x04,
  AL_HIGH_T   = 0x08,
  AL_LOW_BATT = 0x10,
  AL_LOW_SIG  = 0x20,
  AL_SENSOR   = 0x40,   // the sensor's own alarm flag
  AL_LOST     = 0x80,
};

struct PSample { uint32_t ms; float psi; };

// Which vehicle a tyre belongs to. Saved in flash as a number: append only.
enum Vehicle : uint8_t { VEH_NONE = 0, VEH_CAR = 1, VEH_TRAILER = 2 };
static const size_t MAX_NAME_LEN = 24;

// Where a tyre sits on its vehicle, for the display layout. Saved in flash as a number:
// 0 = not set, 1 = spare, 2.. = 2 + (axle - 1) * 2 + (right ? 1 : 0), axle 1 = front,
// 10.. = centre of axle 1.. (single-track vehicles: a bike's front and rear wheel).
static const uint8_t POS_NONE   = 0;
static const uint8_t POS_SPARE  = 1;
static const uint8_t MAX_AXLES  = 4;
static const uint8_t POS_CENTER = 10;
static const uint8_t POS_MAX    = POS_CENTER + MAX_AXLES - 1;
static_assert(2 + (MAX_AXLES - 1) * 2 + 1 < POS_CENTER, "side positions run into the centre positions");
static_assert(POS_CENTER == WS_GUI_POS_CENTER, "wheelstat_gui.h uses the same centre positions");
// (posMake/posAxle/posRight are in the Helpers section: Arduino puts its generated function
//  prototypes before the first function, so no function may come before the types)

enum Via : uint8_t { VIA_LOCAL = 0, VIA_RPT = 1 };

struct FoundDevice {
  String  addr;    // sensor key: "aa:bb:cc:dd:ee:ff" (BLE) or "433:<profile>:<id hex>"
  uint8_t radio = WS_RADIO_BLE;   // WS_RADIO_BLE or WS_RADIO_433
  uint8_t via   = VIA_LOCAL;      // heard directly or through the repeater (one row per path)
  String  name;
  int     rssi = 0;
  String  dataHex; // manufacturer data (BLE) or whole frame (433) as hex
  TpmsFamily family = FAM_NONE;   // family matched by the filter / 433 profile
};

// A packet waiting for loop(): local 433 frames and everything from the repeater.
// Plain bytes, so the radio and ESP-NOW callbacks never allocate.
struct RxItem {
  uint8_t  radio;            // WS_RADIO_BLE or WS_RADIO_433
  uint8_t  via;              // VIA_LOCAL or VIA_RPT
  uint8_t  mac[6];           // BLE only
  uint8_t  family;           // BLE only: family the repeater matched
  uint8_t  profile;          // 433 only
  int8_t   rssi;
  uint32_t seenMs;           // millis() when it was actually received (repeater age subtracted)
  char     name[WS_DEV_NAME_LEN + 1];   // BLE only: advertised device name ("" if none)
  uint8_t  len;              // 0 = no manufacturer data (only listed by "scan", never decoded)
  uint8_t  data[WS_MAX_DATA];
};

struct Sensor {
  String   addr;             // sensor key (BLE MAC or 433 key)
  String   label;            // user's name for the tyre, e.g. "Axle 1 Right" (max MAX_NAME_LEN)
  uint8_t  vehicle = 0;      // Vehicle: which vehicle the tyre is on (for the display layout)
  uint8_t  pos     = POS_NONE; // axle and side, or spare (for the display layout)
  uint8_t  raw[MAX_RAW];
  size_t   rawLen   = 0;
  bool     fresh    = false;   // new raw data waiting to be decoded
  int      rssi     = 0;
  uint32_t lastSeen = 0;
  bool     hasReading = false;
  TPMSReading last;
  TpmsFamily family = FAM_GENERIC;  // selects the decoder
  uint32_t lastRawPrint = 0;        // rate-limits raw dumps for undecoded sensors
  uint8_t  src = VIA_LOCAL;         // path of the latest data: VIA_LOCAL or VIA_RPT
  // alarm tracking
  uint8_t  alarmActive = 0;         // AlarmBit mask of alarms currently raised
  uint8_t  acked = 0;               // AlarmBit mask the user acknowledged; a bit is cleared when its alarm clears
  uint32_t alarmAt[8] = {0};        // millis() when each alarm (by bit number) was last raised
  char     alarmText[8][48] = {{0}}; // latest detail of each alarm, e.g. "24.1 psi (limit 28.0 psi)"
  bool     muted = false;           // "sensor lost" alerts acknowledged; cleared when valid data returns
  uint32_t lastLostAlarm = 0;
  float    rssiAvg = 0;
  bool     rssiInit = false;
  PSample  hist[HIST_N];            // pressure history for the loss-rate calculation
  uint8_t  histCount = 0;
  uint8_t  histHead = 0;
};

// ------------------------------------------------------------------
// State
// ------------------------------------------------------------------
std::vector<FoundDevice> found;
std::vector<Sensor>      sensors;
BLEScan*                 pScan = nullptr;
Preferences              prefs;
portMUX_TYPE             mux = portMUX_INITIALIZER_UNLOCKED;

volatile bool collectFound = false;  // true while doing a "scan" command
volatile bool prefixFilter = true;   // only list devices recognised by isKnownTpmsSensor()
bool          monitoring   = false;
String        lineBuf;
Limits        lim;               // alarm limits (persisted)
uint32_t      monitorStartMs = 0; // when monitoring last started (grace period for "lost" detection)
volatile uint8_t radioMode = WS_RADIO_BLE;   // local radios (persisted); repeater data is used either way

// What is being monitored (persisted; set by "vehicle" / the setup wizard). Only the display
// uses it: the wheel picture, and "Bike" instead of "Car" in names.
uint8_t       vehType      = VT_NONE;   // GuiVehType; VT_NONE = not set up (the screen opens the wizard)
uint8_t       trailerAxles = 2;
bool          spareTyres   = true;
// Car + trailer only: the trailer is hitched ("trailer on|off", the slider on the screen; saved).
// Off sets the trailer's tyres aside (kept, but not shown or checked) and stops using the repeater.
bool          trailerOn    = true;
uint32_t      trailerSinceMs = 0;       // when the trailer was last switched on (grace for "sensor lost")
// Touchscreen night dimming ("dim on|off|<10-90>", Dim on the screen; saved as "dim" / "dimpct")
bool          screenDim    = false;
uint8_t       dimPct       = 60;        // brightness when dimmed, %
uint8_t       wizardReq    = 0;        // "wizard": the screen opens the setup wizard when this changes
// Touchscreen panel refresh ("lcd clock|bounce", saved as "lcdclk" / "lcdbb", used at start-up; 0 = board default)
uint8_t       lcdClockMHz  = 0;
uint8_t       lcdBounceRows = 0;

// Touchscreen bookkeeping (loop() only)
uint32_t      foundSeq    = 0;          // a scan finished
uint32_t      rptScanSeq  = 0;          // a repeater scan finished
uint32_t      noteSeq     = 0;          // guiNote(): a message for the screen
char          noteText[100] = "";

// Header status fault (RF unit / repeater): flashes on the screen until acknowledged ("ack status")
char          statusErr[48] = "";
bool          statusAcked   = false;

// Alarm log since start-up (RAM only): raised, acknowledged, cleared
GuiLog&       alarmLog = wsBigBuffer<GuiLog>();   // PSRAM when there is some (wheelstat_gui.h)
uint32_t      logSubmitted = 0;

RxItem        rxq[RXQ_LEN];      // ring buffer, guarded by mux
size_t        rxHead = 0, rxCount = 0;
uint32_t      rxDropped = 0;     // queue full (loop() blocked too long)

// Repeater (ESP-NOW) state
enum RepeaterMode  : uint8_t { RPT_OFF = 0, RPT_AUTO = 1, RPT_ON = 2 };
enum RepeaterState : uint8_t { RS_DISABLED = 0, RS_UNPAIRED, RS_SEARCHING, RS_ACTIVE };

struct RepeaterInfo {
  uint8_t  mac[6]       = {0, 0, 0, 0, 0, 0};
  bool     paired       = false;
  uint32_t lastHeard    = 0;        // millis() of the last valid packet from the paired repeater
  uint32_t uptimeS      = 0;
  uint32_t forwarded    = 0;
  uint8_t  sensorsSeen  = 0;
  uint16_t lastTpmsAgeS = 0xFFFF;
  uint16_t supplyMv     = 0;
  uint8_t  flags        = 0;
  uint8_t  radioMode    = 0;        // radios the repeater has enabled (WS_RADIO_*)
  int8_t   rssi         = 0;        // ESP-NOW link RSSI (0 = unknown on older cores)
  char     name[WS_NAME_LEN + 1] = {0};   // friendly name reported by the repeater
};

// A repeater heard on the air (paired or not), for "repeater scan / add"
struct Discovered {
  bool     used = false;
  uint8_t  mac[6] = {0, 0, 0, 0, 0, 0};
  char     name[WS_NAME_LEN + 1] = {0};
  int8_t   rssi = 0;
  uint32_t lastHeard = 0;
};

volatile RepeaterMode rptMode        = RPT_AUTO;
volatile bool         rptAllowed     = true;   // false while there is no trailer: the repeater is only used with one
RepeaterInfo          rpt;
Discovered            seenRpt[MAX_DISCOVERED];

// RF unit on the RS485 link (WS_ENABLE_LINK). Written by the link task under mux.
struct RfUnitInfo {
  uint32_t lastReplyMs  = 0;        // millis() of the last good DATA frame
  uint32_t lastHbMs     = 0;        // millis() of the last heartbeat
  uint32_t polls        = 0;
  uint32_t replies      = 0;        // good DATA frames
  uint32_t noReply      = 0;        // polls without a good answer in time
  uint32_t dupFrames    = 0;        // repeats of a frame we already had (our ack was lost)
  uint32_t badFrames    = 0;        // CRC errors
  uint32_t rxBytes      = 0;        // raw bytes received on the link UART (wiring check)
  uint32_t echoes       = 0;        // our own polls heard back (the transceiver's receiver is always on)
  bool     swapped      = false;    // "rfunit swap": RX and TX pins exchanged (test only, not saved)
  uint32_t uptimeS      = 0;
  uint32_t forwarded    = 0;
  uint8_t  sensorsSeen  = 0;
  uint16_t lastTpmsAgeS = 0xFFFF;
  uint8_t  flags        = 0;
  uint8_t  radioMode    = 0;
  uint8_t  rfProfile    = 0;
};
RfUnitInfo rfu;

// Remote console: "rf <command>" runs a command on the RF unit, "rpt <command>" on the paired
// repeater. Their output arrives as text packets (link task / ESP-NOW callback) and waits
// here for loop(). Guarded by mux.
enum TextSrc : uint8_t { TXT_RFUNIT = 1, TXT_RPT = 2 };
static const size_t   TXTQ_LEN        = 24;
static const uint32_t REMOTE_IDLE_MS  = 4000;   // remote command given up after this long without output
static const uint32_t RPT_RESEND_MS   = 1500;   // repeater command sent again if nothing came back
static const int      RPT_SENDS       = 3;

struct TextItem {
  uint8_t src;               // TextSrc
  uint8_t cmdId;             // command it answers (0 = message the unit printed by itself)
  uint8_t flags;             // WS_TEXT_END
  uint8_t len;
  char    text[WS_TEXT_MAX];
};
TextItem txtq[TXTQ_LEN];
size_t   txtHead = 0, txtCount = 0;
uint32_t txtDropped = 0;
uint8_t  rfCmdId = 0;                  // command riding in every poll until its answer ends (0 = none)
uint8_t  rfCmdLen = 0;
char     rfCmdText[WS_CMD_MAX];
uint8_t  cmdCounter = 0;               // last command id used (random start: see setup())

// ------------------------------------------------------------------
// Helpers
// ------------------------------------------------------------------
String toHex(const uint8_t* d, size_t n) {
  String s;
  char b[4];
  for (size_t i = 0; i < n; i++) {
    snprintf(b, sizeof(b), "%02x", d[i]);
    s += b;
  }
  return s;
}

String normMac(String m) {
  m.trim();
  m.toLowerCase();
  m.replace('-', ':');
  return m;
}

bool validMac(const String& m) {
  if (m.length() != 17) return false;
  for (int i = 0; i < 17; i++) {
    char c = m[i];
    if (i % 3 == 2) { if (c != ':') return false; }
    else if (!isxdigit((unsigned char)c)) return false;
  }
  return true;
}

// A sensor key is a BLE MAC or a 433 key (see wheelstat_433.h)
bool validKey(const String& k) { return validMac(k) || rf433KeyValid(k); }

TpmsFamily familyFromKey(const String& k) {
  return isRf433Key(k) ? rf433FamilyFromKey(k) : familyFromMac(k);
}

const char* vehicleName(uint8_t v) {
  switch (v) {
    case VEH_CAR:     return vehType == VT_BIKE ? "Bike" : "Car";
    case VEH_TRAILER: return "Trailer";
  }
  return "-";
}

const char* vehTypeName(uint8_t t) {
  switch (t) {
    case VT_BIKE:        return "bike";
    case VT_CAR:         return "car";
    case VT_CAR_TRAILER: return "car+trailer";
  }
  return "not set up";
}

// The trailer is in use: set up as car + trailer and switched on. A unit that was never set up
// (no wizard run, e.g. serial only) counts as in use, so nothing changes for it.
bool trailerActive() { return vehType == VT_NONE || (vehType == VT_CAR_TRAILER && trailerOn); }

// A trailer tyre while the trailer is not in use: kept with its name and wheel, not shown or checked
bool sensorParked(const Sensor& sn) { return sn.vehicle == VEH_TRAILER && !trailerActive(); }

uint8_t posMake(uint8_t axle, bool right) { return (uint8_t)(2 + (axle - 1) * 2 + (right ? 1 : 0)); }
bool    posCenter(uint8_t p) { return p >= POS_CENTER && p <= POS_MAX; }
uint8_t posAxle(uint8_t p) {
  if (posCenter(p)) return (uint8_t)(p - POS_CENTER + 1);
  return p >= 2 ? (uint8_t)((p - 2) / 2 + 1) : 0;
}
bool    posRight(uint8_t p) { return p >= 2 && !posCenter(p) && ((p - 2) & 1); }

// Short position code: "1L", "2R", "1C", "spare" or "-"
String posName(uint8_t p) {
  if (p == POS_SPARE) return "spare";
  if (p < 2 || p > POS_MAX) return "-";
  if (posCenter(p)) return String(posAxle(p)) + "C";
  return String(posAxle(p)) + (posRight(p) ? "R" : "L");
}

// Long position name, used as the default tyre name: "Axle 1 Right", "Spare", "Front"
String posLongName(uint8_t p) {
  if (p == POS_SPARE) return "Spare";
  if (p < 2 || p > POS_MAX) return "";
  if (posCenter(p)) {
    if (posAxle(p) == 1) return "Front";
    if (posAxle(p) == 2) return "Rear";
    return "Axle " + String(posAxle(p)) + " Centre";
  }
  return "Axle " + String(posAxle(p)) + (posRight(p) ? " Right" : " Left");
}

// "1L".."4R" (also "1 left"), "1C" (centre, for a bike), "front", "rear", "spare", "none";
// false if not understood
bool parsePos(String s, uint8_t& out) {
  s.trim();
  s.toLowerCase();
  s.replace(" ", "");
  if (s == "none" || s == "-") { out = POS_NONE;  return true; }
  if (s == "spare")            { out = POS_SPARE; return true; }
  if (s == "front")            { out = POS_CENTER;     return true; }
  if (s == "rear")             { out = POS_CENTER + 1; return true; }
  if (s.length() < 2 || !isDigit(s[0])) return false;
  int axle = s[0] - '0';
  String side = s.substring(1);
  if (axle < 1 || axle > MAX_AXLES) return false;
  if (side == "l" || side == "left")  { out = posMake(axle, false); return true; }
  if (side == "r" || side == "right") { out = posMake(axle, true);  return true; }
  if (side == "c" || side == "centre" || side == "center") { out = (uint8_t)(POS_CENTER + axle - 1); return true; }
  return false;
}

// A message for the screen (shown for a few seconds) about the result of a touch command
void guiNote(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(noteText, sizeof(noteText), fmt, ap);
  va_end(ap);
  noteSeq++;
}

// Name as used on serial lines: "Car Axle 1 Right", or just the name if not assigned
String sensorTitle(const Sensor& sn) {
  if (sn.vehicle == VEH_NONE) return sn.label;
  return String(vehicleName(sn.vehicle)) + " " + sn.label;
}

// Names are stored with '|' and ';' as separators, so those can't be used
bool validName(const String& n) {
  if (n.length() == 0 || n.length() > MAX_NAME_LEN || n.indexOf('|') >= 0 || n.indexOf(';') >= 0) {
    Con.printf("Name must be 1-%u characters and may not contain | or ;\n", (unsigned)MAX_NAME_LEN);
    return false;
  }
  return true;
}

int findSensor(const String& addr) {
  for (size_t i = 0; i < sensors.size(); i++)
    if (sensors[i].addr == addr) return (int)i;
  return -1;
}

// ------------------------------------------------------------------
// Persistence: sensors stored as "key|name|familyId|vehicle|pos;..."; filter flag stored separately.
// Names may not contain '|' or ';' (checked by validName()). Older saves without vehicle/pos still load.
// ------------------------------------------------------------------
void saveSensors() {
  String s;
  for (auto& sn : sensors) {
    s += sn.addr + "|" + sn.label + "|" + String((int)sn.family) + "|" + String((int)sn.vehicle) +
         "|" + String((int)sn.pos) + ";";
  }
  prefs.begin("wheelstat", false);
  prefs.putString("sensors", s);
  prefs.end();
}

void loadSensors() {
  prefs.begin("wheelstat", true);
  String s = prefs.getString("sensors", "");
  prefixFilter = prefs.getBool("filter", true);
  prefs.end();

  int start = 0;
  while (start < (int)s.length() && sensors.size() < MAX_SENSORS) {
    int end = s.indexOf(';', start);
    if (end < 0) break;
    String item = s.substring(start, end);
    int bar1 = item.indexOf('|');
    int bar2 = (bar1 >= 0) ? item.indexOf('|', bar1 + 1) : -1;
    int bar3 = (bar2 >= 0) ? item.indexOf('|', bar2 + 1) : -1;
    int bar4 = (bar3 >= 0) ? item.indexOf('|', bar3 + 1) : -1;
    Sensor sn;
    sn.addr  = (bar1 >= 0) ? item.substring(0, bar1) : item;
    sn.label = (bar1 >= 0) ? item.substring(bar1 + 1, bar2 >= 0 ? bar2 : item.length()) : "";
    if (bar3 >= 0) {               // vehicle field added after the family field
      int v = item.substring(bar3 + 1, bar4 >= 0 ? bar4 : item.length()).toInt();
      sn.vehicle = (v >= VEH_NONE && v <= VEH_TRAILER) ? (uint8_t)v : (uint8_t)VEH_NONE;
    }
    if (bar4 >= 0) {               // position field added after the vehicle field
      int p = item.substring(bar4 + 1).toInt();
      sn.pos = (p >= POS_NONE && p <= POS_MAX) ? (uint8_t)p : POS_NONE;
    }
    if (bar2 >= 0) {
      sn.family = (TpmsFamily)item.substring(bar2 + 1, bar3 >= 0 ? bar3 : item.length()).toInt();
    } else {                       // older save format without a family field
      TpmsFamily f = familyFromKey(sn.addr);
      sn.family = (f != FAM_NONE) ? f : FAM_GENERIC;
    }
    if (sn.family >= FAM_COUNT) sn.family = FAM_GENERIC;
    if (validKey(sn.addr)) sensors.push_back(sn);
    start = end + 1;
  }
}

void saveFilter() {
  prefs.begin("wheelstat", false);
  prefs.putBool("filter", prefixFilter);
  prefs.end();
}

void loadRepeater() {
  prefs.begin("wheelstat", true);
  uint8_t m = prefs.getUChar("rmode", RPT_AUTO);
  rptMode = (m <= RPT_ON) ? (RepeaterMode)m : RPT_AUTO;
  if (prefs.getBytesLength("rmac") == 6) {
    prefs.getBytes("rmac", rpt.mac, 6);
    rpt.paired = true;
  }
  prefs.end();
}

void saveRepeater() {
  prefs.begin("wheelstat", false);
  prefs.putUChar("rmode", (uint8_t)rptMode);
  if (rpt.paired) prefs.putBytes("rmac", rpt.mac, 6);
  else            prefs.remove("rmac");
  prefs.end();
}

void loadRadio() {
  prefs.begin("wheelstat", true);
  uint8_t m = prefs.getUChar("radio", WS_RADIO_BLE) & (WS_RADIO_BLE | WS_RADIO_433);
  uint8_t p = prefs.getUChar("rfprof", 0);
  prefs.end();
  radioMode = m ? m : WS_RADIO_BLE;
  rf433SetProfile(p < RF433_PROFILE_COUNT ? p : 0);
}

void saveRadio() {
  prefs.begin("wheelstat", false);
  prefs.putUChar("radio", radioMode);
  prefs.putUChar("rfprof", rf433ActiveProfile());
  prefs.end();
}

void saveLimits() {
  prefs.begin("wheelstat", false);
  prefs.putBytes("limits", &lim, sizeof(lim));
  prefs.end();
}

void loadLimits() {
  prefs.begin("wheelstat", true);
  if (prefs.getBytesLength("limits") == sizeof(Limits)) prefs.getBytes("limits", &lim, sizeof(lim));
  prefs.end();
}

void loadVehicle() {
  prefs.begin("wheelstat", true);
  uint8_t t = prefs.getUChar("vtype", VT_NONE);
  uint8_t a = prefs.getUChar("taxles", 2);
  spareTyres = prefs.getBool("spares", true);
  trailerOn  = prefs.getBool("trailer", true);
  prefs.end();
  vehType = (t <= VT_CAR_TRAILER) ? t : (uint8_t)VT_NONE;
  trailerAxles = (a >= 1 && a <= MAX_AXLES) ? a : 2;
}

void saveVehicle() {
  prefs.begin("wheelstat", false);
  prefs.putUChar("vtype", vehType);
  prefs.putUChar("taxles", trailerAxles);
  prefs.putBool("spares", spareTyres);
  prefs.putBool("trailer", trailerOn);
  prefs.end();
}

void loadDim() {
  prefs.begin("wheelstat", true);
  screenDim = prefs.getBool("dim", false);
  uint8_t p = prefs.getUChar("dimpct", 60);
  prefs.end();
  dimPct = (p >= 10 && p <= 90) ? p : 60;
}

void saveDim() {
  prefs.begin("wheelstat", false);
  prefs.putBool("dim", screenDim);
  prefs.putUChar("dimpct", dimPct);
  prefs.end();
}

void loadLcd() {
  prefs.begin("wheelstat", true);
  uint8_t c = prefs.getUChar("lcdclk", 0);
  uint8_t b = prefs.getUChar("lcdbb", 0);
  prefs.end();
  lcdClockMHz   = (c >= 12 && c <= 24) ? c : 0;
  lcdBounceRows = guiLcdBounceRowsValid(b) ? b : 0;
}

void saveLcd() {
  prefs.begin("wheelstat", false);
  prefs.putUChar("lcdclk", lcdClockMHz);
  prefs.putUChar("lcdbb", lcdBounceRows);
  prefs.end();
}

// ------------------------------------------------------------------
// Alarm log (since start-up, RAM only): what was raised, when it was acknowledged and cleared.
// Sensor alarms are found again by key + alarm bit; unit faults (RF unit / repeater) use bit 0.
// ------------------------------------------------------------------
void logRaise(const char* key, uint8_t bit, const char* who, const char* what, const char* detail) {
  GuiLogEntry& e = alarmLog.e[alarmLog.head];
  memset(&e, 0, sizeof(e));
  e.raisedMs = millis();
  e.bit = bit;
  strlcpy(e.key, key, sizeof(e.key));
  strlcpy(e.who, who, sizeof(e.who));
  strlcpy(e.what, what, sizeof(e.what));
  strlcpy(e.detail, detail, sizeof(e.detail));
  alarmLog.head = (uint8_t)((alarmLog.head + 1) % WS_LOG_LEN);
  if (alarmLog.count < WS_LOG_LEN) alarmLog.count++;
  alarmLog.seq++;
}

// Newest entry still open for this key + bit (nullptr if none, e.g. pushed out of the log)
GuiLogEntry* logFindOpen(const char* key, uint8_t bit) {
  for (int i = alarmLog.count - 1; i >= 0; i--) {
    GuiLogEntry& e = alarmLog.e[(alarmLog.head + WS_LOG_LEN - alarmLog.count + i) % WS_LOG_LEN];
    if (!e.cleared && e.bit == bit && strcmp(e.key, key) == 0) return &e;
  }
  return nullptr;
}

void logClear(const char* key, uint8_t bit) {
  GuiLogEntry* e = logFindOpen(key, bit);
  if (!e) return;
  e->cleared = true;
  e->clearedMs = millis();
  alarmLog.seq++;
}

void logAck(const char* key, uint8_t bit) {
  GuiLogEntry* e = logFindOpen(key, bit);
  if (!e || e->acked) return;
  e->acked = true;
  e->ackedMs = millis();
  alarmLog.seq++;
}

// All alarms of a sensor that is removed: nothing will clear them any more
void logCloseSensor(const String& key) {
  for (uint8_t b = 1; b != 0; b <<= 1) logClear(key.c_str(), b);
}

void fmtUptime(char* out, size_t n, uint32_t ms) {
  uint32_t s = ms / 1000;
  snprintf(out, n, "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
}

void printLog() {
  if (alarmLog.count == 0) { Con.println("Alarm log is empty (it starts again at every restart)."); return; }
  Con.println("Alarm log since start-up (times are h:mm:ss after start-up):");
  for (uint8_t i = 0; i < alarmLog.count; i++) {
    const GuiLogEntry& e = guiLogAt(alarmLog, i);
    char at[16], ack[16], clr[16];
    fmtUptime(at, sizeof(at), e.raisedMs);
    fmtUptime(ack, sizeof(ack), e.ackedMs);
    fmtUptime(clr, sizeof(clr), e.clearedMs);
    Con.printf("  %s  %s %s: %s  | %s%s | %s%s\n", at, e.who, e.what, e.detail,
                  e.acked ? "acknowledged " : "NOT acknowledged", e.acked ? ack : "",
                  e.cleared ? "cleared " : "STILL ACTIVE", e.cleared ? clr : "");
  }
}

// ------------------------------------------------------------------
// Found list (for "scan"): one row per sensor key and path. Takes the mux itself.
// ------------------------------------------------------------------
void noteFound(const String& key, uint8_t radio, uint8_t via, int rssi, TpmsFamily family,
               const String& name, const uint8_t* data, size_t len) {
  String hex = len ? toHex(data, len) : String();
  portENTER_CRITICAL(&mux);
  if (collectFound) {
    int idx = -1;
    for (size_t i = 0; i < found.size(); i++)
      if (found[i].addr == key && found[i].via == via) { idx = (int)i; break; }
    if (idx < 0 && found.size() < MAX_FOUND) {
      FoundDevice f;
      f.addr  = key;
      f.radio = radio;
      f.via   = via;
      found.push_back(f);
      idx = (int)found.size() - 1;
    }
    if (idx >= 0) {
      found[idx].rssi = rssi;
      if (name.length()) found[idx].name = name;
      if (len) found[idx].dataHex = hex;
      if (family != FAM_NONE) found[idx].family = family;
    }
  }
  portEXIT_CRITICAL(&mux);
}

// ------------------------------------------------------------------
// BLE callback - runs in the BLE task, so keep it quick
// ------------------------------------------------------------------
class AdvCallbacks : public BLEAdvertisedDeviceCallbacks {
  void onResult(BLEAdvertisedDevice dev) override {
    String addr = normMac(String(dev.getAddress().toString().c_str()));

    // Manufacturer data (std::string on core 2.x, String on core 3.x - both have c_str/length)
    uint8_t mfg[MAX_RAW];
    size_t  mfgLen = 0;
    if (dev.haveManufacturerData()) {
      auto md = dev.getManufacturerData();
      mfgLen = md.length();
      if (mfgLen > MAX_RAW) mfgLen = MAX_RAW;
      memcpy(mfg, (const uint8_t*)md.c_str(), mfgLen);
    }

    TpmsFamily family = FAM_NONE;
    bool known = isKnownTpmsSensor(dev, addr, mfg, mfgLen, &family);

    // 1) Collect for the device list during a "scan" command
    if (collectFound && (!prefixFilter || known)) {
      noteFound(addr, WS_RADIO_BLE, VIA_LOCAL, dev.getRSSI(), known ? family : FAM_NONE,
                dev.haveName() ? String(dev.getName().c_str()) : String(), mfg, mfgLen);
    }

    // 2) Stash raw data for monitored sensors (decoded later in loop())
    portENTER_CRITICAL(&mux);
    int si = findSensor(addr);
    if (si >= 0 && mfgLen > 0) {
      Sensor& s = sensors[si];
      memcpy(s.raw, mfg, mfgLen);
      s.rawLen   = mfgLen;
      s.rssi     = dev.getRSSI();
      s.lastSeen = millis();
      s.fresh    = true;
      s.src      = VIA_LOCAL;   // local BLE - always read directly, whether or not a repeater is active
    }

    portEXIT_CRITICAL(&mux);
  }
};

// ------------------------------------------------------------------
// ESP-NOW link to the repeater
// ------------------------------------------------------------------
String macToStr(const uint8_t* m) {
  char b[18];
  snprintf(b, sizeof(b), "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(b);
}

bool parseMacBytes(const String& str, uint8_t* out) {
  String m = normMac(str);
  if (!validMac(m)) return false;
  for (int i = 0; i < 6; i++)
    out[i] = (uint8_t)strtoul(m.substring(i * 3, i * 3 + 2).c_str(), nullptr, 16);
  return true;
}

bool macEq(const uint8_t* a, const uint8_t* b) { return memcmp(a, b, 6) == 0; }

RepeaterState repeaterState() {
  if (rptMode == RPT_OFF || !rptAllowed) return RS_DISABLED;   // off, or no trailer
  if (!rpt.paired)        return RS_UNPAIRED;
  if (rpt.lastHeard != 0 && millis() - rpt.lastHeard < REPEATER_TIMEOUT_MS) return RS_ACTIVE;
  return RS_SEARCHING;
}

const char* repeaterStateName(RepeaterState st) {
  switch (st) {
    case RS_DISABLED:  return rptMode == RPT_OFF ? "DISABLED (mode OFF)" : "NOT USED (no trailer)";
    case RS_UNPAIRED:  return "NOT PAIRED";
    case RS_SEARCHING: return "SEARCHING (paired, not heard)";
    case RS_ACTIVE:    return "ACTIVE";
  }
  return "?";
}

// A forwarded sensor or 433 packet (from the repeater or the RF unit) -> queue item.
// seenMs is when the sensor was actually heard (the sender's ageMs subtracted).
// False if the packet is malformed or older than this unit's uptime (its time can't be shown).
bool pktToRxItem(const uint8_t* data, int len, uint8_t via, RxItem& it) {
  memset(&it, 0, sizeof(it));
  if (len < (int)sizeof(WsPktHdr)) return false;
  uint8_t type = data[offsetof(WsPktHdr, type)];
  uint32_t ageMs;
  if (type == WS_PKT_SENSOR) {
    const size_t hdrLen = offsetof(WsSensorPkt, data);
    if (len < (int)hdrLen) return false;
    WsSensorPkt sp;
    memset(&sp, 0, sizeof(sp));
    memcpy(&sp, data, ((size_t)len < sizeof(sp)) ? (size_t)len : sizeof(sp));
    // len 0: a device without manufacturer data, sent only while the filter is off (for "scan")
    if (sp.len > WS_MAX_DATA || (size_t)len < hdrLen + sp.len) return false;
    it.radio  = WS_RADIO_BLE;
    memcpy(it.mac, sp.mac, 6);
    memcpy(it.name, sp.name, WS_DEV_NAME_LEN);
    it.name[WS_DEV_NAME_LEN] = 0;
    it.family = sp.family;
    it.rssi   = sp.rssi;
    it.len    = sp.len;
    memcpy(it.data, sp.data, sp.len);
    ageMs     = sp.ageMs;
  } else if (type == WS_PKT_RF433) {
    const size_t hdrLen = offsetof(WsRf433Pkt, data);
    if (len < (int)hdrLen) return false;
    WsRf433Pkt rp;
    memset(&rp, 0, sizeof(rp));
    memcpy(&rp, data, ((size_t)len < sizeof(rp)) ? (size_t)len : sizeof(rp));
    if (rp.len == 0 || rp.len > WS_MAX_DATA || (size_t)len < hdrLen + rp.len) return false;
    it.radio   = WS_RADIO_433;
    it.profile = rp.profile;
    it.rssi    = rp.rssi;
    it.len     = rp.len;
    memcpy(it.data, rp.data, rp.len);
    ageMs      = rp.ageMs;
  } else {
    return false;
  }
  it.via = via;
  uint32_t now = millis();
  if (ageMs >= now) return false;
  it.seenMs = now - ageMs;
  return true;
}

// Runs in the WiFi task - keep it short. Handles heartbeats (status) and forwarded sensor data.
void handleNowPacket(const uint8_t* src, const uint8_t* data, int len, int rssi) {
  if (len < (int)sizeof(WsPktHdr)) return;
  WsPktHdr h;
  memcpy(&h, data, sizeof(h));
  if (!wsHdrValid(h)) return;

  if (h.type == WS_PKT_HEARTBEAT) {
    if (len < (int)sizeof(WsHeartbeat)) return;
    WsHeartbeat hb;
    memcpy(&hb, data, sizeof(hb));

    if (hb.role != WS_ROLE_REPEATER) return;           // only TPMS repeaters from this project
    char nm[WS_NAME_LEN + 1];
    memcpy(nm, hb.name, WS_NAME_LEN);
    nm[WS_NAME_LEN] = 0;
    uint32_t now = millis();

    portENTER_CRITICAL(&mux);
    // Remember it for "repeater scan / add" (whatever the mode)
    int di = -1, freeSlot = -1, oldest = 0;
    uint32_t oldestAge = 0;
    for (size_t i = 0; i < MAX_DISCOVERED; i++) {
      if (!seenRpt[i].used) { if (freeSlot < 0) freeSlot = (int)i; continue; }
      if (macEq(seenRpt[i].mac, src)) { di = (int)i; break; }
      uint32_t age = now - seenRpt[i].lastHeard;
      if (age >= oldestAge) { oldestAge = age; oldest = (int)i; }
    }
    if (di < 0) {
      di = (freeSlot >= 0) ? freeSlot : oldest;
      memset(&seenRpt[di], 0, sizeof(Discovered));
      seenRpt[di].used = true;
      memcpy(seenRpt[di].mac, src, 6);
    }
    memcpy(seenRpt[di].name, nm, WS_NAME_LEN + 1);
    seenRpt[di].rssi      = (int8_t)rssi;
    seenRpt[di].lastHeard = now;

    // The paired repeater: record its status (ignored while mode is OFF or there is no trailer)
    if (rptMode != RPT_OFF && rptAllowed && rpt.paired && macEq(rpt.mac, src)) {
      rpt.lastHeard    = now;
      rpt.uptimeS      = hb.uptimeS;
      rpt.forwarded    = hb.forwarded;
      rpt.sensorsSeen  = hb.sensorsSeen;
      rpt.lastTpmsAgeS = hb.lastTpmsAgeS;
      rpt.supplyMv     = hb.supplyMv;
      rpt.flags        = hb.flags;
      rpt.radioMode    = hb.radioMode;
      rpt.rssi         = (int8_t)rssi;
      memcpy(rpt.name, nm, WS_NAME_LEN + 1);
    }
    portEXIT_CRITICAL(&mux);
  }
  else if (h.type == WS_PKT_TEXT) {
    // Console output of the paired repeater ("rpt <command>"), sent to us by unicast
    portENTER_CRITICAL(&mux);
    if (rpt.paired && macEq(rpt.mac, src)) textPushLocked(TXT_RPT, data, (size_t)len);
    portEXIT_CRITICAL(&mux);
  }
  else if (h.type == WS_PKT_SENSOR || h.type == WS_PKT_RF433) {
    // Forwarded BLE advert or 433 frame: queue it for loop(), which updates the sensors
    // and the scan list (no String work here)
    RxItem it;
    if (!pktToRxItem(data, len, VIA_RPT, it)) return;
    uint32_t now = millis();

    portENTER_CRITICAL(&mux);
    if (rptMode != RPT_OFF && rptAllowed && rpt.paired && macEq(rpt.mac, src)) {
      rpt.lastHeard = now;                               // sensor traffic also proves the link is alive
      rxPushLocked(it);
    }
    portEXIT_CRITICAL(&mux);
  }
}

// Receive queue. rxPushLocked/rxPop must be called with the mux held.
void rxPushLocked(const RxItem& it) {
  if (rxCount >= RXQ_LEN) { rxDropped++; return; }
  rxq[(rxHead + rxCount) % RXQ_LEN] = it;
  rxCount++;
}

// Text queue (remote console). textPushLocked must be called with the mux held.
void textPushLocked(uint8_t src, const uint8_t* pkt, size_t len) {
  const size_t off = offsetof(WsTextPkt, text);
  if (len < off) return;
  if (txtCount >= TXTQ_LEN) { txtDropped++; return; }
  TextItem& t = txtq[(txtHead + txtCount) % TXTQ_LEN];
  size_t n = len - off;
  if (n > WS_TEXT_MAX) n = WS_TEXT_MAX;
  t.src   = src;
  t.cmdId = pkt[offsetof(WsTextPkt, cmdId)];
  t.flags = pkt[offsetof(WsTextPkt, flags)];
  t.len   = (uint8_t)n;
  memcpy(t.text, pkt + off, n);
  txtCount++;
}

bool textPop(TextItem& t) {
  bool ok = false;
  portENTER_CRITICAL(&mux);
  if (txtCount) {
    t = txtq[txtHead];
    txtHead = (txtHead + 1) % TXTQ_LEN;
    txtCount--;
    ok = true;
  }
  portEXIT_CRITICAL(&mux);
  return ok;
}

bool rxPop(RxItem& it) {
  bool ok = false;
  portENTER_CRITICAL(&mux);
  if (rxCount) {
    it = rxq[rxHead];
    rxHead = (rxHead + 1) % RXQ_LEN;
    rxCount--;
    ok = true;
  }
  portEXIT_CRITICAL(&mux);
  return ok;
}

// Local CC1101 frame - runs in the radio task
void onLocalRf433(uint8_t profile, const uint8_t* data, uint8_t len, int8_t rssi) {
  RxItem it;
  memset(&it, 0, sizeof(it));
  it.radio   = WS_RADIO_433;
  it.via     = VIA_LOCAL;
  it.profile = profile;
  it.rssi    = rssi;
  it.seenMs  = millis();
  it.len     = (len > WS_MAX_DATA) ? WS_MAX_DATA : len;
  memcpy(it.data, data, it.len);
  portENTER_CRITICAL(&mux);
  rxPushLocked(it);
  portEXIT_CRITICAL(&mux);
}

// One queued packet -> scan list + sensor table. Local and repeater, BLE and 433 all land here.
void ingestRx(const RxItem& it) {
  String key;
  TpmsFamily fam;
  if (it.radio == WS_RADIO_433) {
    key = rf433Key(it.profile, it.data, it.len);
    if (!key.length()) return;                           // unknown profile or frame too short for an ID
    fam = RF433_PROFILES[it.profile].family;
  } else {
    key = macToStr(it.mac);
    fam = (it.family > FAM_NONE && it.family < FAM_COUNT) ? (TpmsFamily)it.family : familyFromMac(key);
  }

  noteFound(key, it.radio, it.via, it.rssi, fam, String(it.name), it.data, it.len);
  if (it.len == 0) return;                               // nothing to decode (name-only advert)

  portENTER_CRITICAL(&mux);
  int si = findSensor(key);
  if (si >= 0) {
    Sensor& s = sensors[si];
    // Repeater data only if newer than what we already have, so a direct in-car reception
    // is never overwritten by older data. The repeater re-sends each reading every 10 s; a
    // copy we already have comes back with the same time give or take link jitter, so it
    // must be RPT_DUP_MS newer to count. Local frames are always taken.
    if (it.via == VIA_LOCAL || s.lastSeen == 0 || (int32_t)(it.seenMs - s.lastSeen) > (int32_t)RPT_DUP_MS) {
      memcpy(s.raw, it.data, it.len);
      s.rawLen   = it.len;
      s.rssi     = it.rssi;
      s.lastSeen = it.seenMs;
      s.fresh    = true;
      s.src      = it.via;
    }
  }
  portEXIT_CRITICAL(&mux);
}

#if !WS_ENABLE_WEB
// Built without the web page (WS_ENABLE_WEB 0): the hooks do nothing
void webBegin(bool) {}
bool webRunning() { return false; }
uint8_t webClientCount() { return 0; }
const char* webPassword() { return ""; }
void webService(String (*)(const String&)) {}
void webSubmit(const GuiSnapshot&) {}
void webSubmitLog(const GuiLog&) {}
bool webTakeCommand(char*, size_t) { return false; }
bool webHandleCommand(const String&, String, Print&) { return false; }
void webNoteRxQueue(uint32_t, uint32_t) {}
#endif

void serviceRx() {
  if (WS_ENABLE_WEB) {                // load monitor: the queue is deepest right before it is drained
    uint32_t depth, dropped;
    portENTER_CRITICAL(&mux);
    depth = rxCount;
    dropped = rxDropped;
    portEXIT_CRITICAL(&mux);
    webNoteRxQueue(depth, dropped);
  }
  RxItem it;
  while (rxPop(it)) ingestRx(it);
}

// ------------------------------------------------------------------
// RS485 link to the RF unit (only started when WS_ENABLE_LINK is 1)
// The link task polls the RF unit every WS_LINK_POLL_MS. Its sensor packets count as LOCAL
// reception (the RF unit is this unit's own receiver) and go through the receive queue.
// ------------------------------------------------------------------
bool rfUnitConnected() {
  uint32_t t;
  portENTER_CRITICAL(&mux);
  t = rfu.lastReplyMs;
  portEXIT_CRITICAL(&mux);
  return t != 0 && millis() - t < WS_LINK_LOST_MS;
}

// Packets of one DATA frame (entries start after the seq byte): [len][packet] ...
void linkHandleData(const uint8_t* p, size_t n) {
  size_t i = 1;
  while (i < n) {
    size_t len = p[i];
    if (len == 0 || i + 1 + len > n) break;
    const uint8_t* pkt = p + i + 1;
    i += 1 + len;
    if (len < sizeof(WsPktHdr)) continue;
    WsPktHdr h;
    memcpy(&h, pkt, sizeof(h));
    if (!wsHdrValid(h)) continue;

    if (h.type == WS_PKT_HEARTBEAT) {
      if (len < sizeof(WsHeartbeat)) continue;
      WsHeartbeat hb;
      memcpy(&hb, pkt, sizeof(hb));
      if (hb.role != WS_ROLE_RFUNIT) continue;
      portENTER_CRITICAL(&mux);
      rfu.lastHbMs     = millis();
      rfu.uptimeS      = hb.uptimeS;
      rfu.forwarded    = hb.forwarded;
      rfu.sensorsSeen  = hb.sensorsSeen;
      rfu.lastTpmsAgeS = hb.lastTpmsAgeS;
      rfu.flags        = hb.flags;
      rfu.radioMode    = hb.radioMode;
      rfu.rfProfile    = hb.rfProfile;
      portEXIT_CRITICAL(&mux);
    } else if (h.type == WS_PKT_TEXT) {
      // RF unit console output; the end of a command's answer stops it riding in the polls
      portENTER_CRITICAL(&mux);
      textPushLocked(TXT_RFUNIT, pkt, len);
      if (len >= offsetof(WsTextPkt, text) && (pkt[offsetof(WsTextPkt, flags)] & WS_TEXT_END) &&
          pkt[offsetof(WsTextPkt, cmdId)] == rfCmdId)
        rfCmdId = 0;
      portEXIT_CRITICAL(&mux);
    } else {
      RxItem it;
      if (!pktToRxItem(pkt, (int)len, VIA_LOCAL, it)) continue;
      portENTER_CRITICAL(&mux);
      rxPushLocked(it);
      portEXIT_CRITICAL(&mux);
    }
  }
}

void linkTask(void*) {
  static WsLinkParser parser;
  static uint8_t frame[WS_LINK_MAX_PAYLOAD + 6];
  static uint8_t pollBuf[sizeof(WsLinkPoll) + WS_CMD_MAX];
  static_assert(sizeof(pollBuf) <= WS_LINK_MAX_PAYLOAD, "poll with a command must fit in one frame");
  uint8_t lastSeq = 0;                       // last DATA frame accepted; acknowledged in every poll
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(WS_LINK_POLL_MS));

    // The poll acknowledges the last frame and carries the radio settings saved here
    WsLinkPoll poll;
    poll.ackSeq    = lastSeq;
    poll.radioMode = radioMode;
    poll.rfProfile = rf433ActiveProfile();
    poll.filter    = prefixFilter ? 1 : 0;
    // A pending console command (rf <command>) goes in every poll until its answer ends
    size_t plen = sizeof(poll);
    portENTER_CRITICAL(&mux);
    poll.cmdId = rfCmdId;
    if (rfCmdId) {
      memcpy(pollBuf + sizeof(poll), rfCmdText, rfCmdLen);
      plen += rfCmdLen;
    }
    portEXIT_CRITICAL(&mux);
    memcpy(pollBuf, &poll, sizeof(poll));
    uint32_t bytes = 0, echoes = 0;
    while (WS_LINK_SERIAL.available()) { WS_LINK_SERIAL.read(); bytes++; }   // leftovers belong to an earlier poll
    parser.reset();
    size_t fl = wsLinkBuild(frame, WS_LINK_POLL, pollBuf, (uint8_t)plen);
    wsLinkSend(frame, fl);

    bool got = false;
    uint32_t t0 = millis();
    while (!got && millis() - t0 < WS_LINK_REPLY_MS) {
      while (WS_LINK_SERIAL.available()) {
        bytes++;
        if (!parser.feed((uint8_t)WS_LINK_SERIAL.read())) continue;
        if (parser.type == WS_LINK_POLL) { echoes++; continue; }       // our own poll echoed back
        if (parser.type != WS_LINK_DATA || parser.len < 1) continue;
        got = true;
        break;
      }
      if (!got) vTaskDelay(1);
    }

    uint8_t seq = got ? parser.buf[0] : 0;
    bool dup = got && seq != 0 && seq == lastSeq;
    portENTER_CRITICAL(&mux);
    rfu.polls++;
    rfu.rxBytes += bytes;
    rfu.echoes += echoes;
    rfu.badFrames = parser.crcErrors;
    if (got) { rfu.replies++; rfu.lastReplyMs = millis(); }
    else     rfu.noReply++;
    if (dup) rfu.dupFrames++;
    portEXIT_CRITICAL(&mux);

    // seq 0 = nothing in it; a repeat (our ack was lost) is already in hand
    if (!got || seq == 0 || dup) continue;
    lastSeq = seq;
    linkHandleData(parser.buf, parser.len);
  }
}

void startLink() {
  wsLinkBegin();
  xTaskCreate(linkTask, "link", 4096, nullptr, 3, nullptr);
  Con.println("Receiving through the RF unit on RS485 (this board's own BLE and CC1101 are not used)");
  wsLinkPrintPins(Con);
}

void printRfUnit() {
  RfUnitInfo r;
  portENTER_CRITICAL(&mux);
  r = rfu;
  portEXIT_CRITICAL(&mux);
  uint32_t now = millis();
  bool conn = rfUnitConnected();

  Con.printf("RF unit       : %s\n", conn ? "CONNECTED" :
                (r.replies ? "NOT ANSWERING" : "never answered - check power and wiring (A-A, B-B, GND)"));
  if (r.lastReplyMs) Con.printf("Last answer   : %lu ms ago\n", (unsigned long)(now - r.lastReplyMs));
  Con.printf("Link          : %lu polls, %lu answered, %lu unanswered, %lu repeats, %lu bad frames\n",
                (unsigned long)r.polls, (unsigned long)r.replies, (unsigned long)r.noReply,
                (unsigned long)r.dupFrames, (unsigned long)r.badFrames);
  Con.printf("Received      : %lu bytes, %lu of our own polls heard back\n",
                (unsigned long)r.rxBytes, (unsigned long)r.echoes);
  if (r.swapped) Con.printf("RS485 pins    : SWAPPED for testing: RX %d  TX %d (not saved; 'rfunit swap' again to undo)\n",
                               WS_LINK_TX, WS_LINK_RX);
  else wsLinkPrintPins(Con);
  if (!conn) {
    // Where the signal stops. This board's transceiver keeps its receiver on, so it should
    // hear its own polls; if it does, the polls are on the bus.
    if (r.rxBytes == 0)
      Con.println("Diagnosis     : nothing received, not even our own polls. Check the RS485 pins here (try 'rfunit swap'),\n"
                     "                and that nothing else uses the RS485 terminals.");
    else if (r.echoes == 0)
      Con.println("Diagnosis     : bytes arrive but no valid frames, not even our own polls: noise or wrong polarity.\n"
                     "                Turn termination off (SW2 here, 120R on the MAX3485 module) and check A-A, B-B.");
    else if (r.badFrames)
      Con.println("Diagnosis     : our polls are on the bus; the RF unit's answers arrive damaged. Remove the 120R on the\n"
                     "                MAX3485 module / SW2 here, check A-A, B-B, GND.");
    else
      Con.println("Diagnosis     : our polls are on the bus but the RF unit does not answer. Check the RF unit's own USB\n"
                     "                serial: it reports what it receives every 5 s. Check RO->RX, DI<-TX, DE+/RE->DE pin, 3.3 V.");
  }
  if (r.lastHbMs) {
    Con.printf("RF unit up    : %lu s, forwarded %lu packets\n", (unsigned long)r.uptimeS, (unsigned long)r.forwarded);
    Con.printf("RF unit radio : %s  (BLE %s, 433 %s), 433 profile %u\n", wsRadioModeName(r.radioMode),
                  !(r.radioMode & WS_RADIO_BLE) ? "off" : ((r.flags & WS_FLAG_BLE_OK) ? "OK" : "FAULT"),
                  !(r.radioMode & WS_RADIO_433) ? "off" : ((r.flags & WS_FLAG_RF433_OK) ? "OK" : "NOT RUNNING"),
                  (unsigned)r.rfProfile);
    Con.printf("RF unit filter: %s\n", (r.flags & WS_FLAG_FILTER_OFF) ? "OFF (forwarding every BLE device)" : "ON");
    if (r.lastTpmsAgeS == 0xFFFF) Con.printf("TPMS heard    : %u sensor(s) in last 60 s, none yet\n", r.sensorsSeen);
    else Con.printf("TPMS heard    : %u sensor(s) in last 60 s, newest %u s ago\n", r.sensorsSeen, r.lastTpmsAgeS);
  }
}

// Called from loop(): announces the RF unit appearing / disappearing
void serviceRfUnit() {
  if (!WS_ENABLE_LINK) return;
  static bool was = false;
  static bool everConnected = false;
  bool now = rfUnitConnected();
  if (now == was) return;
  was = now;
  if (now) { everConnected = true; Con.println("RF unit connected"); }
  else if (everConnected) Con.println("WARNING: RF unit not answering - no tyre data until it is back");
}

// ------------------------------------------------------------------
// Remote console (rf / rpt)
// ------------------------------------------------------------------

// Text the RF unit or repeater printed by itself (or late output of a command that timed
// out), each line tagged with where it came from
void printUnsolicited(const TextItem& t) {
  static bool lineStart[3] = {true, true, true};
  bool& ls = lineStart[t.src < 3 ? t.src : 0];
  const char* tag = (t.src == TXT_RPT) ? "[Repeater] " : "[RF unit] ";
  for (size_t i = 0; i < t.len; i++) {
    if (ls) { Con.print(tag); ls = false; }
    Con.write((uint8_t)t.text[i]);
    if (t.text[i] == '\n') ls = true;
  }
}

// Called from loop(): prints whatever the remote units sent outside a command
void serviceRemoteText() {
  TextItem t;
  while (textPop(t)) printUnsolicited(t);
}

bool sendRepeaterCmd(const uint8_t* mac, uint8_t id, const String& text) {
  if (!esp_now_is_peer_exist(mac)) {          // unicast: ESP-NOW acknowledges and retries it
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, mac, 6);
    peer.channel = 0;
    peer.ifidx   = WIFI_IF_STA;
    peer.encrypt = false;
    if (esp_now_add_peer(&peer) != ESP_OK) return false;
  }
  WsCmdPkt p;
  memset(&p, 0, sizeof(p));
  wsInitHdr(p.h, WS_PKT_CMD);
  p.cmdId = id;
  size_t n = text.length();
  if (n > WS_CMD_MAX) n = WS_CMD_MAX;
  memcpy(p.text, text.c_str(), n);
  return esp_now_send(mac, (const uint8_t*)&p, offsetof(WsCmdPkt, text) + n) == ESP_OK;
}

// Runs a console command on the RF unit or the repeater and prints its output here. Blocks
// until the answer ends (or nothing arrives for REMOTE_IDLE_MS); sensor data keeps flowing.
void remoteCommand(uint8_t target, String text) {
  text.trim();
  const char* who = (target == TXT_RFUNIT) ? "RF unit" : "Repeater";
  if (text.length() == 0) {
    Con.printf("Usage: %s <command>   runs a command on the %s, e.g. %s status / %s help\n",
                  target == TXT_RFUNIT ? "rf" : "rpt", who, target == TXT_RFUNIT ? "rf" : "rpt",
                  target == TXT_RFUNIT ? "rf" : "rpt");
    return;
  }
  if (text.length() > WS_CMD_MAX) { Con.printf("Command too long (max %d characters)\n", WS_CMD_MAX); return; }

  uint8_t mac[6] = {0};
  if (target == TXT_RFUNIT) {
    if (!WS_ENABLE_LINK) { Con.println("This build receives with its own radios (WS_ENABLE_LINK 0): no RF unit."); return; }
    if (!rfUnitConnected()) { Con.println("RF unit not connected - check its power and the RS485 wiring."); return; }
  } else {
    bool paired;
    portENTER_CRITICAL(&mux);
    paired = rpt.paired;
    memcpy(mac, rpt.mac, 6);
    portEXIT_CRITICAL(&mux);
    if (!paired) { Con.println("No repeater paired - use 'repeater scan' and 'repeater add <idx>'."); return; }
    if (repeaterState() != RS_ACTIVE) Con.println("Note: the repeater has not been heard recently - trying anyway.");
  }

  serviceRemoteText();                         // anything already waiting is not part of this answer
  if (++cmdCounter == 0) cmdCounter = 1;
  uint8_t id = cmdCounter;
  if (target == TXT_RFUNIT) {
    portENTER_CRITICAL(&mux);
    memcpy(rfCmdText, text.c_str(), text.length());
    rfCmdLen = (uint8_t)text.length();
    rfCmdId = id;
    portEXIT_CRITICAL(&mux);
  } else if (!sendRepeaterCmd(mac, id, text)) {
    Con.println("ESP-NOW send failed.");
    return;
  }

  uint32_t lastAct = millis(), lastSend = lastAct;
  int  sends = 1;
  bool any = false, done = false, lineStart = true;
  while (!done) {
    TextItem t;
    while (!done && textPop(t)) {
      if (t.src == target && t.cmdId == id) {
        any = true;
        lastAct = millis();
        if (t.len) {
          Con.write((const uint8_t*)t.text, t.len);
          lineStart = t.text[t.len - 1] == '\n';
        }
        if (t.flags & WS_TEXT_END) done = true;
      } else {
        printUnsolicited(t);
      }
    }
    if (done) break;
    uint32_t now = millis();
    if (target == TXT_RPT && !any) {
      // ESP-NOW has its own retries; this covers a repeater busy with a BLE scan slice
      if (sends < RPT_SENDS && now - lastSend >= RPT_RESEND_MS) {
        sendRepeaterCmd(mac, id, text);
        sends++;
        lastSend = now;
      }
      if (sends >= RPT_SENDS && now - lastSend >= RPT_RESEND_MS) break;
    } else if (now - lastAct >= REMOTE_IDLE_MS) {
      break;
    }
    if (target == TXT_RFUNIT && !rfUnitConnected()) break;
    serviceRx();                               // keep sensor data moving while we wait
    delay(5);
  }

  if (target == TXT_RFUNIT) {
    portENTER_CRITICAL(&mux);
    if (rfCmdId == id) rfCmdId = 0;
    portEXIT_CRITICAL(&mux);
  }
  if (!lineStart) Con.println();
  if (!done) Con.printf("(%s: %s)\n", who, any ? "answer incomplete - it stopped sending" : "no answer");
}

// The receive callback signature differs between arduino-esp32 core 2.x and 3.x
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void onNowRecv(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
  handleNowPacket(info->src_addr, data, len, info->rx_ctrl ? info->rx_ctrl->rssi : 0);
}
#else
void onNowRecv(const uint8_t* mac, const uint8_t* data, int len) {
  handleNowPacket(mac, data, len, 0);
}
#endif

bool startEspNow() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(WS_NOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) {
    Con.println("ESP-NOW init failed - repeater support unavailable");
    return false;
  }
  esp_now_register_recv_cb(onNowRecv);
  Con.printf("ESP-NOW ready (channel %d, net id 0x%02X)\n", WS_NOW_CHANNEL, WS_NOW_NET_ID);
  return true;
}

void printDiscovered() {
  Discovered d[MAX_DISCOVERED];
  uint8_t pairedMac[6];
  bool paired;
  portENTER_CRITICAL(&mux);
  memcpy(d, seenRpt, sizeof(d));
  memcpy(pairedMac, rpt.mac, 6);
  paired = rpt.paired;
  portEXIT_CRITICAL(&mux);

  bool any = false;
  uint32_t now = millis();
  for (size_t i = 0; i < MAX_DISCOVERED; i++) {
    if (!d[i].used) continue;
    if (!any) Con.println("Idx  MAC                Name          RSSI   Heard");
    any = true;
    char rs[8];
    if (d[i].rssi != 0) snprintf(rs, sizeof(rs), "%d", d[i].rssi); else snprintf(rs, sizeof(rs), "n/a");
    Con.printf("%-4u %s  %-12s  %-5s  %lus ago%s\n", (unsigned)i, macToStr(d[i].mac).c_str(),
                  d[i].name[0] ? d[i].name : "(unnamed)", rs, (unsigned long)((now - d[i].lastHeard) / 1000),
                  (paired && macEq(d[i].mac, pairedMac)) ? "  [paired]" : "");
  }
  if (!any) Con.println("No TPMS repeaters heard. Is it powered, and are channel and net id the same on both units?");
  else      Con.println("Use: repeater add <idx>");
}

void printRepeater() {
  RepeaterInfo r;
  RepeaterMode m;
  portENTER_CRITICAL(&mux);
  r = rpt; m = rptMode;
  portEXIT_CRITICAL(&mux);

  Con.printf("Repeater mode : %s\n", m == RPT_OFF ? "OFF" : (m == RPT_AUTO ? "AUTO" : "ON"));
  if (!rptAllowed)
    Con.printf("               not used: %s (the repeater is only used with a trailer)\n",
               vehType == VT_CAR_TRAILER ? "the trailer is switched off" : "the vehicle has no trailer");
  Con.printf("Repeater state: %s\n", repeaterStateName(repeaterState()));
  Con.printf("Paired MAC    : %s\n", r.paired ? macToStr(r.mac).c_str() : "(none)");
  if (r.paired && r.name[0]) Con.printf("Repeater name : %s\n", r.name);
  if (r.paired && r.lastHeard != 0) {
    Con.printf("Last heard    : %lu s ago", (unsigned long)((millis() - r.lastHeard) / 1000));
    if (r.rssi != 0) Con.printf(" (link %d dBm)", r.rssi);
    Con.println();
    Con.printf("Repeater up   : %lu s, forwarded %lu packets\n",
                  (unsigned long)r.uptimeS, (unsigned long)r.forwarded);
    Con.printf("Repeater radio: %s  (BLE %s, 433 %s)\n", wsRadioModeName(r.radioMode),
                  !(r.radioMode & WS_RADIO_BLE) ? "off" : ((r.flags & WS_FLAG_BLE_OK) ? "OK" : "FAULT"),
                  !(r.radioMode & WS_RADIO_433) ? "off" : ((r.flags & WS_FLAG_RF433_OK) ? "OK" : "NOT RUNNING"));
    if (r.lastTpmsAgeS == 0xFFFF) Con.printf("TPMS heard    : %u sensor(s) in last 60 s, no adverts yet\n", r.sensorsSeen);
    else Con.printf("TPMS heard    : %u sensor(s) in last 60 s, newest %u s ago\n", r.sensorsSeen, r.lastTpmsAgeS);
    if (r.supplyMv) Con.printf("Repeater supply: %.2f V\n", r.supplyMv / 1000.0f);
  }
}

void repeaterCommand(String rest) {
  String sub = nextWord(rest);
  sub.toLowerCase();

  if (sub.length() == 0) { printRepeater(); return; }

  if (sub == "off") {
    rptMode = RPT_OFF; saveRepeater();
    Con.println("Repeater OFF - standalone: only sensors in range of this unit are read.");
  } else if (sub == "auto") {
    rptMode = RPT_AUTO; saveRepeater();
    Con.println("Repeater AUTO - will be used automatically whenever the paired repeater is heard.");
  } else if (sub == "on") {
    rptMode = RPT_ON; saveRepeater();
    Con.println("Repeater ON - a warning is shown if the repeater is not heard.");
  } else if (sub == "scan" || sub == "list") {
    if (sub == "scan") {
      int sec = rest.length() ? rest.toInt() : 7;      // repeaters beat every 5 s
      if (sec < 2 || sec > 30) sec = 7;
      portENTER_CRITICAL(&mux);
      memset(seenRpt, 0, sizeof(seenRpt));
      portEXIT_CRITICAL(&mux);
      Con.printf("Listening for repeaters for %d s...\n", sec);
      uint32_t t0 = millis();
      while (millis() - t0 < (uint32_t)sec * 1000) delay(20);   // ESP-NOW callbacks keep running
      rptScanSeq++;
    }
    printDiscovered();
  } else if (sub == "add") {
    Discovered d;
    bool ok = false;
    int idx = rest.toInt();
    if (rest.length() > 0 && idx >= 0 && idx < (int)MAX_DISCOVERED) {
      portENTER_CRITICAL(&mux);
      if (seenRpt[idx].used) { d = seenRpt[idx]; ok = true; }
      portEXIT_CRITICAL(&mux);
    }
    if (!ok) { Con.println("Bad index - run 'repeater scan' first."); return; }
    if (rptMode == RPT_OFF) { rptMode = RPT_AUTO; Con.println("Mode set to AUTO (pairing needs the repeater enabled)."); }
    portENTER_CRITICAL(&mux);
    memcpy(rpt.mac, d.mac, 6);
    memcpy(rpt.name, d.name, WS_NAME_LEN + 1);
    rpt.paired = true;
    rpt.lastHeard = d.lastHeard;     // it was just heard, so it shows ACTIVE straight away
    portEXIT_CRITICAL(&mux);
    saveRepeater();
    Con.printf("Paired with %s (%s)\n", d.name[0] ? d.name : "unnamed", macToStr(d.mac).c_str());
    guiNote("Paired with repeater %s", d.name[0] ? d.name : macToStr(d.mac).c_str());
  } else if (sub == "unpair") {
    portENTER_CRITICAL(&mux);
    rpt.paired = false; rpt.lastHeard = 0; memset(rpt.mac, 0, 6); rpt.name[0] = 0;
    portEXIT_CRITICAL(&mux);
    saveRepeater();
    Con.println("Repeater forgotten.");
  } else if (sub == "mac") {
    uint8_t m[6];
    if (!parseMacBytes(rest, m)) { Con.println("Bad MAC. Use aa:bb:cc:dd:ee:ff"); return; }
    portENTER_CRITICAL(&mux);
    memcpy(rpt.mac, m, 6); rpt.paired = true; rpt.lastHeard = 0; rpt.name[0] = 0;
    portEXIT_CRITICAL(&mux);
    saveRepeater();
    Con.printf("Paired with %s\n", macToStr(m).c_str());
  } else {
    Con.println("Usage: repeater [auto|on|off|scan|add <idx>|unpair|mac <mac>]");
  }
}

// Called from loop(): saves a new pairing, and announces the repeater appearing/disappearing
void serviceRepeater() {
  static RepeaterState last = RS_DISABLED;
  RepeaterState now = repeaterState();
  if (now != last) {
    if (now == RS_ACTIVE) {
      Con.printf("Repeater %s detected - repeater mode ACTIVE (in-car sensors still read locally)\n",
                    macToStr(rpt.mac).c_str());
    } else if (last == RS_ACTIVE && now != RS_DISABLED) {
      if (rptMode == RPT_ON) Con.println("WARNING: repeater lost (mode ON)");
      else                   Con.println("Repeater not heard - running standalone");
    }
    last = now;
  }
}

// ------------------------------------------------------------------
// Scanning
// ------------------------------------------------------------------
void runScan(int seconds) {
  pScan->start(seconds, false);   // blocking
  pScan->clearResults();          // free the library's internal result store
}

// Listens on every enabled local radio plus the repeater. BLE scans in 1 s slices so queued
// 433 frames and repeater packets are taken in between.
void doScanCommand(int seconds) {
  serviceRx();                     // older queued packets belong to before the scan
  portENTER_CRITICAL(&mux);
  found.clear();
  collectFound = true;
  portEXIT_CRITICAL(&mux);

  uint8_t m = radioMode;
  bool rptOn = rptMode != RPT_OFF && rptAllowed && rpt.paired;
  if (WS_ENABLE_LINK)
    Con.printf("Scanning for %d s (RF unit %s%s%s)...\n", seconds, wsRadioModeName(m),
                  rfUnitConnected() ? "" : " - RF unit NOT CONNECTED, see 'rfunit'", rptOn ? " + repeater" : "");
  else
    Con.printf("Scanning for %d s (local %s%s%s)...\n", seconds, wsRadioModeName(m),
                  (m & WS_RADIO_433) && !rf433Ok() ? " - 433 receiver not running, see 'radio'" : "",
                  rptOn ? " + repeater" : "");
  uint32_t t0 = millis();
  while (millis() - t0 < (uint32_t)seconds * 1000) {
    if ((m & WS_RADIO_BLE) && pScan) runScan(1);
    else                             delay(50);
    serviceRx();
  }

  portENTER_CRITICAL(&mux);
  collectFound = false;
  portEXIT_CRITICAL(&mux);

  foundSeq++;                      // the screen shows the new list
  printFound();
}

void printFound() {
  if (found.empty()) { Con.println("No devices found."); return; }
  Con.println("Idx  Radio Via    Address / ID            RSSI  Family           Name / Data");
  for (size_t i = 0; i < found.size(); i++) {
    const FoundDevice& f = found[i];
    bool is433 = f.radio == WS_RADIO_433;
    Con.printf("%-4u %-5s %-6s %-22s  %4d  %-16s %s%s%s\n", (unsigned)i, is433 ? "433" : "BLE",
                  f.via == VIA_RPT ? "RPT" : "LOCAL", f.addr.c_str(), f.rssi, familyName(f.family),
                  f.name.length() ? f.name.c_str() : (is433 ? "" : "(no name)"),
                  f.dataHex.length() ? (is433 ? "data=" : "  mfg=") : "",
                  f.dataHex.c_str());
  }
  Con.println("Use: add <idx> [name]");
}

// ------------------------------------------------------------------
// Sensor management
// ------------------------------------------------------------------
void addSensor(const String& addr, const String& label, TpmsFamily family) {
  if (findSensor(addr) >= 0) { Con.println("Already monitoring that sensor."); return; }
  if (sensors.size() >= MAX_SENSORS) { Con.println("Sensor list full."); return; }
  if (label.length() && !validName(label)) return;
  Sensor s;
  s.addr  = addr;
  s.family = (family != FAM_NONE) ? family : FAM_GENERIC;
  s.label = label.length() ? label : ("S" + String(sensors.size() + 1));
  portENTER_CRITICAL(&mux);
  sensors.push_back(s);
  portEXIT_CRITICAL(&mux);
  saveSensors();
  Con.printf("Added [%u] %s as '%s' (%s). Set it up with: name %u <name>  and  assign %u car|trailer\n",
                (unsigned)(sensors.size() - 1), addr.c_str(), s.label.c_str(), familyName(s.family),
                (unsigned)(sensors.size() - 1), (unsigned)(sensors.size() - 1));
}

// Index argument for name/assign; -1 (and a message) if missing or out of range
int sensorIndexArg(String& rest) {
  String w = nextWord(rest);
  if (w.length() == 0 || !isDigit(w[0]) || w.toInt() >= (int)sensors.size()) {
    Con.println("Bad sensor index - see 'sensors'.");
    return -1;
  }
  return w.toInt();
}

// Warn (but allow) two tyres with the same name on the same vehicle
void checkDuplicateName(int idx) {
  for (size_t i = 0; i < sensors.size(); i++) {
    if ((int)i == idx) continue;
    if (sensors[i].vehicle == sensors[idx].vehicle && sensors[i].label.equalsIgnoreCase(sensors[idx].label))
      Con.printf("Warning: sensor [%u] already has this name on this vehicle.\n", (unsigned)i);
  }
}

// name <idx> <name...>   e.g. name 0 Axle 1 Right
void nameCommand(String rest) {
  int idx = sensorIndexArg(rest);
  if (idx < 0) return;
  rest.trim();
  if (!validName(rest)) return;
  sensors[idx].label = rest;     // only loop() reads label: no mux needed
  saveSensors();
  Con.printf("[%d] %s is now '%s'\n", idx, sensors[idx].addr.c_str(), sensorTitle(sensors[idx]).c_str());
  checkDuplicateName(idx);
}

// assign <idx> car|trailer|none
void assignCommand(String rest) {
  int idx = sensorIndexArg(rest);
  if (idx < 0) return;
  rest.trim();
  rest.toLowerCase();
  uint8_t v;
  if      (rest == "car")     v = VEH_CAR;
  else if (rest == "trailer" || rest == "caravan") v = VEH_TRAILER;
  else if (rest == "none")    v = VEH_NONE;
  else { Con.println("Usage: assign <idx> car|trailer|none"); return; }
  sensors[idx].vehicle = v;
  saveSensors();
  Con.printf("[%d] '%s' assigned to %s\n", idx, sensors[idx].label.c_str(),
                v == VEH_NONE ? "no vehicle" : vehicleName(v));
  checkDuplicateName(idx);
}

// A name the user has not chosen: "S3" from addSensor(), or the long name of the position
bool isAutoLabel(const String& label, uint8_t oldPos) {
  if (label.length() >= 2 && label[0] == 'S') {
    bool digits = true;
    for (size_t i = 1; i < label.length(); i++) if (!isDigit(label[i])) digits = false;
    if (digits) return true;
  }
  return oldPos != POS_NONE && label == posLongName(oldPos);
}

// pos <idx> 1L..4R|spare|none   e.g. pos 0 1R = axle 1 (front), right side
void posCommand(String rest) {
  int idx = sensorIndexArg(rest);
  if (idx < 0) return;
  uint8_t p;
  if (!parsePos(rest, p)) {
    Con.printf("Usage: pos <idx> <axle><L|R>|spare|none   (axle 1..%u, 1 = front), e.g. pos 0 1R\n",
                  (unsigned)MAX_AXLES);
    return;
  }
  Sensor& sn = sensors[idx];
  // Names still at their default follow the position, so "pos 0 1R" also names it "Axle 1 Right"
  if (p != POS_NONE && isAutoLabel(sn.label, sn.pos)) sn.label = posLongName(p);
  sn.pos = p;
  saveSensors();
  Con.printf("[%d] '%s' position %s\n", idx, sensorTitle(sn).c_str(), posName(p).c_str());
  if (sn.vehicle == VEH_NONE && p != POS_NONE)
    Con.printf("Note: also put it on a vehicle: assign %d car|trailer\n", idx);
  for (size_t i = 0; i < sensors.size(); i++) {
    if ((int)i != idx && p != POS_NONE && sensors[i].vehicle == sn.vehicle && sensors[i].pos == p)
      Con.printf("Warning: sensor [%u] already has this position on this vehicle.\n", (unsigned)i);
  }
}

void removeSensor(int idx) {
  if (idx < 0 || idx >= (int)sensors.size()) { Con.println("Bad index."); return; }
  String title = sensorTitle(sensors[idx]);
  logCloseSensor(sensors[idx].addr);
  portENTER_CRITICAL(&mux);
  sensors.erase(sensors.begin() + idx);
  portEXIT_CRITICAL(&mux);
  saveSensors();
  Con.println("Removed.");
  guiNote("Removed %s", title.c_str());
}

// Sensor key typed or from the screen -> normalised key ("" if not valid)
String keyArg(String k) {
  k.trim();
  k.toLowerCase();
  if (!isRf433Key(k)) k = normMac(k);
  return validKey(k) ? k : String();
}

// place <key> car|trailer|bike|none [pos]: add the sensor if it is not monitored yet, put it on
// a vehicle and a wheel. This is what tapping a wheel on the screen sends. A sensor already on
// that wheel is moved off it (to "not placed"). Starts monitoring if it was off.
void placeCommand(String rest) {
  String key = keyArg(nextWord(rest));
  String veh = nextWord(rest);
  veh.toLowerCase();
  uint8_t v, p = POS_NONE;
  if      (veh == "car" || veh == "bike")        v = VEH_CAR;
  else if (veh == "trailer" || veh == "caravan") v = VEH_TRAILER;
  else if (veh == "none")                        v = VEH_NONE;
  else v = 0xFF;
  if (!key.length() || v == 0xFF || (rest.length() && !parsePos(rest, p))) {
    Con.println("Usage: place <mac|433 key> car|trailer|none [1L..4R|1C|spare]");
    return;
  }
  if (v == VEH_NONE) p = POS_NONE;

  int idx = findSensor(key);
  if (idx < 0) {
    TpmsFamily fam = FAM_NONE;                         // family the scan recognised, if any
    for (auto& f : found) if (f.addr == key && f.family != FAM_NONE) fam = f.family;
    if (fam == FAM_NONE) fam = familyFromKey(key);
    addSensor(key, "", fam);
    idx = findSensor(key);
    if (idx < 0) { guiNote("Could not add %s: the sensor list is full (max %u)", key.c_str(), (unsigned)MAX_SENSORS); return; }
  }

  String moved;
  if (v != VEH_NONE && p != POS_NONE) {
    for (size_t i = 0; i < sensors.size(); i++) {
      Sensor& o = sensors[i];
      if ((int)i == idx || o.vehicle != v || o.pos != p) continue;
      if (isAutoLabel(o.label, o.pos)) o.label = "S" + String(i + 1);
      o.pos = POS_NONE;
      o.vehicle = VEH_NONE;
      moved = o.label;
      Con.printf("[%u] %s moved off that wheel (not placed now)\n", (unsigned)i, o.addr.c_str());
    }
  }

  Sensor& sn = sensors[idx];
  if (isAutoLabel(sn.label, sn.pos)) sn.label = (p != POS_NONE) ? posLongName(p) : ("S" + String(idx + 1));
  sn.vehicle = v;
  sn.pos = p;
  saveSensors();
  Con.printf("[%d] %s is now '%s' (%s)\n", idx, key.c_str(), sensorTitle(sn).c_str(),
                v == VEH_NONE ? "not placed" : posName(p).c_str());
  if (moved.length()) guiNote("%s set as %s. %s is no longer placed.", key.c_str(), sensorTitle(sn).c_str(), moved.c_str());
  else if (v == VEH_NONE) guiNote("%s is monitored but not placed on a wheel", key.c_str());
  else guiNote("%s set as %s", key.c_str(), sensorTitle(sn).c_str());

  if (!monitoring) {
    monitoring = true;
    monitorStartMs = millis();
    Con.println("Monitoring ON");
  }
}

// vehicle [bike|car|car+trailer|trailer [axles 1-4] [spare|nospare]]: what is monitored (for the
// wheel picture on the screen; tyres keep their places)
void vehicleCommand(String rest) {
  String w = nextWord(rest);
  w.toLowerCase();
  if (w.length() == 0) {
    Con.printf("Vehicle: %s", vehTypeName(vehType));
    if (vehType == VT_CAR_TRAILER) Con.printf(", trailer axles %u, trailer %s", (unsigned)trailerAxles, trailerOn ? "on" : "OFF");
    if (vehType != VT_BIKE && vehType != VT_NONE) Con.printf(", spare tyres %s", spareTyres ? "yes" : "no");
    Con.println();
    return;
  }
  uint8_t t;
  if      (w == "bike")                                                    t = VT_BIKE;
  else if (w == "car")                                                     t = VT_CAR;
  else if (w == "car+trailer" || w == "trailer" || w == "caravan" || w == "car+caravan") t = VT_CAR_TRAILER;
  else { Con.println("Usage: vehicle [bike|car|car+trailer] [axles 1-4] [spare|nospare]"); return; }
  uint8_t axles = trailerAxles;
  bool spare = (vehType == VT_NONE) ? true : spareTyres;
  while (rest.length()) {
    String o = nextWord(rest);
    o.toLowerCase();
    if (o == "axles") continue;
    if (o == "spare")                         spare = true;
    else if (o == "nospare" || o == "no-spare") spare = false;
    else if (isDigit(o[0]) && o.toInt() >= 1 && o.toInt() <= MAX_AXLES) axles = (uint8_t)o.toInt();
    else { Con.printf("Not understood: %s\n", o.c_str()); return; }
  }
  if (t == VT_BIKE) spare = false;
  if (t == VT_CAR_TRAILER && vehType != VT_CAR_TRAILER) trailerOn = true;   // a trailer set up again is in use
  vehType = t;
  trailerAxles = axles;
  spareTyres = spare;
  saveVehicle();
  applyTrailerState(true);
  vehicleCommand("");
  guiNote("Vehicle saved: %s", vehTypeName(vehType));
}

// trailer [on|off]: the trailer is hitched or not (car + trailer only). Off keeps the trailer's
// sensors with their names and wheels, but stops showing and checking them and stops using the
// repeater, so unhitching raises no "sensor lost" alarms. On brings it all back as it was.
void trailerCommand(String rest) {
  rest.trim();
  rest.toLowerCase();
  if (rest.length() == 0) {
    if (vehType == VT_CAR_TRAILER)
      Con.printf("Trailer %s\n", trailerOn ? "ON: its tyres are monitored and the repeater is used"
                                           : "OFF: its tyres are not shown or checked, and the repeater is not used");
    else if (vehType == VT_NONE)
      Con.println("Vehicle not set up: every tyre is monitored and the repeater is used.");
    else
      Con.printf("No trailer: the vehicle is set to %s, so trailer tyres and the repeater are not used.\n", vehTypeName(vehType));
    return;
  }
  bool on;
  if      (rest == "on")  on = true;
  else if (rest == "off") on = false;
  else { Con.println("Usage: trailer [on|off]"); return; }
  if (vehType != VT_CAR_TRAILER) {
    Con.printf("The vehicle is set to %s, without a trailer. Set it with: vehicle car+trailer\n", vehTypeName(vehType));
    return;
  }
  if (on == trailerOn) { Con.printf("Trailer is already %s.\n", on ? "on" : "off"); return; }
  trailerOn = on;
  saveVehicle();
  applyTrailerState(true);
}

// dim [on|off|<10-90>]: night setting for the touchscreen. A number sets the dimmed brightness in %
// and dims. The 5B's backlight is only on or off, so the screen darkens the picture (uiDimApply).
void dimCommand(String rest) {
  rest.trim();
  rest.toLowerCase();
  if (!WS_ENABLE_GUI) { Con.println("This unit has no touchscreen."); return; }
  if (rest.length() == 0) {
    Con.printf("Screen dim %s (brightness when dimmed: %u %%)\n", screenDim ? "ON" : "off", (unsigned)dimPct);
    return;
  }
  if      (rest == "on")  screenDim = true;
  else if (rest == "off") screenDim = false;
  else {
    int p = rest.toInt();
    if (p < 10 || p > 90) { Con.println("Usage: dim [on|off|<10-90>]   (a number is the brightness in % when dimmed)"); return; }
    dimPct = (uint8_t)p;
    screenDim = true;
  }
  saveDim();
  Con.printf("Screen dim %s (brightness when dimmed: %u %%)\n", screenDim ? "ON" : "off", (unsigned)dimPct);
}

// lcd [clock <12-24> | bounce <rows> | default]: the RGB panel's pixel clock (MHz) and bounce
// buffer height (rows), saved and used at the next start-up. Flickering lines on the 5B mean the
// refresh, which streams the frame from PSRAM, falls behind: a lower clock needs less PSRAM
// bandwidth (fewer frames/s), taller bounce buffers give more slack (2 x rows x 2 KB on-chip RAM).
void lcdCommand(String rest) {
  rest.trim();
  rest.toLowerCase();
  if (!WS_ENABLE_GUI) { Con.println("This unit has no touchscreen."); return; }
  String word = rest, arg;
  int sp = rest.indexOf(' ');
  if (sp >= 0) { word = rest.substring(0, sp); arg = rest.substring(sp + 1); arg.trim(); }
  if (rest.length() == 0) {
    guiLcdPrint(Con);
    Con.printf("Saved for the next start: clock %s, bounce %s\n",
               lcdClockMHz ? (String(lcdClockMHz) + " MHz").c_str() : "default (21 MHz)",
               lcdBounceRows ? (String(lcdBounceRows) + " rows").c_str() : "default (10 rows)");
    return;
  }
  if (word == "clock") {
    int mhz = arg.toInt();
    if (arg == "default") mhz = 0;
    else if (mhz < 12 || mhz > 24) { Con.println("Usage: lcd clock <12-24>|default   (pixel clock in MHz; the board's default is 21)"); return; }
    lcdClockMHz = (uint8_t)mhz;
  } else if (word == "bounce") {
    int rows = arg.toInt();
    if (arg == "default") rows = 0;
    else if (!guiLcdBounceRowsValid(rows)) { Con.println("Usage: lcd bounce <5|6|10|12|15|20|25|30>|default   (rows; the board's default is 10)"); return; }
    lcdBounceRows = (uint8_t)rows;
  } else if (word == "default") {
    lcdClockMHz = 0;
    lcdBounceRows = 0;
  } else {
    Con.println("Usage: lcd [clock <12-24>|bounce <rows>|default]");
    return;
  }
  saveLcd();
  Con.println("Saved. It takes effect at the next start: type 'restart'.");
}

// Follows the trailer switch and the vehicle type: the trailer's tyres are set aside or brought
// back, and the repeater (only used with a trailer) is ignored or used. Called after every change
// and once at start-up.
void applyTrailerState(bool announce) {
  static bool first = true, last = true;
  bool active = trailerActive();
  rptAllowed = active;
  if (!first && active == last) return;
  bool startup = first;
  first = false;
  last = active;
  if (active) trailerSinceMs = millis();   // its sensors get the full "lost" time to be heard again

  int n = 0;
  for (auto& sn : sensors) {
    if (sn.vehicle != VEH_TRAILER) continue;
    n++;
    if (!active) {                          // nothing stays red or in the alarm bar
      logCloseSensor(sn.addr);
      sn.alarmActive = 0;
      sn.acked = 0;
      sn.muted = false;
    }
  }
  if (startup || !announce) return;
  if (active) {
    Con.printf("Trailer ON: its %d tyre%s monitored again; the repeater is used.\n", n, n == 1 ? " is" : "s are");
    if (!isnan(lim.lostSec)) Con.printf("A trailer tyre not heard within %.0f s raises \"sensor lost\".\n", lim.lostSec);
    guiNote("Trailer on: its tyres are monitored again");
  } else {
    Con.printf("Trailer OFF: its %d tyre%s kept but not shown or checked, and the repeater is not used.%s\n",
               n, n == 1 ? " is" : "s are", vehType == VT_CAR_TRAILER ? " Turn it back on with: trailer on" : "");
    guiNote("Trailer off: its tyres are not checked until it is turned on again");
  }
}

// ------------------------------------------------------------------
// Alarms
// ------------------------------------------------------------------
// Path + radio tag for serial lines, e.g. "[LOCAL BLE]", "[RPT 433]"
const char* srcTag(uint8_t src, const Sensor& sn) {
  bool is433 = isRf433Key(sn.addr);
  if (src == VIA_RPT) return is433 ? "[RPT 433]" : "[RPT BLE]";
  return is433 ? "[LOCAL 433]" : "[LOCAL BLE]";
}

// Tag for the path the sensor was last heard on ("[NONE]" if never heard)
const char* srcTagFor(const Sensor& sn) { return sn.lastSeen ? srcTag(sn.src, sn) : "[NONE]"; }

const char* alarmName(uint8_t bit) {
  switch (bit) {
    case AL_HIGH_P:   return "HIGH PRESSURE";
    case AL_LOW_P:    return "LOW PRESSURE";
    case AL_LOSS:     return "FAST PRESSURE LOSS";
    case AL_HIGH_T:   return "HIGH TEMPERATURE";
    case AL_LOW_BATT: return "LOW BATTERY";
    case AL_LOW_SIG:  return "LOW SIGNAL";
    case AL_SENSOR:   return "SENSOR ALARM FLAG";
    case AL_LOST:     return "SIGNAL LOST";
  }
  return "?";
}

String alarmList(uint8_t mask) {
  String out;
  for (uint8_t b = 1; b != 0; b <<= 1) {
    if (mask & b) { if (out.length()) out += ", "; out += alarmName(b); }
  }
  return out;
}

// Bit number 0..7 of a single AlarmBit (index into alarmAt / alarmText)
uint8_t alarmIndex(uint8_t bit) { return (uint8_t)__builtin_ctz(bit); }

// Short names used by "ack <idx> <alarm>" (same words as the limit names where there is one)
uint8_t alarmBitFromWord(const String& w) {
  if (w == "high")   return AL_HIGH_P;
  if (w == "low")    return AL_LOW_P;
  if (w == "loss")   return AL_LOSS;
  if (w == "temp")   return AL_HIGH_T;
  if (w == "batt")   return AL_LOW_BATT;
  if (w == "signal") return AL_LOW_SIG;
  if (w == "flag")   return AL_SENSOR;
  if (w == "lost")   return AL_LOST;
  return 0;
}

// Raise/clear one alarm on a state change and report it on serial. While it is on, the
// detail text is kept up to date for the display (values change while the alarm stays).
void applyAlarm(Sensor& sn, uint8_t bit, bool on, uint8_t src, const char* detail) {
  bool was = (sn.alarmActive & bit) != 0;
  uint8_t i = alarmIndex(bit);
  if (on) strlcpy(sn.alarmText[i], detail, sizeof(sn.alarmText[i]));
  if (on && !was) {
    sn.alarmActive |= bit;
    sn.acked &= (uint8_t)~bit;
    sn.alarmAt[i] = millis();
    Con.printf("%s ALARM %s %s: %s\n", srcTag(src, sn), sensorTitle(sn).c_str(), alarmName(bit), detail);
    logRaise(sn.addr.c_str(), bit, sensorTitle(sn).c_str(), alarmName(bit), detail);
  } else if (!on && was) {
    sn.alarmActive &= (uint8_t)~bit;
    sn.acked &= (uint8_t)~bit;
    Con.printf("%s CLEARED %s %s\n", srcTag(src, sn), sensorTitle(sn).c_str(), alarmName(bit));
    logClear(sn.addr.c_str(), bit);
  }
}

// Pressure loss in psi/min (positive = losing pressure): the highest rate seen against any
// history sample between LOSS_MIN_SPAN_MS and LOSS_WINDOW_MS old, so a new leak is caught
// as soon as there are LOSS_MIN_SPAN_MS of data. NAN until then.
// (Pressure also changes with temperature, so keep the limit well above normal heating/cooling drift.)
float lossRate(const Sensor& sn, uint32_t now, float psi) {
  bool found = false;
  float best = 0;
  for (uint8_t k = 0; k < sn.histCount; k++) {
    uint32_t age = now - sn.hist[k].ms;
    if (age > LOSS_WINDOW_MS || age < LOSS_MIN_SPAN_MS) continue;
    float rate = (sn.hist[k].psi - psi) / ((float)age / 60000.0f);
    if (!found || rate > best) { best = rate; found = true; }
  }
  return found ? best : NAN;
}

void addHistory(Sensor& sn, uint32_t now, float psi) {
  if (sn.histCount > 0) {
    uint8_t lastIdx = (uint8_t)((sn.histHead + HIST_N - 1) % HIST_N);
    if (now - sn.hist[lastIdx].ms < HIST_SPACING_MS) return;
  }
  sn.hist[sn.histHead].ms  = now;
  sn.hist[sn.histHead].psi = psi;
  sn.histHead = (uint8_t)((sn.histHead + 1) % HIST_N);
  if (sn.histCount < HIST_N) sn.histCount++;
}

// Evaluate every limit against a freshly decoded reading (with hysteresis)
void evalAlarms(Sensor& sn, const TPMSReading& r, uint8_t src, uint32_t seenAt, int rssi) {
  // smoothed RSSI so a single weak packet does not raise an alarm
  if (!sn.rssiInit) { sn.rssiAvg = (float)rssi; sn.rssiInit = true; }
  else              sn.rssiAvg = 0.7f * sn.rssiAvg + 0.3f * (float)rssi;

  float psi  = r.pressurePsi;
  float rate = lossRate(sn, seenAt, psi);
  addHistory(sn, seenAt, psi);

  char d[96];
  bool on;

  on = (sn.alarmActive & AL_HIGH_P) ? (psi >= lim.highPsi - HYST_PSI) : (psi > lim.highPsi);
  snprintf(d, sizeof(d), "%.1f psi (limit %.1f psi)", psi, lim.highPsi);
  applyAlarm(sn, AL_HIGH_P, on, src, d);

  on = (sn.alarmActive & AL_LOW_P) ? (psi <= lim.lowPsi + HYST_PSI) : (psi < lim.lowPsi);
  snprintf(d, sizeof(d), "%.1f psi (limit %.1f psi)", psi, lim.lowPsi);
  applyAlarm(sn, AL_LOW_P, on, src, d);

  if (!isnan(rate)) {
    on = (sn.alarmActive & AL_LOSS) ? (rate >= lim.lossPsiMin * 0.5f) : (rate > lim.lossPsiMin);
    snprintf(d, sizeof(d), "losing %.1f psi/min (limit %.1f psi/min)", rate, lim.lossPsiMin);
    applyAlarm(sn, AL_LOSS, on, src, d);
  }

  on = (sn.alarmActive & AL_HIGH_T) ? ((float)r.tempC >= lim.highTempC - HYST_TEMP_C) : ((float)r.tempC > lim.highTempC);
  snprintf(d, sizeof(d), "%d C (limit %.0f C)", r.tempC, lim.highTempC);
  applyAlarm(sn, AL_HIGH_T, on, src, d);

  bool lbEnabled = !isnan(lim.lowBattV);
  // NAN compares false, so a sensor without volts (or without %) never trips that test
  bool lowNow    = lbEnabled && (r.lowBatt || r.batteryV < lim.lowBattV ||
                                 r.batteryPct < LOW_BATT_PCT);
  bool lowKeep   = lbEnabled && (r.lowBatt || r.batteryV <= lim.lowBattV + HYST_BATT_V ||
                                 r.batteryPct <= LOW_BATT_PCT + HYST_BATT_PCT);
  on = (sn.alarmActive & AL_LOW_BATT) ? lowKeep : lowNow;
  if (r.lowBatt && isnan(r.batteryV)) snprintf(d, sizeof(d), "sensor reports low battery");
  else if (r.lowBatt) snprintf(d, sizeof(d), "sensor reports low battery (%.1f V)", r.batteryV);
  else if (!isnan(r.batteryPct))
    snprintf(d, sizeof(d), "%.0f%% (limit %.0f%%)", r.batteryPct, LOW_BATT_PCT);
  else                snprintf(d, sizeof(d), "%.1f V (limit %.1f V)", r.batteryV, lim.lowBattV);
  applyAlarm(sn, AL_LOW_BATT, on, src, d);

  on = (sn.alarmActive & AL_LOW_SIG) ? (sn.rssiAvg <= lim.lowRssiDbm + HYST_RSSI_DB) : (sn.rssiAvg < lim.lowRssiDbm);
  snprintf(d, sizeof(d), "%.0f dBm average (limit %.0f dBm)", sn.rssiAvg, lim.lowRssiDbm);
  applyAlarm(sn, AL_LOW_SIG, on, src, d);

  applyAlarm(sn, AL_SENSOR, r.alarm, src, "sensor's own alarm flag is set");
}

void printLost(const Sensor& sn, uint32_t ageSec, bool reminder) {
  Con.printf("%s ALARM %s SIGNAL LOST: not heard for %lu s%s - type 'ack' to silence\n",
                srcTagFor(sn), sensorTitle(sn).c_str(), (unsigned long)ageSec, reminder ? " [reminder]" : "");
}

// "Sensor lost" detection + 60 s reminders. Runs from loop(); only while monitoring.
void serviceAlarms() {
  // A tyre moved onto a trailer that is switched off drops its alarms (it is not checked now)
  for (auto& sn : sensors) {
    if (!sn.alarmActive || !sensorParked(sn)) continue;
    logCloseSensor(sn.addr);
    sn.alarmActive = 0; sn.acked = 0; sn.muted = false;
  }
  if (!monitoring || isnan(lim.lostSec)) return;
  uint32_t now    = millis();
  uint32_t lostMs = (uint32_t)(lim.lostSec * 1000.0f);

  for (size_t i = 0; i < sensors.size(); i++) {
    Sensor& sn = sensors[i];
    if (sensorParked(sn)) continue;                                   // trailer off: not checked
    uint32_t ref = sn.lastSeen;                                       // when it was last heard...
    if (ref == 0 || (int32_t)(monitorStartMs - ref) > 0) ref = monitorStartMs;   // ...or since monitoring started
    if (sn.vehicle == VEH_TRAILER && (int32_t)(trailerSinceMs - ref) > 0) ref = trailerSinceMs;   // ...or since the trailer was switched on
    bool lost = (now - ref) > lostMs;
    bool was  = (sn.alarmActive & AL_LOST) != 0;
    uint8_t li = alarmIndex(AL_LOST);
    if (lost) snprintf(sn.alarmText[li], sizeof(sn.alarmText[li]), "not heard for %lu s (limit %.0f s)",
                       (unsigned long)((now - ref) / 1000), lim.lostSec);

    if (lost && !was) {
      sn.alarmActive |= AL_LOST;
      sn.acked &= (uint8_t)~AL_LOST;
      sn.alarmAt[li] = now;
      sn.lastLostAlarm = now;
      printLost(sn, (now - ref) / 1000, false);
      logRaise(sn.addr.c_str(), AL_LOST, sensorTitle(sn).c_str(), alarmName(AL_LOST), sn.alarmText[li]);
    } else if (lost && was) {
      if (!sn.muted && now - sn.lastLostAlarm >= LOST_REPEAT_MS) {
        sn.lastLostAlarm = now;
        printLost(sn, (now - ref) / 1000, true);
      }
    } else if (!lost && was) {
      sn.alarmActive &= (uint8_t)~AL_LOST;
      sn.acked &= (uint8_t)~AL_LOST;
      sn.muted = false;
      Con.printf("%s CLEARED %s SIGNAL LOST: data received again\n", srcTagFor(sn), sensorTitle(sn).c_str());
      logClear(sn.addr.c_str(), AL_LOST);
    }
  }
}

// ack [idx [alarm]]: acknowledge active alarms (all, one sensor's, or one alarm of one sensor).
// An acknowledged alarm stays active (and red on the display) until its condition clears, but
// leaves the display's alarm bar; "sensor lost" reminders stop. A new alarm needs a new ack.
void ackCommand(String rest) {
  String a = nextWord(rest);
  String b = nextWord(rest);
  b.toLowerCase();
  a.toLowerCase();
  int only = -1;
  uint8_t mask = 0xFF;
  int n = 0;
  // "ack status" (tap on the flashing header) or plain "ack": the RF unit / repeater fault too
  if ((a == "status" || a.length() == 0) && statusErr[0] && !statusAcked) {
    statusAcked = true;
    n++;
    logAck("", 0);
    Con.printf("Acknowledged: %s\n", statusErr);
    if (a == "status") return;
  } else if (a == "status") {
    Con.println("No unit fault to acknowledge.");
    return;
  }
  if (a.length()) {
    if (!isDigit(a[0]) || a.toInt() >= (int)sensors.size()) { Con.println("Bad sensor index."); return; }
    only = a.toInt();
  }
  if (b.length()) {
    mask = alarmBitFromWord(b);
    if (!mask) { Con.println("Usage: ack [idx [high|low|loss|temp|batt|signal|flag|lost]] | ack status"); return; }
  }
  for (size_t i = 0; i < sensors.size(); i++) {
    if (only >= 0 && (int)i != only) continue;
    Sensor& sn = sensors[i];
    uint8_t newly = sn.alarmActive & mask & (uint8_t)~sn.acked;
    if (!newly) continue;
    sn.acked |= newly;
    if (newly & AL_LOST) sn.muted = true;
    for (uint8_t bit = 1; bit != 0; bit <<= 1) if (newly & bit) logAck(sn.addr.c_str(), bit);
    n++;
    Con.printf("Acknowledged %s: %s\n", sensorTitle(sn).c_str(), alarmList(newly).c_str());
  }
  if (!n) Con.println("No unacknowledged alarms.");
}

void printAlarms() {
  bool any = false;
  for (size_t i = 0; i < sensors.size(); i++) {
    Sensor& sn = sensors[i];
    if (!sn.alarmActive) continue;
    any = true;
    for (uint8_t b = 1; b != 0; b <<= 1) {
      if (!(sn.alarmActive & b)) continue;
      Con.printf("[%u] %s %s: %s%s\n", (unsigned)i, sensorTitle(sn).c_str(), alarmName(b),
                    sn.alarmText[alarmIndex(b)], (sn.acked & b) ? "  [ACK]" : "");
    }
  }
  if (!any) Con.println("No active alarms.");
}

void printLimit(const char* name, float v, const char* unit) {
  if (isnan(v)) Con.printf("  %-7s off\n", name);
  else          Con.printf("  %-7s %.1f %s\n", name, v, unit);
}

void printLimits() {
  Con.println("Alarm limits (set with: limit <name> <value|off>)");
  printLimit("high",   lim.highPsi,    "psi");
  printLimit("low",    lim.lowPsi,     "psi");
  printLimit("loss",   lim.lossPsiMin, "psi/min");
  printLimit("temp",   lim.highTempC,  "C");
  printLimit("batt",   lim.lowBattV,   "V");
  printLimit("signal", lim.lowRssiDbm, "dBm");
  printLimit("lost",   lim.lostSec,    "s without data");
}

bool looksNumeric(const String& v) {
  bool digit = false;
  for (size_t i = 0; i < v.length(); i++) {
    char c = v[i];
    if (isDigit(c)) digit = true;
    else if (!((c == '-' || c == '+') && i == 0) && c != '.') return false;
  }
  return digit;
}

void limitCommand(String rest) {
  String name = nextWord(rest);
  name.toLowerCase();
  if (name.length() == 0) { printLimits(); return; }
  if (name == "default") { lim = Limits(); saveLimits(); Con.println("Limits reset to defaults."); printLimits(); return; }

  float* target = nullptr;
  const char* unit = "";
  if      (name == "high")   { target = &lim.highPsi;    unit = "psi"; }
  else if (name == "low")    { target = &lim.lowPsi;     unit = "psi"; }
  else if (name == "loss")   { target = &lim.lossPsiMin; unit = "psi/min"; }
  else if (name == "temp")   { target = &lim.highTempC;  unit = "C"; }
  else if (name == "batt")   { target = &lim.lowBattV;   unit = "V"; }
  else if (name == "signal") { target = &lim.lowRssiDbm; unit = "dBm"; }
  else if (name == "lost")   { target = &lim.lostSec;    unit = "s"; }
  else { Con.println("Usage: limit [high|low|loss|temp|batt|signal|lost|default] [value|off]"); return; }

  String v = rest;
  v.trim();
  v.toLowerCase();
  if (v.length() == 0) { printLimits(); return; }

  float val;
  if (v == "off") {
    val = NAN;
  } else {
    if (!looksNumeric(v)) { Con.println("Value must be a number or 'off'."); return; }
    val = v.toFloat();
    if (name == "signal" && val > 0)   { Con.println("Signal limit is in dBm and must be negative, e.g. -90."); return; }
    if (name == "lost" && val < 10)    { Con.println("Lost timeout must be at least 10 s."); return; }
    if (name != "signal" && val < 0)   { Con.println("Value must not be negative."); return; }
  }

  *target = val;
  saveLimits();
  if (isnan(val)) Con.printf("%s alarm disabled.\n", name.c_str());
  else            Con.printf("%s limit set to %.1f %s\n", name.c_str(), val, unit);

  if (!isnan(lim.lowPsi) && !isnan(lim.highPsi) && lim.lowPsi >= lim.highPsi)
    Con.println("Warning: low pressure limit is not below the high pressure limit.");

  if (name == "lost" && isnan(val)) {        // lost-sensor alerts disabled: drop any that are raised
    for (auto& sn : sensors) {
      if (sn.alarmActive & AL_LOST) logClear(sn.addr.c_str(), AL_LOST);
      sn.alarmActive &= (uint8_t)~AL_LOST;
      sn.muted = false;
    }
  }
}

// ------------------------------------------------------------------
// Sensor list
// ------------------------------------------------------------------
void printSensors() {
  if (sensors.empty()) { Con.println("No sensors selected."); return; }
  uint32_t now = millis();
  // Grouped by vehicle (car, trailer, then unassigned); [idx] stays the index for other commands.
  // age = time since the sensor itself was last heard (via the repeater too), not since the last packet.
  static const uint8_t ORDER[] = { VEH_CAR, VEH_TRAILER, VEH_NONE };
  for (uint8_t v : ORDER) {
    bool header = false;
    for (size_t i = 0; i < sensors.size(); i++) {
      Sensor& s = sensors[i];
      if (s.vehicle != v) continue;
      if (!header) {
        Con.printf("%s%s:\n", v == VEH_NONE ? "Not assigned (use: assign <idx> car|trailer)" : vehicleName(v),
                   !sensorParked(s) ? "" : (vehType == VT_CAR_TRAILER ? " - trailer OFF, not checked (turn on with: trailer on)"
                                                                       : " - the vehicle has no trailer, not checked"));
        header = true;
      }
      Con.printf("  [%u] %-*s %-5s %-22s %-16s ", (unsigned)i, (int)MAX_NAME_LEN, s.label.c_str(),
                    posName(s.pos).c_str(), s.addr.c_str(), familyName(s.family));
      if (s.lastSeen == 0) {
        Con.print("not seen yet");
      } else {
        uint32_t age = now - s.lastSeen;
        Con.printf("%s rssi=%d age=%lus%s  ", srcTag(s.src, s), s.rssi, (unsigned long)(age / 1000), age > STALE_MS ? " (STALE)" : "");
        if (s.hasReading) Con.print(describe(s.last));
        else              Con.printf("raw=%s (not decoded)", toHex(s.raw, s.rawLen).c_str());
      }
      if (s.alarmActive) Con.printf("  ALERTS: %s", alarmList(s.alarmActive).c_str());
      if (s.alarmActive & s.acked) Con.printf("  [ACK: %s]", alarmList(s.alarmActive & s.acked).c_str());
      Con.println();
    }
  }
}

// Decode any sensors that received fresh data (done outside the BLE callback)
void processFresh(bool printAll) {
  for (size_t i = 0; i < sensors.size(); i++) {
    uint8_t  raw[MAX_RAW];
    size_t   len = 0;
    uint8_t  src = 0;
    uint32_t seenAt = 0;
    int      rssi = 0;

    portENTER_CRITICAL(&mux);
    if (sensors[i].fresh) {
      len = sensors[i].rawLen;
      src = sensors[i].src;
      seenAt = sensors[i].lastSeen;
      rssi = sensors[i].rssi;
      memcpy(raw, sensors[i].raw, len);
      sensors[i].fresh = false;
    }
    portEXIT_CRITICAL(&mux);

    if (len == 0) continue;

    // Trailer off: the reading is kept (it is fresh when the trailer comes back), but not printed
    // or checked against the limits
    bool parked = sensorParked(sensors[i]);
    bool print  = printAll && !parked;
    TPMSReading r;
    if (decodeTPMS(sensors[i].family, raw, len, r)) {
      sensors[i].last = r;
      sensors[i].hasReading = true;
      sensors[i].muted = false;      // valid data again: remove the mute straight away
      if (print) Con.printf("%s %s: %s\n", srcTag(src, sensors[i]), sensorTitle(sensors[i]).c_str(), describe(r).c_str());
      if (!parked) evalAlarms(sensors[i], r, src, seenAt, rssi);
    } else if (print && millis() - sensors[i].lastRawPrint > 5000) {
      // No decoder (or decode failed): dump raw bytes so the layout can be worked out
      sensors[i].lastRawPrint = millis();
      Con.printf("%s %s (%s): not decoded, raw=%s\n", srcTag(src, sensors[i]), sensorTitle(sensors[i]).c_str(),
                    familyName(sensors[i].family), toHex(raw, len).c_str());
    }
  }
}

// ------------------------------------------------------------------
// Serial command handling
// ------------------------------------------------------------------
void printHelp() {
  Con.println(F("Commands: scan [sec] | list | add <idx> [name] | addmac <mac|433 key> [name] |\n"
                   "          name <idx> <name> | assign <idx> car|trailer|none |\n"
                   "          pos <idx> 1L..4R|1C|spare|none | place <key> car|trailer|none [pos] |\n"
                   "          vehicle [bike|car|car+trailer [axles] [spare|nospare]] | trailer [on|off] | wizard |\n"
                   "          remove <idx|key> | sensors | monitor on|off | filter on|off |\n"
                   "          radio [ble|433|both] | radio profile <idx> |\n"
                   "          repeater [auto|on|off|scan|add <idx>|unpair|mac <mac>] | rfunit [swap] |\n"
                   "          rf <command> (run on the RF unit) | rpt <command> (run on the repeater) |\n"
                   "          limit [high|low|loss|temp|batt|signal|lost|default] [value|off] |\n"
                   "          alarms | ack [idx [alarm]] | ack status | log [clear] | save | clear | help"));
  if (WS_ENABLE_GUI) Con.println(F("          dim [on|off|<10-90>]   (touchscreen brightness at night)\n"
                                   "          lcd [clock <12-24>|bounce <rows>|default] | restart   (panel refresh, after a restart)"));
  if (WS_ENABLE_WEB) Con.println(F("          web [on|off|pass <password>] | load [reset|save]   (web page)"));
}

// Split off the first word; returns the remainder in 'rest'
String nextWord(String& rest) {
  rest.trim();
  int sp = rest.indexOf(' ');
  String w;
  if (sp < 0) { w = rest; rest = ""; }
  else        { w = rest.substring(0, sp); rest = rest.substring(sp + 1); rest.trim(); }
  return w;
}

void printRadio() {
  uint32_t dropped;
  portENTER_CRITICAL(&mux);
  dropped = rxDropped;
  portEXIT_CRITICAL(&mux);
  if (WS_ENABLE_LINK) {
    // The RF unit does the receiving; it follows the settings saved here
    Con.printf("Radio mode    : %s, 433 profile %u (set on the RF unit; repeater data is used either way)\n",
                  wsRadioModeName(radioMode), (unsigned)rf433ActiveProfile());
    printRfUnit();
  } else {
    Con.printf("Radio mode    : %s (local radios; repeater data is used either way)\n", wsRadioModeName(radioMode));
    Con.printf("BLE scanner   : %s\n", (radioMode & WS_RADIO_BLE) ? "on" : "off");
    rf433PrintStatus(Con);
  }
  if (dropped) Con.printf("Receive queue : %lu packets dropped (queue full)\n", (unsigned long)dropped);
}

void radioCommand(String rest) {
  String sub = nextWord(rest);
  sub.toLowerCase();
  if (sub.length() == 0) {
    printRadio();
    // The RF unit's own report: CC1101 state, profiles, frame counters
    if (WS_ENABLE_LINK && rfUnitConnected()) remoteCommand(TXT_RFUNIT, "radio");
    return;
  }
  if (sub == "profile") {
    int idx = rest.toInt();
    if (rest.length() == 0 || !isDigit(rest[0]) || idx >= RF433_PROFILE_COUNT || !rf433SetProfile((uint8_t)idx)) {
      Con.printf("Bad profile - use 0..%u\n", (unsigned)(RF433_PROFILE_COUNT - 1));
      return;
    }
    saveRadio();
    Con.printf("433 MHz profile %d: %s\n", idx, RF433_PROFILES[idx].name);
    return;
  }
  uint8_t m = wsParseRadioMode(sub);
  if (!m) { Con.println("Usage: radio [ble|433|both] | radio profile <idx>"); return; }
  radioMode = m;
  rf433SetEnabled(m & WS_RADIO_433);
  saveRadio();
  Con.printf("Radio mode %s (saved%s)\n", wsRadioModeName(m), WS_ENABLE_LINK ? "; the RF unit follows it" : "");
#if !WS_ENABLE_433
  if (!WS_ENABLE_LINK && (m & WS_RADIO_433)) Con.println("Note: built without 433 MHz support (WS_ENABLE_433 0).");
#endif
}

void handleCommand(String line) {
  line.trim();
  if (line.length() == 0) return;
  String rest = line;
  String cmd = nextWord(rest);
  cmd.toLowerCase();

  if (cmd == "scan") {
    int sec = rest.length() ? rest.toInt() : DEFAULT_SCAN_SEC;
    if (sec < 1 || sec > 60) sec = DEFAULT_SCAN_SEC;
    bool was = monitoring;
    monitoring = false;
    doScanCommand(sec);
    monitoring = was;
  }
  else if (cmd == "list")    printFound();
  else if (cmd == "sensors") printSensors();
  else if (cmd == "add") {
    String idxStr = nextWord(rest);
    int idx = idxStr.toInt();
    if (idxStr.length() == 0 || idx < 0 || idx >= (int)found.size()) {
      Con.println("Bad index - run 'scan' then 'list'.");
    } else {
      addSensor(found[idx].addr, rest, found[idx].family);
    }
  }
  else if (cmd == "addmac") {
    String key = nextWord(rest);
    key.trim();
    key.toLowerCase();
    if (!isRf433Key(key)) key = normMac(key);
    if (!validKey(key)) Con.println("Bad key. Use a BLE MAC (aa:bb:cc:dd:ee:ff) or a 433 key from 'scan' (433:<profile>:<id hex>)");
    else addSensor(key, rest, familyFromKey(key));
  }
  else if (cmd == "radio")  radioCommand(rest);
  else if (cmd == "name")   nameCommand(rest);
  else if (cmd == "assign") assignCommand(rest);
  else if (cmd == "pos")    posCommand(rest);
  else if (cmd == "place")  placeCommand(rest);
  else if (cmd == "vehicle") vehicleCommand(rest);
  else if (cmd == "trailer") trailerCommand(rest);
  else if (cmd == "dim")    dimCommand(rest);
  else if (cmd == "lcd")    lcdCommand(rest);
  else if (cmd == "restart") {
    Con.println("Restarting...");
    Con.flush();
    delay(200);
    ESP.restart();
  }
  else if (cmd == "wizard") {
    wizardReq++;
    if (WS_ENABLE_GUI || webRunning()) Con.println("Setup wizard opened on the screen / web page.");
    else Con.println("No screen or web page on this build.");
  }
  else if (cmd == "log") {
    rest.toLowerCase();
    if (rest == "clear") { memset(&alarmLog.e, 0, sizeof(alarmLog.e)); alarmLog.count = 0; alarmLog.head = 0; alarmLog.seq++; Con.println("Alarm log cleared."); }
    else printLog();
  }
  else if (cmd == "remove") {
    // By index, or by key (the screen uses keys: indexes move when a sensor is removed)
    if (rest.indexOf(':') >= 0) {
      int idx = findSensor(keyArg(rest));
      if (idx < 0) Con.println("No monitored sensor with that key.");
      else removeSensor(idx);
    } else if (rest.length() && isDigit(rest[0])) {
      removeSensor(rest.toInt());
    } else {
      Con.println("Usage: remove <idx>|<key>");
    }
  }
  else if (cmd == "monitor") {
    rest.toLowerCase();
    if (rest == "on") {
      if (sensors.empty()) Con.println("Select at least one sensor first.");
      else {
        monitoring = true;
        monitorStartMs = millis();                       // start of the "lost sensor" grace period
        for (auto& sn : sensors) {
          if (sn.alarmActive & AL_LOST) logClear(sn.addr.c_str(), AL_LOST);
          sn.alarmActive &= (uint8_t)~AL_LOST; sn.acked &= (uint8_t)~AL_LOST; sn.muted = false;
        }
        Con.println("Monitoring ON");
      }
    } else if (rest == "off") {
      monitoring = false; Con.println("Monitoring OFF");
    } else Con.println("Usage: monitor on|off");
  }
  else if (cmd == "filter") {
    rest.toLowerCase();
    const char* also = WS_ENABLE_LINK ? "; the RF unit follows it" : "";
    if (rest == "on")       { prefixFilter = true;  saveFilter(); Con.printf("TPMS filter ON (scan lists only recognised sensors%s)\n", also); }
    else if (rest == "off") {
      prefixFilter = false; saveFilter();
      Con.printf("TPMS filter OFF (scan lists all BLE devices%s)\n", also);
      // Through the RF unit every phone and gadget in range crosses the link: only for finding a sensor
      if (WS_ENABLE_LINK) Con.println("Turn it back on (filter on) once the sensor is added: it keeps the link busy.");
    }
    else Con.printf("TPMS filter is %s. Usage: filter on|off\n", prefixFilter ? "ON" : "OFF");
  }
  else if (cmd == "limit")  limitCommand(rest);
  else if (cmd == "alarms") printAlarms();
  else if (cmd == "ack")    ackCommand(rest);
  else if (cmd == "repeater") repeaterCommand(rest);
  else if (cmd == "rfunit" && rest.equalsIgnoreCase("swap")) {
    // Wiring test: exchanges the link's RX and TX pins until the next restart
    if (!WS_ENABLE_LINK) { Con.println("No RF unit in this build."); return; }
    bool sw;
    portENTER_CRITICAL(&mux);
    sw = rfu.swapped = !rfu.swapped;
    rfu.rxBytes = 0; rfu.echoes = 0;
    portEXIT_CRITICAL(&mux);
    WS_LINK_SERIAL.setPins(sw ? WS_LINK_TX : WS_LINK_RX, sw ? WS_LINK_RX : WS_LINK_TX);
    wsLinkClaimRxPin(sw ? WS_LINK_TX : WS_LINK_RX);
    Con.printf("RS485 pins now RX %d  TX %d (%s, not saved). Wait a few seconds, then run 'rfunit'.\n",
                  sw ? WS_LINK_TX : WS_LINK_RX, sw ? WS_LINK_RX : WS_LINK_TX, sw ? "swapped" : "back to default");
  }
  else if (cmd == "rfunit") {
    if (WS_ENABLE_LINK) {
      printRfUnit();
      if (rfUnitConnected()) remoteCommand(TXT_RFUNIT, "status");
    }
    else Con.println("This build receives with its own radios (WS_ENABLE_LINK 0): no RF unit.");
  }
  else if (cmd == "rf")  remoteCommand(TXT_RFUNIT, rest);
  else if (cmd == "rpt") remoteCommand(TXT_RPT, rest);
  else if (cmd == "save") { saveSensors(); Con.println("Saved."); }
  else if (cmd == "clear") {
    for (auto& sn : sensors) logCloseSensor(sn.addr);
    portENTER_CRITICAL(&mux);
    sensors.clear();
    portEXIT_CRITICAL(&mux);
    saveSensors();
    Con.println("Cleared.");
    guiNote("All sensors removed");
  }
  else if (cmd == "help") printHelp();
  else if (webHandleCommand(cmd, rest, Con)) {}   // web / load
  else Con.println("Unknown command. Type 'help'.");
}

// A command typed in the web page's console: run it like a serial command and hand back what it
// printed (called from loop() by webService)
String webRunCommand(const String& line) {
  String out;
  Con.captureTask = xTaskGetCurrentTaskHandle();
  Con.capture = &out;
  Con.printf("> %s   (web console)\n", line.c_str());
  handleCommand(line);
  Con.capture = nullptr;
  return out;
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
// Touchscreen: publish a snapshot for the UI and run its touch commands (all from loop())
// ------------------------------------------------------------------
static_assert(MAX_SENSORS <= WS_GUI_MAX_TYRES, "GUI snapshot too small for MAX_SENSORS");
static_assert(AL_HIGH_P == 0x01 && AL_LOW_P == 0x02 && AL_LOSS == 0x04 && AL_HIGH_T == 0x08 &&
              AL_LOW_BATT == 0x10 && AL_LOW_SIG == 0x20 && AL_SENSOR == 0x40 && AL_LOST == 0x80,
              "GUI_ALARM_NAME / GUI_ALARM_WORD in wheelstat_gui.h follow these bit numbers");

static const uint32_t GUI_PUBLISH_MS = 500;
static const uint32_t STATUS_GRACE_MS = 8000;   // after start-up, before a missing RF unit counts as a fault
GuiSnapshot& guiBuild = wsBigBuffer<GuiSnapshot>();   // too big for loop()'s stack; PSRAM when there is some
uint32_t    guiLastPublish = 0;

// The unit fault for the header: RF unit not answering (nothing is read without it), or the
// repeater lost while it is expected (mode ON, or it was heard since start-up). A new fault is
// logged and flashes on the screen until acknowledged; "" = none.
void serviceStatus() {
  static bool rptWasHeard = false;
  RepeaterState rs = repeaterState();
  if (rs == RS_ACTIVE) rptWasHeard = true;
  if (rs == RS_DISABLED || rs == RS_UNPAIRED) rptWasHeard = false;

  const char* err = "";
  const char* who = "";
  const char* what = "";
  if (WS_ENABLE_LINK && !rfUnitConnected() && millis() > STATUS_GRACE_MS) {
    err = "RF unit not connected"; who = "RF unit"; what = "NOT CONNECTED";
  } else if (rs == RS_SEARCHING && (rptMode == RPT_ON || rptWasHeard)) {
    err = "Repeater not heard"; who = "Repeater"; what = "NOT HEARD";
  }
  if (strcmp(err, statusErr) == 0) return;
  if (statusErr[0]) logClear("", 0);
  strlcpy(statusErr, err, sizeof(statusErr));
  statusAcked = false;
  if (err[0]) logRaise("", 0, who, what, err);
}

void guiPublish() {
  GuiSnapshot& g = guiBuild;
  g.seq++;
  g.monitoring = monitoring;
  g.staleMs = STALE_MS;
  g.statusWarn = false;
  switch (repeaterState()) {
    case RS_ACTIVE:    strlcpy(g.status, "Repeater OK", sizeof(g.status)); break;
    case RS_SEARCHING: strlcpy(g.status, "Repeater not heard", sizeof(g.status)); g.statusWarn = true; break;
    default:           g.status[0] = 0; break;   // off or not paired: nothing to report
  }
  if (!monitoring) { strlcpy(g.status, "Monitoring OFF", sizeof(g.status)); g.statusWarn = true; }
  // Without the RF unit no tyre is read at all: that outranks everything else
  if (WS_ENABLE_LINK && !rfUnitConnected()) { strlcpy(g.status, "RF unit not connected", sizeof(g.status)); g.statusWarn = true; }
  g.statusError = statusErr[0] != 0;
  g.statusFlash = g.statusError && !statusAcked;
  if (g.statusError) {
    strlcpy(g.status, statusErr, sizeof(g.status));
    if (g.statusFlash) strlcat(g.status, " - tap", sizeof(g.status));
  }

  // Settings
  g.radioMode    = (uint8_t)(((radioMode & WS_RADIO_BLE) ? 1 : 0) | ((radioMode & WS_RADIO_433) ? 2 : 0));
  g.filterOn     = prefixFilter;
  g.vehType      = vehType;
  g.trailerAxles = trailerAxles;
  g.spares       = spareTyres;
  g.trailerOn    = trailerOn;
  g.dimOn        = screenDim;
  g.dimPct       = dimPct;
  g.wizardReq    = wizardReq;
  g.uptimeS      = millis() / 1000;
  const Limits def = Limits();
  const float cur[7] = { lim.highPsi, lim.lowPsi, lim.lossPsiMin, lim.highTempC, lim.lowBattV, lim.lowRssiDbm, lim.lostSec };
  const float dv[7]  = { def.highPsi, def.lowPsi, def.lossPsiMin, def.highTempC, def.lowBattV, def.lowRssiDbm, def.lostSec };
  for (int i = 0; i < 7; i++) { g.lim[i] = cur[i]; g.limDef[i] = dv[i]; }

  // Web page (Menu > Display shows it so a passenger can join)
  g.webAvail   = WS_ENABLE_WEB;
  g.webOn      = webRunning();
  g.webClients = webClientCount();
  strlcpy(g.webPass, webPassword(), sizeof(g.webPass));

  // RF unit
  RfUnitInfo r;
  RepeaterInfo rp;
  Discovered disc[MAX_DISCOVERED];
  RepeaterMode rm;
  portENTER_CRITICAL(&mux);
  r = rfu;
  rp = rpt;
  rm = rptMode;
  memcpy(disc, seenRpt, sizeof(disc));
  portEXIT_CRITICAL(&mux);
  uint32_t now = millis();
  g.link        = WS_ENABLE_LINK;
  g.rfConn      = WS_ENABLE_LINK && rfUnitConnected();
  g.rfUpS       = r.uptimeS;
  g.rfRadio     = r.lastHbMs ? (uint8_t)(((r.radioMode & WS_RADIO_BLE) ? 1 : 0) | ((r.radioMode & WS_RADIO_433) ? 2 : 0)) : 0;
  g.rfBleOk     = r.flags & WS_FLAG_BLE_OK;
  g.rf433Ok     = r.flags & WS_FLAG_RF433_OK;
  g.rfFilterOff = r.flags & WS_FLAG_FILTER_OFF;
  g.rfSensors   = r.sensorsSeen;
  g.rfAgeS      = r.lastTpmsAgeS;

  // Repeater
  g.rptMode      = (uint8_t)rm;
  g.rptState     = (uint8_t)repeaterState();
  g.rptPaired    = rp.paired;
  strlcpy(g.rptName, rp.name, sizeof(g.rptName));
  strlcpy(g.rptMac, rp.paired ? macToStr(rp.mac).c_str() : "", sizeof(g.rptMac));
  g.rptAgeS      = rp.lastHeard ? (now - rp.lastHeard) / 1000 : 0xFFFFFFFF;
  g.rptUpS       = rp.uptimeS;
  g.rptRadio     = (rp.lastHeard && rp.uptimeS) ? (uint8_t)(((rp.radioMode & WS_RADIO_BLE) ? 1 : 0) | ((rp.radioMode & WS_RADIO_433) ? 2 : 0)) : 0;
  g.rptBleOk     = rp.flags & WS_FLAG_BLE_OK;
  g.rpt433Ok     = rp.flags & WS_FLAG_RF433_OK;
  g.rptFilterOff = rp.flags & WS_FLAG_FILTER_OFF;
  g.rptSensors   = rp.sensorsSeen;
  g.rptRssi      = rp.rssi;
  g.rptMv        = rp.supplyMv;
  g.rptScanSeq   = rptScanSeq;
  g.rptCount = 0;
  for (size_t i = 0; i < MAX_DISCOVERED && g.rptCount < WS_GUI_MAX_RPT; i++) {
    if (!disc[i].used) continue;
    GuiRpt& o = g.rptList[g.rptCount++];
    o.slot = (uint8_t)i;
    strlcpy(o.mac, macToStr(disc[i].mac).c_str(), sizeof(o.mac));
    strlcpy(o.name, disc[i].name, sizeof(o.name));
    o.rssi = disc[i].rssi;
    uint32_t age = (now - disc[i].lastHeard) / 1000;
    o.ageS = age > 0xFFFF ? 0xFFFF : (uint16_t)age;
    o.paired = rp.paired && macEq(disc[i].mac, rp.mac);
  }

  // Last scan: one row per key (heard directly and through the repeater = one row), TPMS
  // sensors first, then by signal. 'found' only changes during a scan, which runs in loop().
  g.foundSeq = foundSeq;
  g.foundCount = 0;
  g.foundTotal = 0;
  for (size_t i = 0; i < found.size(); i++) {
    const FoundDevice& f = found[i];
    int k = -1;
    for (uint8_t j = 0; j < g.foundCount; j++) if (f.addr == g.found[j].key) k = j;
    const char* via = f.via == VIA_RPT ? "RPT" : "LOCAL";
    if (k >= 0) {
      GuiFound& o = g.found[k];
      if (strcmp(o.via, via) != 0) strlcpy(o.via, "LOCAL+RPT", sizeof(o.via));
      if (f.rssi > o.rssi) o.rssi = (int8_t)f.rssi;
      if (!o.name[0] && f.name.length()) strlcpy(o.name, f.name.c_str(), sizeof(o.name));
      if (f.family != FAM_NONE && !o.tpms) { o.tpms = true; strlcpy(o.family, familyName(f.family), sizeof(o.family)); }
      continue;
    }
    g.foundTotal++;
    if (g.foundCount >= WS_GUI_MAX_FOUND) continue;
    GuiFound& o = g.found[g.foundCount++];
    strlcpy(o.key, f.addr.c_str(), sizeof(o.key));
    strlcpy(o.name, f.name.c_str(), sizeof(o.name));
    strlcpy(o.family, familyName(f.family), sizeof(o.family));
    strlcpy(o.via, via, sizeof(o.via));
    strlcpy(o.radio, f.radio == WS_RADIO_433 ? "433" : "BLE", sizeof(o.radio));
    o.rssi = (int8_t)f.rssi;
    o.tpms = f.family != FAM_NONE;
    o.sensor = (int8_t)findSensor(f.addr);
  }
  for (uint8_t a = 1; a < g.foundCount; a++) {           // insertion sort: few rows
    GuiFound x = g.found[a];
    int b = a - 1;
    while (b >= 0 && ((x.tpms && !g.found[b].tpms) || (x.tpms == g.found[b].tpms && x.rssi > g.found[b].rssi))) {
      g.found[b + 1] = g.found[b];
      b--;
    }
    g.found[b + 1] = x;
  }

  g.noteSeq = noteSeq;
  strlcpy(g.note, noteText, sizeof(g.note));

  g.count = 0;
  for (size_t i = 0; i < sensors.size() && g.count < WS_GUI_MAX_TYRES; i++) {
    const Sensor& sn = sensors[i];
    GuiTyre& t = g.t[g.count++];
    uint32_t lastSeen;
    int rssi;
    uint8_t src;
    portENTER_CRITICAL(&mux);          // written by the BLE callback
    lastSeen = sn.lastSeen;
    rssi = sn.rssi;
    src = sn.src;
    portEXIT_CRITICAL(&mux);

    t.idx = (uint8_t)i;
    t.vehicle = sn.vehicle;
    t.pos = sn.pos;
    t.parked = sensorParked(sn);
    t.alarms = sn.alarmActive;
    t.acked = sn.acked;
    t.seen = lastSeen != 0;
    t.decoded = sn.hasReading;
    strlcpy(t.key, sn.addr.c_str(), sizeof(t.key));
    strlcpy(t.label, sn.label.c_str(), sizeof(t.label));
    strlcpy(t.title, sensorTitle(sn).c_str(), sizeof(t.title));
    const char* tag = t.seen ? srcTag(src, sn) : "[NONE]";   // "[LOCAL BLE]" -> "LOCAL BLE"
    strlcpy(t.via, tag + 1, sizeof(t.via));
    char* br = strchr(t.via, ']');
    if (br) *br = 0;
    strlcpy(t.family, familyName(sn.family), sizeof(t.family));
    t.lastSeenMs = lastSeen;
    t.psi = sn.last.pressurePsi;
    t.tempC = (int16_t)sn.last.tempC;
    t.battV = sn.last.batteryV;
    t.battPct = sn.last.batteryPct;
    t.rssi = (int16_t)rssi;
    for (uint8_t b = 0; b < 8; b++) {
      t.alarmAt[b] = sn.alarmAt[b];
      strlcpy(t.alarmText[b], sn.alarmText[b], sizeof(t.alarmText[b]));
    }
  }
  guiSubmit(g);
  if (alarmLog.seq != logSubmitted && guiSubmitLog(alarmLog)) logSubmitted = alarmLog.seq;
  webSubmit(g);                      // the web page gets the same data
  webSubmitLog(alarmLog);            // copied only when it changed
}

void guiService() {
  serviceStatus();                   // the unit fault is logged with or without a screen
  if (!WS_ENABLE_GUI && !webRunning()) return;   // no screen and no web page on this build
  char cmd[WS_GUI_CMD_LEN];
  if (guiTakeCommand(cmd, sizeof(cmd))) {
    Con.printf("> %s   (touchscreen)\n", cmd);
    handleCommand(String(cmd));
    guiLastPublish = 0;              // show the result straight away
  } else if (webTakeCommand(cmd, sizeof(cmd))) {
    Con.printf("> %s   (web page)\n", cmd);
    handleCommand(String(cmd));
    guiLastPublish = 0;
  }
  if (millis() - guiLastPublish >= GUI_PUBLISH_MS) {
    guiLastPublish = millis();
    guiPublish();
  }
}

// ------------------------------------------------------------------
// Arduino entry points
// ------------------------------------------------------------------
void setup() {
  Serial.begin(SERIAL_BAUD);
  delay(300);
  Con.println("\nWheelStat display unit");

  loadSensors();
  Con.printf("Loaded %u saved sensor(s).\n", (unsigned)sensors.size());
  loadRepeater();
  loadLimits();
  loadRadio();
  loadVehicle();
  loadDim();
  loadLcd();
  applyTrailerState(false);  // trailer off or no trailer: its tyres set aside, repeater not used
  memset(&alarmLog, 0, sizeof(alarmLog));
  cmdCounter = (uint8_t)random(256);   // hardware RNG: a restart does not repeat the last command id
  bool haveScreen = guiBegin(lcdClockMHz, lcdBounceRows);   // touchscreen (false on boards without one)
  startEspNow();   // before BLE init; both radios share the 2.4 GHz front end

  if (WS_ENABLE_LINK) {
    startLink();   // the RF unit receives; this board's BLE and CC1101 stay unused
  } else {
    // BLE is set up even when switched off, so "radio ble|both" works without a reboot
    BLEDevice::init("");
    pScan = BLEDevice::getScan();
    pScan->setAdvertisedDeviceCallbacks(new AdvCallbacks(), true);  // true = want duplicates (repeat adverts)
    pScan->setActiveScan(false);   // passive is enough for adverts and uses less power
    pScan->setInterval(BLE_SCAN_INTERVAL_MS);
    pScan->setWindow(BLE_SCAN_WINDOW_MS);
    rf433Begin(onLocalRf433, radioMode & WS_RADIO_433, rf433ActiveProfile());
  }
  Con.printf("Radio mode %s%s\n", wsRadioModeName(radioMode), WS_ENABLE_LINK ? " (on the RF unit)" : "");

  // With a screen this is a stand-alone display: start monitoring at power-up
  webBegin(!haveScreen);   // Wi-Fi access point + web page if switched on (default: on only without a touchscreen)

  // With a screen (or the web page) this is a stand-alone display: start monitoring at power-up
  if ((haveScreen || webRunning()) && !sensors.empty()) {
    monitoring = true;
    monitorStartMs = millis();
    Con.println(haveScreen ? "Monitoring ON (started at power-up because a screen is fitted)"
                           : "Monitoring ON (started at power-up because the web page is on)");
  }

  printHelp();
}

void loop() {
  pollSerial();

  // Local scanning is independent of the repeater: in-car sensors are always read here (or by
  // the RF unit). 433 MHz frames and RF unit packets arrive in their own tasks and wait in the
  // receive queue.
  if (monitoring && pScan && (radioMode & WS_RADIO_BLE)) runScan(MONITOR_SCAN_SEC);   // blocking; serial is checked between windows
  else                                                   delay(10);

  serviceRx();                // local 433 frames, RF unit and repeater packets -> sensors
  processFresh(monitoring);   // decode new data from any source (prints only while monitoring)
  serviceRepeater();
  serviceRfUnit();
  serviceRemoteText();   // messages the RF unit / repeater printed by themselves
  serviceAlarms();   // sensor-lost detection and 60 s reminders
  guiService();      // touchscreen / web snapshot + their commands
  webService(webRunCommand);   // web console commands, load monitor
}

/*
  Notes
  -----
  * Sketch folder must be named "wheelstat_scanner" to match the .ino file name.
  * Board: "ESP32 Dev Module". Tested against the ESP32 BLE Arduino API that
    ships with the arduino-esp32 core; the callback signature is the same on
    core 2.x and 3.x, but NimBLE-Arduino users will need small changes.
  * If your TPMS puts data in service data instead of manufacturer data, use
    dev.haveServiceData() / dev.getServiceData() in onResult().
  * If your sensors need a connection (GATT notify), keep this scan/select
    structure but replace the monitor step with BLEClient connect + notify
    callbacks per selected address.
*/
