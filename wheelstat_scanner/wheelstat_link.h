#pragma once
#include <Arduino.h>
#include "wheelstat_proto.h"
#include <driver/gpio.h>
#include <soc/gpio_periph.h>   // GPIO_PIN_MUX_REG, PIN_FUNC_SELECT, PIN_FUNC_GPIO

// WheelStat wired link between the display unit and the RF unit (RS485, half duplex).
// Shared by wheelstat_scanner and wheelstat_rfunit: keep both copies identical.
//
// The display unit is the master. Every WS_LINK_POLL_MS it sends a POLL and the RF unit
// answers each POLL with exactly one DATA frame, so only one side ever drives the bus.
// DATA frames carry the ESP-NOW packets of wheelstat_proto.h (sensor, 433 and heartbeat),
// several per frame. A DATA frame that carries packets has a sequence number which the next
// POLL acknowledges; the RF unit repeats a frame until it is acknowledged, so a frame damaged
// on the wire is sent again instead of being lost. The POLL also carries the radio and
// filter settings the display unit has saved, so the RF unit always follows them.
//
// Frame on the wire: A5 5A | type | len | payload[len] | crc16 low, high
// crc16 is CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) over type, len and payload.

#define WS_LINK_BAUD          115200
#define WS_LINK_POLL_MS       50      // display unit polls this often
#define WS_LINK_REPLY_MS      40      // ...and waits this long for the answer (a full frame takes ~22 ms)
#define WS_LINK_LOST_MS       3000    // RF unit "not connected" after this long without an answer
#define WS_LINK_MAX_PAYLOAD   240
#define WS_LINK_HB_MS         1000    // RF unit heartbeat interval on the wire

enum WsLinkType : uint8_t { WS_LINK_POLL = 1, WS_LINK_DATA = 2 };

struct __attribute__((packed)) WsLinkPoll {
  uint8_t ackSeq;      // sequence number of the last DATA frame accepted (0 = none yet)
  uint8_t radioMode;   // WS_RADIO_* the display unit wants (0 = leave as is)
  uint8_t rfProfile;   // 433 MHz profile the display unit wants (0xFF = leave as is)
  uint8_t filter;      // TPMS filter the display unit wants: 1 on, 0 off (0xFF = leave as is)
  uint8_t cmdId;       // console command in this poll (0 = none); its text follows this struct.
                       // Sent in every poll until the RF unit's answer ends (WS_TEXT_END);
                       // the RF unit runs each id once.
};
// The RF unit's console output comes back as WsTextPkt entries in DATA frames.
// DATA payload: seq (1..255; 0 = frame carries no packets and needs no ack), then the
// packets, each as [length][packet bytes].

// ------------------------------------------------------------------
// Default pins per target. Define WS_LINK_RX / _TX / _DE before including this file to override.
// DE drives the transceiver's DE and /RE pins (tied together): high = transmit.
// -1 = no direction pin (transceiver switches by itself).
// ------------------------------------------------------------------
#ifndef WS_LINK_RX
  #if defined(CONFIG_IDF_TARGET_ESP32S3)
    // Waveshare ESP32-S3-Touch-LCD-5/5B onboard RS485 (SP3485 with automatic direction).
    // From the board schematic: the transceiver's RO goes to GPIO43 and DI to GPIO44,
    // i.e. swapped compared with UART0's default pins.
    #define WS_LINK_RX   43
    #define WS_LINK_TX   44
    #define WS_LINK_DE   -1
  #elif defined(CONFIG_IDF_TARGET_ESP32C3)
    // Seeed XIAO ESP32-C3: RX = D7 (GPIO20), TX = D6 (GPIO21), DE/RE = D1 (GPIO3)
    #define WS_LINK_RX   20
    #define WS_LINK_TX   21
    #define WS_LINK_DE   3
  #else   // classic ESP32 (WROOM-32)
    #define WS_LINK_RX   16
    #define WS_LINK_TX   17
    #define WS_LINK_DE   25
  #endif
#endif

#ifndef WS_LINK_SERIAL
#define WS_LINK_SERIAL Serial1
#endif

