#pragma once
#include <Arduino.h>
#include "wheelstat_filter.h"

// ------------------------------------------------------------------
// Common reading structure - every family decoder fills in what it can
// ------------------------------------------------------------------
struct TPMSReading {
  float pressurePsi = 0;   // gauge pressure
  int   tempC       = 0;
  float batteryV    = NAN; // NAN = this sensor does not report battery voltage
  // status flags
  bool alarm = false, rotating = false, still = false, bgRot = false;
  bool decr2 = false, rising = false, decr1 = false, lowBatt = false;
};

inline String describe(const TPMSReading& r) {
  char buf[96];
  snprintf(buf, sizeof(buf), "%.1f psi (%.2f bar)  %d C", r.pressurePsi,
           r.pressurePsi * 0.0689476f, r.tempC);
  String s(buf);
  if (!isnan(r.batteryV)) {
    snprintf(buf, sizeof(buf), "  %.1f V", r.batteryV);
    s += buf;
  }
  if (r.alarm)    s += "  ALARM";
  if (r.rotating) s += "  ROTAT";
  if (r.still)    s += "  STILL";
  if (r.bgRot)    s += "  BGROT";
  if (r.decr2)    s += "  DECR2";
  if (r.rising)   s += "  RISIN";
  if (r.decr1)    s += "  DECR1";
  if (r.lowBatt)  s += "  LBATT";
  return s;
}

// ------------------------------------------------------------------
// Per-family decoders.
// d/len = manufacturer data bytes exactly as the BLE library returns them
// (the first two bytes are the "company ID" position). Return true on success.
// ------------------------------------------------------------------

// SYTPMS / "BR" sensors (ac:15:85) - your existing, working layout
//   d[0]  status flags: 0x80 alarm, 0x40 rotating, 0x20 still, 0x10 bg-rotating,
//                       0x08 decreasing fast, 0x04 rising, 0x02 decreasing slow;
//                       d[0] == 0xFF -> low battery
//   d[1]  battery, 0.1 V        d[2]  temperature, C
//   d[3] low nibble + d[4]  12-bit pressure: (raw - 145) / 10 psi gauge
inline bool decodeSytpmsBr(const uint8_t* d, size_t len, TPMSReading& out) {
  if (len < 7) return false;

  // A whole 0xFF byte means "low battery" and is not a combination of the flag bits
  out.lowBatt  = (d[0] == 0xFF);
  uint8_t f    = out.lowBatt ? 0 : d[0];
  out.alarm    = f & 0x80;
  out.rotating = f & 0x40;
  out.still    = f & 0x20;
  out.bgRot    = f & 0x10;
  out.decr2    = f & 0x08;
  out.rising   = f & 0x04;
  out.decr1    = f & 0x02;

  out.batteryV = d[1] / 10.0f;
  out.tempC    = d[2];

  uint16_t rawP = ((d[3] & 0x0F) << 8) | d[4];
  out.pressurePsi = ((int)rawP - 145) / 10.0f;
  return true;
}

// Sysgration / TP630 / TomTom / Zeepin (80..87:ea:ca, UUID 0xFBB0, company ID 0x0100)
// TODO: fill in offsets. Capture a few raw payloads (the sketch prints them for
// undecoded sensors) and compare with a community decoder (e.g. Theengs Decoder)
// for this family before trusting any layout.
inline bool decodeSysgration(const uint8_t* d, size_t len, TPMSReading& out) {
  (void)d; (void)out;
  if (len < 2) return false;
  // TODO: length check for the real payload size
  // TODO: pressure (units/scaling?), temperature, battery, alarm flags
  return false;
}

// Goodyear BLE TPMS (7c:e1:52, company ID 0x0B99)
inline bool decodeGoodyear(const uint8_t* d, size_t len, TPMSReading& out) {
  (void)d; (void)out;
  if (len < 2) return false;
  // TODO
  return false;
}

// Woan / SwitchBot OEM (b0:e9:fe, b0:a6:04, UUID 0xFD3D)
// Note: these may carry data in service data rather than manufacturer data.
// If so, extend the callback to stash dev.getServiceData() for this family.
inline bool decodeWoan(const uint8_t* d, size_t len, TPMSReading& out) {
  (void)d; (void)out;
  if (len < 2) return false;
  // TODO
  return false;
}

// Steelmate / Jansite / Telink-based generic BLE TPMS (a4:c1:38)
inline bool decodeTelink(const uint8_t* d, size_t len, TPMSReading& out) {
  (void)d; (void)out;
  if (len < 2) return false;
  // TODO
  return false;
}

// Matched by name / loose prefix only - layout unknown
inline bool decodeGeneric(const uint8_t* d, size_t len, TPMSReading& out) {
  (void)d; (void)len; (void)out;
  return false;
}

// 433 MHz template profile (RF433_PROFILES in wheelstat_433.h).
// d/len = the whole frame after the sync word, as the CC1101 received it.
// TODO: layout unknown until the sensor is chosen. Capture frames ("scan" / "sensors"
// print them in hex) and work out the layout before filling this in. CRC filtering is off
// in the radio, so this decoder MUST check the sensor's own checksum and return false on
// a mismatch, or noise will turn into readings.
inline bool decodeRf433A(const uint8_t* d, size_t len, TPMSReading& out) {
  (void)d; (void)len; (void)out;
  return false;
}

// ------------------------------------------------------------------
// Dispatcher
// ------------------------------------------------------------------
inline bool decodeTPMS(TpmsFamily fam, const uint8_t* d, size_t len, TPMSReading& out) {
  switch (fam) {
    case FAM_SYTPMS_BR:  return decodeSytpmsBr(d, len, out);
    case FAM_SYSGRATION: return decodeSysgration(d, len, out);
    case FAM_GOODYEAR:   return decodeGoodyear(d, len, out);
    case FAM_WOAN:       return decodeWoan(d, len, out);
    case FAM_TELINK:     return decodeTelink(d, len, out);
    case FAM_RF433_A:    return decodeRf433A(d, len, out);
    default:            return decodeGeneric(d, len, out);
  }
}
