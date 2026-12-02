/*
  TPMS sensor EMULATOR - flash to a spare ESP32 to test the display unit and repeater.

  Pretends to be one SYTPMS/"BR" style BLE TPMS sensor (the format decoded by
  decodeSytpmsBr() in wheelstat_decoders.h):
    - BLE MAC starts with ac:15:85 (so wheelstat_filter.h recognises it)
    - non-connectable advertisement, device name "BR"
    - 7-byte manufacturer data: flags, battery, temperature, pressure

  Pressure and temperature sweep smoothly over a 3 minute cycle (sine wave):
    pressure     26..40 psi   (alarm flag below 28 and above 38 psi)
    temperature  25..45 C     (leads pressure by ~12 s)
    first 2/3 of the cycle = "rotating" (driving), last 1/3 = "still" (parked)
    rising / decreasing flags follow the rate of change

  One ESP32 = one sensor. To test several tyres flash several boards with different
  SENSOR_ID values; each gets its own MAC and a different phase in the cycle.

  Serial commands (115200 baud):
    status | auto | p <psi> | t <C> | lowbatt on|off | alarm on|off
*/

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEAdvertising.h>
#include <esp_system.h>
#if __has_include(<esp_mac.h>)
  #include <esp_mac.h>   // arduino-esp32 3.x (ESP-IDF 5.x): esp_base_mac_addr_set() lives here
#endif

// ------------------------------------------------------------------
// Config
// ------------------------------------------------------------------
static const uint8_t  SENSOR_ID        = 1;      // 1..N: MAC ac:15:85:00:00:(0x10+ID), cycle phase offset ID*25 s
static const uint32_t CYCLE_S          = 180;    // length of one pressure/temperature cycle
static const uint32_t UPDATE_MS        = 1000;   // how often the advertised data is refreshed
static const uint16_t ADV_INTERVAL_MS  = 300;    // advertising interval
static const float    P_MID_PSI        = 33.0f;  // pressure sweeps P_MID +/- P_AMP
static const float    P_AMP_PSI        = 7.0f;
static const float    T_MID_C          = 35.0f;  // temperature sweeps T_MID +/- T_AMP
static const float    T_AMP_C          = 10.0f;
static const float    T_LEAD_S         = 12.0f;  // temperature peaks this many seconds before pressure
static const float    ALARM_LOW_PSI    = 28.0f;
static const float    ALARM_HIGH_PSI   = 38.0f;

// ------------------------------------------------------------------
// State
// ------------------------------------------------------------------
BLEAdvertising* pAdv = nullptr;

bool  manualP = false, manualT = false;
float manualPsi = 33.0f, manualTemp = 35.0f;
bool  forceLowBatt = false;
bool  forceAlarm   = false;

float   curPsi = 0, curTemp = 0, curRate = 0;
uint8_t curFlags = 0;
uint8_t counter = 0;
String  lineBuf;

// ------------------------------------------------------------------
// Simulation
// ------------------------------------------------------------------
void simulate() {
  float t  = fmodf(millis() / 1000.0f + (SENSOR_ID - 1) * 25.0f, (float)CYCLE_S);
  float ph = 2.0f * PI * t / CYCLE_S;

  float psi  = P_MID_PSI + P_AMP_PSI * sinf(ph);
  float rate = P_AMP_PSI * cosf(ph) * 2.0f * PI / CYCLE_S;          // psi per second
  float temp = T_MID_C + T_AMP_C * sinf(ph + 2.0f * PI * T_LEAD_S / CYCLE_S);

  if (manualP) { psi = manualPsi; rate = 0; }
  if (manualT) temp = manualTemp;

  bool rotating = (t < CYCLE_S * 2.0f / 3.0f);
  bool alarm    = forceAlarm || psi < ALARM_LOW_PSI || psi > ALARM_HIGH_PSI;

  uint8_t flags = 0;
  if (forceLowBatt) {
    flags = 0xFF;                       // the decoder treats a whole 0xFF byte as "low battery"
  } else {
    if (alarm)           flags |= 0x80;
    flags |= rotating ? 0x40 : 0x20;    // rotating / still
    if (rate > 0.05f)        flags |= 0x04;   // rising
    else if (rate < -0.15f)  flags |= 0x08;   // decreasing fast
    else if (rate < -0.05f)  flags |= 0x02;   // decreasing slowly
  }

  curPsi = psi; curTemp = temp; curRate = rate; curFlags = flags;
}

// Build the 7 bytes the decoder expects (layout documented in wheelstat_decoders.h)
void buildPayload(uint8_t* d) {
  d[0] = curFlags;
  d[1] = forceLowBatt ? 25 : 30;                                 // battery in 0.1 V
  int tc = (int)lroundf(curTemp);
  d[2] = (uint8_t)constrain(tc, 0, 255);                         // temperature, C
  int raw = (int)lroundf(curPsi * 10.0f) + 145;                  // pressure: (raw - 145) / 10 psi
  raw = constrain(raw, 0, 4095);
  d[3] = (raw >> 8) & 0x0F;                                      // high nibble of d[3] is undecoded
  d[4] = raw & 0xFF;
  d[5] = counter++;                                              // undecoded bytes - rolling counter
  d[6] = SENSOR_ID;
}

