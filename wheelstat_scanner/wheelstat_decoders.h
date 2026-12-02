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
  float batteryPct  = NAN; // NAN = this sensor does not report battery percent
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
  if (!isnan(r.batteryPct)) {
    snprintf(buf, sizeof(buf), "  batt %.0f%%", r.batteryPct);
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
// Layout from the user's table, cross-checked with the Theengs Decoder "TPMS" model:
//   d[0..1]   00 01        company ID position
//   d[2]      0x80 + slot  sensor position (0x80..0x83 = FL/FR/RL/RR as paired)
//   d[3..4]   EA CA        MAC prefix
//   d[5..7]   sensor ID
//   d[8..11]  pressure, uint32 LE, Pa (Theengs: /100000 = bar). Treated as gauge:
//             NOT verified - an off-tyre sensor should read ~0 psi if gauge,
//             ~14.7 psi if absolute.
//   d[12..15] temperature, int32 LE, 0.01 C
//   d[16]     battery, %
//   d[17]     bit 0 = alarm (pressure / leak)
// There is no checksum, so reject frames whose fixed bytes or ranges are wrong.
inline bool decodeSysgration(const uint8_t* d, size_t len, TPMSReading& out) {
  if (len != 18) return false;
  if (d[0] != 0x00 || d[1] != 0x01) return false;
  if (d[2] < 0x80 || d[2] > 0x87) return false;
  if (d[3] != 0xEA || d[4] != 0xCA) return false;

  uint32_t pa = (uint32_t)d[8] | ((uint32_t)d[9] << 8) |
                ((uint32_t)d[10] << 16) | ((uint32_t)d[11] << 24);
  int32_t t   = (int32_t)((uint32_t)d[12] | ((uint32_t)d[13] << 8) |
                          ((uint32_t)d[14] << 16) | ((uint32_t)d[15] << 24));
  // 1,000,000 Pa = 145 psi: well above any car or caravan tyre
  if (pa > 1000000UL || t < -4000 || t > 15000 || d[16] > 100) return false;

  out.pressurePsi = pa * 0.000145038f;
  out.tempC       = (int)lroundf(t / 100.0f);
  out.batteryPct  = d[16];
  out.alarm       = d[17] & 0x01;
  return true;
}

// LyTPMS app sensors (company ID 0x00AC, UUID 0xFBB0), 17 bytes incl. company ID.
// Layout from julianjc84/TPMS PROTOCOL.md and bkbilly/tpms_ble (both community
// reverse-engineering), p = d + 2:
//   p[0]      header, high nibble 0xB (meaning unknown; bkbilly reads it as battery)
//   p[1]      pressure low 8 bits     p[6]  pressure bit 8 (0 or 1)
//             counts x 0.03144 bar gauge (ITPMS app formula; the other source says 1/32)
//   p[2]      temperature, C + 55
//   p[3]      status: 0 steady, 1 falling, 2 rising per one source (3 also seen)
//   p[4..5]   battery, mV, big-endian (tentative)
//   p[7], p[8] unknown         p[9..14]  sensor MAC, byte-reversed
// Checked by the user 2026-12-02: 3f -> 1.98 bar against a 2.0 bar gauge.
// Temperature read 26 C vs 22 C ambient (not yet confirmed). No checksum is known,
// so reject frames whose fixed bytes or ranges are wrong.
inline bool decodeLyTpms(const uint8_t* d, size_t len, TPMSReading& out) {
  if (len != 17 || d[0] != 0xAC || d[1] != 0x00) return false;
  const uint8_t* p = d + 2;
  if ((p[0] & 0xF0) != 0xB0 || p[6] > 1) return false;

  int raw   = p[1] + (p[6] ? 256 : 0);
  int tempC = (int)p[2] - 55;
  if (tempC < -40 || tempC > 150) return false;

  out.pressurePsi = raw * 0.03144f * 14.5038f;
  out.tempC       = tempC;
  uint16_t mv     = ((uint16_t)p[4] << 8) | p[5];
  if (mv >= 1500 && mv <= 3700) out.batteryV = mv / 1000.0f;  // else leave NAN
  // Not mapped to `alarm`: 0x03 was seen on a healthy tyre, so the status byte's
  // meaning is not known well enough to raise an alarm from it.
  out.decr1  = (p[3] == 1);
  out.rising = (p[3] == 2);
  return true;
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
    // A sensor added before LyTPMS was recognised (or reported by an older repeater)
    // may be saved as Sysgration, since both share UUID 0xFBB0: each decoder checks
    // its own company ID, so trying both is safe.
    case FAM_SYSGRATION: return decodeSysgration(d, len, out) || decodeLyTpms(d, len, out);
    case FAM_LYTPMS:     return decodeLyTpms(d, len, out);
    case FAM_GOODYEAR:   return decodeGoodyear(d, len, out);
    case FAM_WOAN:       return decodeWoan(d, len, out);
    case FAM_TELINK:     return decodeTelink(d, len, out);
    case FAM_RF433_A:    return decodeRf433A(d, len, out);
    default:            return decodeGeneric(d, len, out);
  }
}
