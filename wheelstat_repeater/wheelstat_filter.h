#pragma once
#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEAdvertisedDevice.h>

// Ported from a NimBLE version to the Arduino ESP32 BLE library.
// The prefix/ID tables below are community-sourced - verify against your own sensors.

enum TpmsFamily : uint8_t {
  FAM_NONE = 0,     // not recognised as TPMS
  FAM_GENERIC,      // looks like TPMS but family unknown
  FAM_SYTPMS_BR,
  FAM_SYSGRATION,
  FAM_GOODYEAR,
  FAM_WOAN,
  FAM_TELINK,
  FAM_RF433_A,      // 433 MHz template profile (layout unknown until the sensor is chosen)
  FAM_LYTPMS,       // "LYTPMS" app sensors (company ID 0x00AC, also advertise UUID 0xFBB0)
  FAM_COUNT        // keep last; families are saved in flash as numbers, so only append above
};

inline const char* familyName(TpmsFamily f) {
  switch (f) {
    case FAM_SYTPMS_BR:  return "SYTPMS/BR";
    case FAM_SYSGRATION: return "Sysgration/TP630";
    case FAM_GOODYEAR:   return "Goodyear";
    case FAM_WOAN:       return "Woan/OEM";
    case FAM_TELINK:     return "Telink/Generic";
    case FAM_GENERIC:    return "Generic";
    case FAM_RF433_A:    return "433/A template";
    case FAM_LYTPMS:     return "LyTPMS";
    default:             return "-";
  }
}

struct TpmsMacRule {
  TpmsFamily family;
  uint8_t b0Min, b0Max;   // allowed range for first octet (same value = exact match)
  uint8_t b1, b2;
};

// MAC prefixes in standard display order (aa:bb:cc:...)
static const TpmsMacRule KNOWN_TPMS_MACS[] = {
  { FAM_SYSGRATION, 0x80, 0x87, 0xEA, 0xCA },  // 80:EA:CA .. 87:EA:CA (slot encoded in byte 0)
  { FAM_SYTPMS_BR,  0xAC, 0xAC, 0x15, 0x85 },
  { FAM_GOODYEAR,   0x7C, 0x7C, 0xE1, 0x52 },
  { FAM_WOAN,       0xB0, 0xB0, 0xE9, 0xFE },
  { FAM_WOAN,       0xB0, 0xB0, 0xA6, 0x04 },
  { FAM_TELINK,     0xA4, 0xA4, 0xC1, 0x38 },
  { FAM_GENERIC,    0x4C, 0x4C, 0x65, 0xA8 },
};

struct TpmsIdRule { uint16_t id; TpmsFamily family; };

// 16-bit service UUIDs advertised by BLE TPMS sensors
static const TpmsIdRule KNOWN_TPMS_UUIDS[] = {
  { 0xFBB0, FAM_SYSGRATION },
  { 0x27A5, FAM_SYTPMS_BR },
  { 0xFD3D, FAM_WOAN },
};

// Company IDs as read from the first two manufacturer-data bytes (little-endian)
static const TpmsIdRule KNOWN_TPMS_COMPANY_IDS[] = {
  { 0x0100, FAM_SYSGRATION },
  { 0x0B99, FAM_GOODYEAR },
  { 0x00AC, FAM_LYTPMS },
};

// Family from a lowercase "aa:bb:cc:dd:ee:ff" address only (FAM_NONE if no rule matches)
inline TpmsFamily familyFromMac(const String& addr) {
  if (addr.length() < 8) return FAM_NONE;
  uint8_t b0 = (uint8_t)strtoul(addr.substring(0, 2).c_str(), nullptr, 16);
  uint8_t b1 = (uint8_t)strtoul(addr.substring(3, 5).c_str(), nullptr, 16);
  uint8_t b2 = (uint8_t)strtoul(addr.substring(6, 8).c_str(), nullptr, 16);
  for (const auto& r : KNOWN_TPMS_MACS)
    if (b0 >= r.b0Min && b0 <= r.b0Max && b1 == r.b1 && b2 == r.b2) return r.family;
  return FAM_NONE;
}

// Returns true if the advertisement looks like a TPMS sensor; *family gets the best guess.
// mfg/mfgLen: manufacturer data incl. the 2 company-ID bytes.
inline bool isKnownTpmsSensor(BLEAdvertisedDevice& dev, const String& addr,
                              const uint8_t* mfg, size_t mfgLen,
                              TpmsFamily* family = nullptr) {
  // 1. MAC prefix
  TpmsFamily f = familyFromMac(addr);
  if (f != FAM_NONE) { if (family) *family = f; return true; }

  // 2. Manufacturer company ID - checked before the UUID because LyTPMS and
  //    Sysgration sensors both advertise UUID 0xFBB0 but differ in company ID
  if (mfgLen >= 2) {
    uint16_t cid = mfg[0] | (mfg[1] << 8);
    for (const auto& r : KNOWN_TPMS_COMPANY_IDS) {
      if (cid == r.id) { if (family) *family = r.family; return true; }
    }
  }

  // 3. Advertised service UUIDs
  for (const auto& r : KNOWN_TPMS_UUIDS) {
    if (dev.isAdvertisingService(BLEUUID(r.id))) {
      if (family) *family = r.family;
      return true;
    }
  }

  // 4. Name fallback
  if (dev.haveName()) {
    String name = String(dev.getName().c_str());
    if (name == "BR")            { if (family) *family = FAM_SYTPMS_BR; return true; }
    if (name.startsWith("TPMS")) { if (family) *family = FAM_GENERIC;   return true; }
  }

  return false;
}
