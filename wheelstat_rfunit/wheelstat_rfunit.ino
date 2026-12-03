/*
  WheelStat RF unit - the display unit's own receiver module, connected to it by RS485.

  Listens for TPMS sensors on BLE and/or 433 MHz (CC1101) and passes what it hears RAW over
  the wired link to the display unit (Waveshare ESP32-S3-Touch-LCD-5B), which does all
  decoding, alarms and the screen. It is the display's "local" receiver: in-car sensors are
  read here, never through the caravan repeater.

  Why a separate board: the Waveshare board has no free GPIOs for a CC1101, and keeping BLE
  off the display's ESP32-S3 leaves its radio to Wi-Fi and ESP-NOW (repeater). It is meant
  to sit on the same board as the display, as a dedicated radio module.

  Everything is controlled from the display unit; this unit's USB port is only for flashing
  and bench tests:
    - every poll carries the display's saved radio mode, 433 profile and TPMS filter, so
      "radio ..." and "filter on|off" on the display set them here;
    - "rf <command>" on the display runs any command below here and prints its output there;
    - messages this unit prints by itself (e.g. "verbose on" lines) also go to the display.

  Hardware: any ESP32 with BLE (developed on a plain ESP32; target a small board with an
  external antenna, e.g. Seeed XIAO ESP32-C3), a CC1101 module (optional) and a 3.3 V RS485
  transceiver (MAX3485 / SP3485). Default pins (change in wheelstat_link.h / wheelstat_433.h):
                     classic ESP32        XIAO ESP32-C3
    RS485 RO -> RX   GPIO16               D7 (GPIO20)
    RS485 DI <- TX   GPIO17               D6 (GPIO21)
    RS485 DE + /RE   GPIO25               D1 (GPIO3)     (tie DE and /RE together)
    CC1101 SCK/MISO/MOSI/CS/GDO0  18/19/23/5/4    D2/D3/D4/D5/D10 (GPIO4/5/6/7/10)
  Wire A to the display's 485_A terminal, B to 485_B and GND to GND.
  Automatic-direction modules (e.g. "TTL485 V2": VCC, GND, TXD, RXD, no DE/RE pins) need no
  DE wire (GPIO25 / D1 then stays unconnected). Their TXD/RXD labels are not consistent between
  makers: if nothing arrives, swap the two wires (wrong way round does no harm at 3.3 V).
  Power them from 3.3 V, and remove the module's 120R resistor (marked "121") if the link
  shows bad frames: the display's transceiver also switches direction by itself and relies
  on bias resistors for the 1 bits.

  Commands (from the display with "rf <command>", or USB serial 115200, newline):
    radio | radio ble|433|both | radio profile <idx> | filter [on|off] | status |
    verbose on|off | restart | help
  Building without RadioLib: uncomment the WS_ENABLE_433 line below.
*/

// #define WS_ENABLE_433 0   // uncomment to build without RadioLib (433 MHz support disabled)

#include <Arduino.h>
#include "wheelstat_relay.h"   // scanning, forwarding and the remote console, shared with the repeater
#include "wheelstat_link.h"    // RS485 framing, shared with the display unit

// No re-sends (the link acknowledges every frame and repeats lost ones itself); everything
// this unit prints goes to the display, its only console.
const RelayConfig RELAY = { "RF unit", "RF unit", WS_ROLE_RFUNIT, WS_LINK_HB_MS, false, true };

static const uint32_t SERIAL_BAUD = 115200;

// ------------------------------------------------------------------
// Packets waiting for the next poll. Filled by the relay core (relaySend), emptied by the link task.
// ------------------------------------------------------------------
static const size_t TXQ_LEN   = 48;
static const size_t TXQ_BYTES = 112;    // largest packet (WsTextPkt) plus room
static_assert(sizeof(WsSensorPkt) <= TXQ_BYTES && sizeof(WsRf433Pkt) <= TXQ_BYTES &&
              sizeof(WsHeartbeat) <= TXQ_BYTES && sizeof(WsTextPkt) <= TXQ_BYTES, "TXQ_BYTES too small");
static_assert(1 + 2 * (1 + sizeof(WsTextPkt)) <= WS_LINK_MAX_PAYLOAD, "a DATA frame must hold two text packets");
static_assert(sizeof(WsLinkPoll) + WS_CMD_MAX <= WS_LINK_MAX_PAYLOAD, "a poll must hold a whole command");

struct TxItem {
  uint32_t queuedMs;    // when relaySend() queued it: its age grows while it waits
  uint8_t  len;
  uint8_t  data[TXQ_BYTES];
};

static TxItem       txq[TXQ_LEN];
static size_t       txHead = 0, txCount = 0;
static portMUX_TYPE linkMux = portMUX_INITIALIZER_UNLOCKED;