inline uint16_t wsCrc16(const uint8_t* d, size_t n, uint16_t crc = 0xFFFF) {
  for (size_t i = 0; i < n; i++) {
    crc ^= (uint16_t)d[i] << 8;
    for (int b = 0; b < 8; b++) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
  }
  return crc;
}

// Builds a frame into out (room for len + 6 bytes); returns its length
inline size_t wsLinkBuild(uint8_t* out, uint8_t type, const uint8_t* payload, uint8_t len) {
  out[0] = 0xA5;
  out[1] = 0x5A;
  out[2] = type;
  out[3] = len;
  if (len) memcpy(out + 4, payload, len);
  uint16_t crc = wsCrc16(out + 2, (size_t)len + 2);
  out[4 + len] = (uint8_t)(crc & 0xFF);
  out[5 + len] = (uint8_t)(crc >> 8);
  return (size_t)len + 6;
}

// Byte-at-a-time frame parser
struct WsLinkParser {
  uint8_t  state = 0, type = 0, len = 0;
  uint16_t pos = 0;
  uint8_t  buf[WS_LINK_MAX_PAYLOAD + 2];
  uint32_t crcErrors = 0;

  void reset() { state = 0; }

  // Feed one byte; true when a complete frame with a good CRC is in type / len / buf
  bool feed(uint8_t c) {
    switch (state) {
      case 0: if (c == 0xA5) state = 1; break;
      case 1: state = (c == 0x5A) ? 2 : (c == 0xA5 ? 1 : 0); break;
      case 2: type = c; state = 3; break;
      case 3:
        len = c; pos = 0;
        state = (len > WS_LINK_MAX_PAYLOAD) ? 0 : 4;
        break;
      case 4:
        buf[pos++] = c;
        if (pos >= (uint16_t)len + 2) {
          state = 0;
          uint8_t hdr[2] = {type, len};
          uint16_t crc = wsCrc16(buf, len, wsCrc16(hdr, 2));
          if ((uint8_t)(crc & 0xFF) == buf[len] && (uint8_t)(crc >> 8) == buf[len + 1]) return true;
          crcErrors++;
        }
        break;
    }
    return false;
  }
};

// Makes the link's RX pin a plain input. Needed on the Waveshare S3: GPIO43 is UART0's TX
// pin, the boot ROM leaves UART0 driving it (idle high), and the ESP-IDF 5.x UART driver only
// routes the pin's input to our UART without taking it back, so the transceiver's receive
// output could never pull it low and nothing was received. Harmless on the other boards.
inline void wsLinkClaimRxPin(int pin) {
  if (pin < 0) return;
  PIN_FUNC_SELECT(GPIO_PIN_MUX_REG[pin], PIN_FUNC_GPIO);   // detach the pin from UART0
  gpio_set_direction((gpio_num_t)pin, GPIO_MODE_INPUT);    // output off, input on
  gpio_pullup_en((gpio_num_t)pin);                         // idle high if the bus floats
}

inline void wsLinkBegin() {
  WS_LINK_SERIAL.setRxBufferSize(1024);
  WS_LINK_SERIAL.begin(WS_LINK_BAUD, SERIAL_8N1, WS_LINK_RX, WS_LINK_TX);
  wsLinkClaimRxPin(WS_LINK_RX);
#if WS_LINK_DE >= 0
  pinMode(WS_LINK_DE, OUTPUT);
  digitalWrite(WS_LINK_DE, LOW);      // receive
#endif
}

// Sends one frame and releases the bus as soon as the last bit is out
inline void wsLinkSend(const uint8_t* frame, size_t n) {
#if WS_LINK_DE >= 0
  digitalWrite(WS_LINK_DE, HIGH);
#endif
  WS_LINK_SERIAL.write(frame, n);
  WS_LINK_SERIAL.flush();             // waits until the UART has shifted everything out
#if WS_LINK_DE >= 0
  digitalWrite(WS_LINK_DE, LOW);
#endif
}

inline void wsLinkPrintPins(Print& out) {
  out.printf("RS485 pins    : RX %d  TX %d  DE/RE %d%s  (%d baud)\n", WS_LINK_RX, WS_LINK_TX, WS_LINK_DE,
             WS_LINK_DE < 0 ? " (automatic direction)" : "", WS_LINK_BAUD);
}
