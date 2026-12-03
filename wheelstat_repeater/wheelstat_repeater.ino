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
    3. Keep wheelstat_proto.h, wheelstat_filter.h and wheelstat_433.h identical on all units,
       and wheelstat_relay.h identical with the RF unit's copy.

  Commands (USB serial 115200, newline; or from the paired display unit with "rpt <command>",
  whose output then comes back to the display by ESP-NOW unicast):
    radio                 show radio mode and 433 MHz receiver status
    radio ble|433|both    choose the radios to listen on (saved in flash)
    radio profile <idx>   choose the 433 MHz profile (saved in flash)
    filter [on|off]       TPMS filter (off = forward every BLE device, for fault finding)
    status                forwarding counters and the sensors heard recently
    verbose on|off        print every forwarded packet
    restart
    help

  Building without RadioLib: uncomment the WS_ENABLE_433 line below.
*/

// #define WS_ENABLE_433 0   // uncomment to build without RadioLib (433 MHz support disabled)

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "wheelstat_relay.h"   // scanning and forwarding, shared with the RF unit

// Shown on the display unit (max 12 characters). The repeater re-sends readings because
// ESP-NOW broadcasts are not acknowledged. Messages printed outside a remote command stay on
// USB serial (they would otherwise be broadcast to every display unit in range).
const RelayConfig RELAY = { "Caravan", "Repeater", WS_ROLE_REPEATER, 5000, true, false };

static const uint32_t SERIAL_BAUD = 115200;
static const uint8_t  BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// Display unit that sent the last remote command: its answer goes back to it alone
static uint8_t      cmdSrcMac[6] = {0};
static bool         cmdSrcSet    = false;
static uint8_t      lastCmdId    = 0;      // each command id runs once (the display repeats unanswered ones)
static portMUX_TYPE nowMux = portMUX_INITIALIZER_UNLOCKED;

// ------------------------------------------------------------------
// ESP-NOW: readings and heartbeats are broadcast (no pairing needed on this side); remote
// commands arrive by unicast from the display unit and are answered by unicast.
// ------------------------------------------------------------------

// Runs in the Wi-Fi task: only copies the command (loop() runs it)
static void handleNowPacket(const uint8_t* mac, const uint8_t* data, int len) {
  if (!mac || len < (int)offsetof(WsCmdPkt, text) + 1) return;
  WsPktHdr h;
  memcpy(&h, data, sizeof(h));
  if (!wsHdrValid(h) || h.type != WS_PKT_CMD) return;
  uint8_t id = data[offsetof(WsCmdPkt, cmdId)];
  size_t  n  = (size_t)len - offsetof(WsCmdPkt, text);
  if (id == 0) return;
  portENTER_CRITICAL(&nowMux);
  bool fresh = !(id == lastCmdId && cmdSrcSet && memcmp(cmdSrcMac, mac, 6) == 0);
  portEXIT_CRITICAL(&nowMux);
  if (!fresh) return;
  // Set the reply address only once the command is accepted, so a repeat cannot redirect
  // the answer of a command that is still running
  if (!relayQueueCommand(id, (const char*)data + offsetof(WsCmdPkt, text), n)) return;
  portENTER_CRITICAL(&nowMux);
  memcpy(cmdSrcMac, mac, 6);
  cmdSrcSet = true;
  lastCmdId = id;
  portEXIT_CRITICAL(&nowMux);
}

// The receive callback signature differs between arduino-esp32 core 2.x and 3.x
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
static void onNowRecv(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
  handleNowPacket(info ? info->src_addr : nullptr, data, len);
}
#else
static void onNowRecv(const uint8_t* mac, const uint8_t* data, int len) {
  handleNowPacket(mac, data, len);
}
#endif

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
  esp_now_register_recv_cb(onNowRecv);
  return true;
}

// Called by the relay core for every packet. Console text goes to the display unit that
// sent the command (unicast, so ESP-NOW acknowledges and retries it); the rest is broadcast.
bool relaySend(const uint8_t* pkt, size_t len) {
  if (len > offsetof(WsPktHdr, type) && pkt[offsetof(WsPktHdr, type)] == WS_PKT_TEXT) {
    uint8_t dst[6];
    portENTER_CRITICAL(&nowMux);
    bool have = cmdSrcSet;
    memcpy(dst, cmdSrcMac, 6);
    portEXIT_CRITICAL(&nowMux);
    if (!have) return true;            // no display has asked: nothing to answer (drop quietly)
    if (!esp_now_is_peer_exist(dst)) {  // peers cannot be added in the receive callback
      esp_now_peer_info_t peer = {};
      memcpy(peer.peer_addr, dst, 6);
      peer.channel = 0;
      peer.ifidx   = WIFI_IF_STA;
      peer.encrypt = false;
      if (esp_now_add_peer(&peer) != ESP_OK) return false;
    }
    return esp_now_send(dst, pkt, len) == ESP_OK;
  }
  return esp_now_send(BROADCAST_MAC, pkt, len) == ESP_OK;
}

void relayPrintLink(Print& out) {
  out.printf("ESP-NOW       : MAC %s, channel %d, net id 0x%02X\n", WiFi.macAddress().c_str(),
             WS_NOW_CHANNEL, WS_NOW_NET_ID);
}

// ------------------------------------------------------------------
// Arduino entry points
// ------------------------------------------------------------------
void setup() {
  Serial.begin(SERIAL_BAUD);
  delay(300);
  Serial.println("\nWheelStat repeater");

  bool nowOk = startEspNow();
  Serial.printf("Repeater \"%s\"  MAC: %s   (channel %d, net id 0x%02X)\n",
                RELAY.name, WiFi.macAddress().c_str(), WS_NOW_CHANNEL, WS_NOW_NET_ID);
  if (!nowOk) Serial.println("WARNING: ESP-NOW not running - nothing will be forwarded");

  relayBegin();
  relayPrintHelp();
}

void loop() {
  relayLoop();
}