// Link state (written by the link task)
static volatile uint32_t lastPollMs  = 0;
static volatile uint32_t pollsTotal  = 0;
static volatile uint32_t framesSent  = 0;    // DATA frames carrying packets
static volatile uint32_t retries     = 0;    // DATA frames repeated because the ack did not come
static volatile uint32_t rxBytes     = 0;    // raw bytes received on the link (wiring check)
static volatile uint32_t otherFrames = 0;    // good frames that were not polls (our own answers heard back)
static volatile uint8_t  wantMode    = 0;    // settings from the display's last poll
static volatile uint8_t  wantProfile = 0xFF;
static volatile uint8_t  wantFilter  = 0xFF;
static volatile bool     wantNew     = false;
static uint8_t           lastCmdRx   = 0;    // last command id taken from a poll (each runs once)
static WsLinkParser      parser;

static bool displayConnected() {
  uint32_t t = lastPollMs;
  return t != 0 && millis() - t < WS_LINK_LOST_MS;
}

// Called by the relay core for every packet. Refused while the display is not polling, so
// a sensor stays "dirty" and goes out (with its true age) once the display is back.
bool relaySend(const uint8_t* pkt, size_t len) {
  if (len == 0 || len > TXQ_BYTES || !displayConnected()) return false;
  bool ok = false;
  portENTER_CRITICAL(&linkMux);
  if (txCount < TXQ_LEN) {
    TxItem& t = txq[(txHead + txCount) % TXQ_LEN];
    t.queuedMs = millis();
    t.len = (uint8_t)len;
    memcpy(t.data, pkt, len);
    txCount++;
    ok = true;
  }
  portEXIT_CRITICAL(&linkMux);
  return ok;
}

void relayPrintLink(Print& out) {
  out.printf("Display link  : %s, %lu polls, %lu frames sent, %lu repeats, %lu bad frames received\n",
             displayConnected() ? "CONNECTED" : "no polls from the display unit",
             (unsigned long)pollsTotal, (unsigned long)framesSent, (unsigned long)retries,
             (unsigned long)parser.crcErrors);
  out.printf("Link received : %lu bytes, %lu other frames\n", (unsigned long)rxBytes, (unsigned long)otherFrames);
  wsLinkPrintPins(out);
}

// Adds delta ms to the age of a sensor / 433 packet (other packets carry no age)
static void addAge(uint8_t* pkt, size_t len, uint32_t delta) {
  if (len < sizeof(WsPktHdr) || delta == 0) return;
  size_t off;
  if (pkt[offsetof(WsPktHdr, type)] == WS_PKT_SENSOR)      off = offsetof(WsSensorPkt, ageMs);
  else if (pkt[offsetof(WsPktHdr, type)] == WS_PKT_RF433)  off = offsetof(WsRf433Pkt, ageMs);
  else return;
  if (len < off + 4) return;
  uint32_t age;
  memcpy(&age, pkt + off, 4);
  age += delta;
  memcpy(pkt + off, &age, 4);
}

// Adds delta to every packet in a DATA payload (entries start after the seq byte)
static void addAgeAll(uint8_t* payload, size_t n, uint32_t delta) {
  size_t i = 1;
  while (i < n) {
    size_t len = payload[i];
    if (i + 1 + len > n) break;
    addAge(payload + i + 1, len, delta);
    i += 1 + len;
  }
}

// ------------------------------------------------------------------
// Link task: answers every POLL with one DATA frame
// ------------------------------------------------------------------
static uint8_t  curPayload[WS_LINK_MAX_PAYLOAD];
static size_t   curLen   = 0;
static uint8_t  curSeq   = 0;     // 0 = no frame waiting for an ack
static uint32_t curBuilt = 0;     // when curPayload's ages were last brought up to date
static uint8_t  seqCounter = 0;