// ------------------------------------------------------------------
// Advertising
// ------------------------------------------------------------------
void setAdvert(const uint8_t* d, size_t n) {
  BLEAdvertisementData ad;
  ad.setFlags(0x06);                    // LE general discoverable, no BR/EDR
  ad.setName("BR");
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  String md;
  for (size_t i = 0; i < n; i++) md += (char)d[i];
  ad.setManufacturerData(md);
#else
  ad.setManufacturerData(std::string((const char*)d, n));
#endif
  pAdv->stop();
  pAdv->setAdvertisementData(ad);
  pAdv->start();
}

void printStatus() {
  Serial.printf("[%lus] %.1f psi (%.2f bar)  %.0f C  flags=0x%02X%s%s%s%s%s%s%s  rate=%+.3f psi/s%s%s%s\n",
                (unsigned long)(millis() / 1000), curPsi, curPsi * 0.0689476f, curTemp, curFlags,
                curFlags == 0xFF ? " LBATT" : "",
                (curFlags != 0xFF && (curFlags & 0x80)) ? " ALARM" : "",
                (curFlags != 0xFF && (curFlags & 0x40)) ? " ROTAT" : "",
                (curFlags != 0xFF && (curFlags & 0x20)) ? " STILL" : "",
                (curFlags != 0xFF && (curFlags & 0x08)) ? " DECR2" : "",
                (curFlags != 0xFF && (curFlags & 0x04)) ? " RISIN" : "",
                (curFlags != 0xFF && (curFlags & 0x02)) ? " DECR1" : "",
                curRate,
                manualP ? "  [P manual]" : "", manualT ? "  [T manual]" : "",
                forceAlarm ? "  [alarm forced]" : "");
}

// ------------------------------------------------------------------
// Serial commands
// ------------------------------------------------------------------
void handleCommand(String line) {
  line.trim();
  line.toLowerCase();
  if (line.length() == 0) return;
  int sp = line.indexOf(' ');
  String cmd = (sp < 0) ? line : line.substring(0, sp);
  String arg = (sp < 0) ? ""   : line.substring(sp + 1);
  arg.trim();

  if (cmd == "status")      printStatus();
  else if (cmd == "auto")   { manualP = manualT = false; forceAlarm = false; Serial.println("Automatic sweep resumed."); }
  else if (cmd == "p")      { manualP = true; manualPsi = arg.toFloat(); Serial.printf("Pressure held at %.1f psi\n", manualPsi); }
  else if (cmd == "t")      { manualT = true; manualTemp = arg.toFloat(); Serial.printf("Temperature held at %.1f C\n", manualTemp); }
  else if (cmd == "lowbatt") { forceLowBatt = (arg == "on"); Serial.printf("Low battery %s\n", forceLowBatt ? "ON" : "OFF"); }
  else if (cmd == "alarm")   { forceAlarm = (arg == "on");   Serial.printf("Alarm flag %s\n", forceAlarm ? "forced ON" : "automatic"); }
  else Serial.println("Commands: status | auto | p <psi> | t <C> | lowbatt on|off | alarm on|off");
}

void pollSerial() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') { if (lineBuf.length()) { handleCommand(lineBuf); lineBuf = ""; } }
    else if (lineBuf.length() < 60) lineBuf += c;
  }
}

// ------------------------------------------------------------------
// Arduino entry points
// ------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\nTPMS sensor emulator");

  // The BLE MAC is derived from the base MAC (BT = base + 2 on the last octet), so set the
  // base BEFORE BLEDevice::init() to make the sensor appear as ac:15:85:00:00:(0x10+ID).
  uint8_t base[6] = {0xAC, 0x15, 0x85, 0x00, 0x00, (uint8_t)(0x10 + SENSOR_ID - 2)};
  esp_base_mac_addr_set(base);

  BLEDevice::init("BR");
  Serial.printf("Advertising as sensor %u, BLE address %s\n", SENSOR_ID,
                String(BLEDevice::getAddress().toString().c_str()).c_str());
  Serial.println("(If the address does not start ac:15:85, check it against the display unit's scan list)");

  pAdv = BLEDevice::getAdvertising();
  pAdv->setAdvertisementType(ADV_TYPE_NONCONN_IND);   // broadcast only, like a real TPMS sensor
  pAdv->setScanResponse(false);
  pAdv->setMinInterval((uint16_t)(ADV_INTERVAL_MS * 1.6f));   // units of 0.625 ms
  pAdv->setMaxInterval((uint16_t)(ADV_INTERVAL_MS * 1.6f));

  simulate();
  uint8_t d[7];
  buildPayload(d);
  setAdvert(d, sizeof(d));
  Serial.println("Type 'status' or a command: auto | p <psi> | t <C> | lowbatt on|off | alarm on|off");
}

void loop() {
  static uint32_t lastUpdate = 0, lastPrint = 0;
  pollSerial();

  uint32_t now = millis();
  if (now - lastUpdate >= UPDATE_MS) {
    lastUpdate = now;
    simulate();
    uint8_t d[7];
    buildPayload(d);
    setAdvert(d, sizeof(d));
  }
  if (now - lastPrint >= 5000) {
    lastPrint = now;
    printStatus();
  }
  delay(5);
}
