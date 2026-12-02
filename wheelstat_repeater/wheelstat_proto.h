#pragma once
#include <stdint.h>
#include <stddef.h>

// WheelStat ESP-NOW protocol, shared by the display unit (wheelstat_scanner) and the
// repeater (wheelstat_repeater). Keep the copies of this file in both folders identical.

#define WS_NOW_CHANNEL     1       // both units must use the same Wi-Fi channel
#define WS_NOW_NET_ID      0x42    // change on BOTH units to keep neighbours' units apart
#define WS_NOW_VERSION     4       // v3: 433 MHz frames, radio mode in heartbeat, family in sensor packets
                                   // v4: 32-bit ageMs (repeater re-sends readings up to minutes old)
#define WS_NAME_LEN        12      // repeater friendly name (not necessarily NUL-terminated on the wire)
#define WS_ROLE_REPEATER   1       // heartbeat role: "I am a WheelStat repeater"
#define WS_MAX_DATA        31      // max payload bytes forwarded per sensor packet

#define WS_FLAG_BLE_OK     0x01    // heartbeat flag: BLE scanner running
#define WS_FLAG_RF433_OK   0x02    // heartbeat flag: CC1101 detected

#define WS_RADIO_BLE       0x01    // radio mode bitmask: BLE
#define WS_RADIO_433       0x02    //                     433 MHz   (3 = both)

enum WsPktType : uint8_t {
  WS_PKT_HEARTBEAT = 1,   // repeater -> display, every few seconds: "I'm alive" + status
  WS_PKT_SENSOR    = 2,   // repeater -> display: one forwarded BLE TPMS advertisement
  WS_PKT_RF433     = 3,   // repeater -> display: one received 433 MHz frame
};

struct __attribute__((packed)) WsPktHdr {
  uint8_t magic0;      // 'W'
  uint8_t magic1;      // 'S'
  uint8_t version;
  uint8_t netId;
  uint8_t type;
};

struct __attribute__((packed)) WsHeartbeat {
  WsPktHdr h;
  uint32_t uptimeS;        // repeater uptime
  uint32_t forwarded;      // sensor packets forwarded since boot
  uint8_t  sensorsSeen;    // distinct sensors heard in the last 60 s
  uint16_t lastTpmsAgeS;   // seconds since any sensor was heard (0xFFFF = never)
  uint16_t supplyMv;       // supply voltage in mV (0 = not measured)
  uint8_t  flags;          // WS_FLAG_*
  uint8_t  role;           // WS_ROLE_REPEATER - the display unit only lists/pairs with these
  char     name[WS_NAME_LEN];   // friendly name, e.g. "Caravan"
  uint8_t  radioMode;      // radios the repeater has enabled (WS_RADIO_* bitmask)
};

struct __attribute__((packed)) WsSensorPkt {      // BLE advertisement
  WsPktHdr h;
  uint8_t  mac[6];         // sensor MAC, standard order
  int8_t   rssi;           // RSSI as heard by the repeater
  uint8_t  family;         // TpmsFamily the repeater matched it as
  uint32_t ageMs;          // how long ago the repeater heard it (the display unit's freshness comes from this)
  uint8_t  len;            // valid bytes in data[]
  uint8_t  data[WS_MAX_DATA];   // manufacturer data exactly as the BLE library returns it
};

struct __attribute__((packed)) WsRf433Pkt {       // 433 MHz frame
  WsPktHdr h;
  uint8_t  profile;        // index into RF433_PROFILES (identical table on both units)
  int8_t   rssi;
  uint32_t ageMs;          // how long ago the repeater heard it
  uint8_t  len;
  uint8_t  data[WS_MAX_DATA];   // frame bytes as received after the sync word
};

// ESP-NOW payloads are limited to 250 bytes (v1); keep every packet well inside that
static_assert(sizeof(WsHeartbeat) <= 250, "heartbeat too big for ESP-NOW");
static_assert(sizeof(WsSensorPkt) <= 250, "sensor packet too big for ESP-NOW");
static_assert(sizeof(WsRf433Pkt)  <= 250, "433 packet too big for ESP-NOW");

inline void wsInitHdr(WsPktHdr& h, uint8_t type) {
  h.magic0 = 'W'; h.magic1 = 'S';
  h.version = WS_NOW_VERSION;
  h.netId = WS_NOW_NET_ID;
  h.type = type;
}

inline bool wsHdrValid(const WsPktHdr& h) {
  return h.magic0 == 'W' && h.magic1 == 'S' && h.version == WS_NOW_VERSION && h.netId == WS_NOW_NET_ID;
}