static void answerPoll(const uint8_t* payload, size_t plen) {
  static uint8_t frame[WS_LINK_MAX_PAYLOAD + 6];
  WsLinkPoll poll;
  memcpy(&poll, payload, sizeof(poll));
  uint32_t now = millis();
  if (!displayConnected()) lastCmdRx = 0;      // display (re)started: its command ids start afresh
  pollsTotal = pollsTotal + 1;
  lastPollMs = now;
  wantMode = poll.radioMode;
  wantProfile = poll.rfProfile;
  wantFilter = poll.filter;
  wantNew = true;

  // A console command rides in every poll until its answer is complete: run each id once
  if (poll.cmdId != 0 && poll.cmdId != lastCmdRx && plen > sizeof(WsLinkPoll)) {
    if (relayQueueCommand(poll.cmdId, (const char*)payload + sizeof(WsLinkPoll), plen - sizeof(WsLinkPoll)))
      lastCmdRx = poll.cmdId;
  }

  if (curSeq != 0 && poll.ackSeq == curSeq) curSeq = 0;        // the display has it

  if (curSeq == 0) {
    // New frame: as many queued packets as fit, oldest first
    size_t n = 1;
    portENTER_CRITICAL(&linkMux);
    while (txCount) {
      TxItem& t = txq[txHead];
      if (n + 1 + t.len > WS_LINK_MAX_PAYLOAD) break;
      curPayload[n] = t.len;
      memcpy(curPayload + n + 1, t.data, t.len);
      addAge(curPayload + n + 1, t.len, now - t.queuedMs);
      n += 1 + t.len;
      txHead = (txHead + 1) % TXQ_LEN;
      txCount--;
    }
    portEXIT_CRITICAL(&linkMux);
    if (n > 1) {
      if (++seqCounter == 0) seqCounter = 1;
      curSeq = seqCounter;
      framesSent = framesSent + 1;
    }
    curPayload[0] = curSeq;          // 0 = nothing in it, nothing to ack
    curLen = n;
    curBuilt = now;
  } else {
    // Not acknowledged: send the same frame again, with ages brought up to date
    retries = retries + 1;
    addAgeAll(curPayload, curLen, now - curBuilt);
    curBuilt = now;
  }

  size_t fl = wsLinkBuild(frame, WS_LINK_DATA, curPayload, (uint8_t)curLen);
  wsLinkSend(frame, fl);
}

static void linkTask(void*) {
  for (;;) {
    while (WS_LINK_SERIAL.available()) {
      rxBytes = rxBytes + 1;
      if (!parser.feed((uint8_t)WS_LINK_SERIAL.read())) continue;
      // Our own DATA frames come back here on transceivers whose receiver stays on: ignore them
      if (parser.type != WS_LINK_POLL || parser.len < sizeof(WsLinkPoll)) { otherFrames = otherFrames + 1; continue; }
      answerPoll(parser.buf, parser.len);
    }
    vTaskDelay(1);
  }
}

// ------------------------------------------------------------------
// Arduino entry points
// ------------------------------------------------------------------
void setup() {
  Serial.begin(SERIAL_BAUD);
  delay(300);
  Serial.println("\nWheelStat RF unit");

  seqCounter = (uint8_t)random(256);   // hardware RNG: so a restart never repeats the display's last-acked number
  wsLinkBegin();
  xTaskCreate(linkTask, "link", 4096, nullptr, 3, nullptr);
  wsLinkPrintPins(Serial);

  relayBegin();
  relayPrintHelp();
}

void loop() {
  static bool wasConnected = false;

  // Settings from the display unit's polls (applied here, not in the link task)
  if (wantNew) {
    wantNew = false;
    uint8_t m = wantMode, p = wantProfile, f = wantFilter;
    if (relayApplyRadio(m, p))
      relayCon.printf("Radio set by the display unit: %s, 433 profile %u\n", wsRadioModeName(radioMode),
                      (unsigned)rf433ActiveProfile());
    if (f <= 1 && relayApplyFilter(f == 1))
      relayCon.printf("TPMS filter set by the display unit: %s\n", f ? "ON" : "OFF");
  }

  bool c = displayConnected();
  if (c != wasConnected) {
    wasConnected = c;
    Serial.println(c ? "Display unit connected" : "Display unit not polling - check the RS485 wiring");
  }

  // Bench wiring check on USB serial: what arrives while the display is not heard
  static uint32_t lastDiag = 0, lastBytes = 0, lastBad = 0;
  if (!c && millis() - lastDiag >= 5000) {
    lastDiag = millis();
    uint32_t b = rxBytes, bad = parser.crcErrors;
    uint32_t nb = b - lastBytes, nbad = bad - lastBad;
    lastBytes = b; lastBad = bad;
    Serial.printf("Link check: no polls from the display; last 5 s: %lu bytes, %lu bad frames. ", (unsigned long)nb,
                  (unsigned long)nbad);
    if (nb == 0)
      Serial.printf("Nothing arrives: check the module's receive output -> GPIO%d and its transmit input <- GPIO%d "
                    "(auto-direction modules such as TTL485 V2: try swapping TXD/RXD; with DE/RE pins: both -> GPIO%d), "
                    "VCC 3.3 V, A-A, B-B, GND. On the display run 'rfunit'.\n", WS_LINK_RX, WS_LINK_TX, WS_LINK_DE);
    else
      Serial.println("Bytes arrive but no valid poll: A/B swapped, a 120R terminator loading the bus, or noise.");
  }

  relayLoop();
}
