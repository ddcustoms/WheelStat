# Bill of materials

Parts for one complete system: a car with a caravan or trailer. Items marked *optional* are only needed for the case given in the Notes.

Prices and suppliers change too often to list here. Every part is a common hobby part, available from Waveshare, Seeed Studio, AliExpress, Amazon, Mouser, DigiKey and similar suppliers.

> [!WARNING]
> **Power supply:** a dedicated WheelStat power supply is in development. Until it is available, each unit needs a good-quality, automotive-rated 12 V to 5 V converter, as listed below. Read [Power](hardware.md#power) first.

## Display unit

| Qty | Part | Notes |
|---|---|---|
| 1 | **Waveshare ESP32-S3-Touch-LCD-5B** | 5", 1024 × 600, capacitive touch, ESP32-S3, 16 MB flash, PSRAM, onboard RS485. Make sure it is the **5B** model. |
| 1 | USB-C cable, short, good quality | Power and programming |
| 1 | Automotive 12 V → 5 V DC-DC converter, protected and filtered | See [Power](hardware.md#power). Will be replaced by the WheelStat power supply. |
| 1 | Dash mount or enclosure | To suit the vehicle |

## RF unit

| Qty | Part | Notes |
|---|---|---|
| 1 | **ESP32 dev board** (ESP32-WROOM-32, e.g. "ESP32 DevKit V1") | Used in development. Planned alternative: **Seeed Studio XIAO ESP32-C3** with its external antenna (not yet tested). |
| 1 | **3.3 V RS485 transceiver module** | Automatic-direction "TTL485 V2" type (VCC / GND / TXD / RXD), as used in development, **or** a MAX3485 / SP3485 breakout with DE and /RE pins. It must work at 3.3 V: don't use a 5 V-only MAX485 module. |
| 1 | *optional* **CC1101 433 MHz module** with a 433 MHz antenna | Only for 433 MHz sensors. Buy the 433 MHz version. |
| 1 | Twisted-pair cable, 3 cores minimum (A, B, GND) | To the display unit. A length of Cat5 / Cat6 works well. |
| 1 | 5 V supply | From the same supply as the display, or its own protected converter |
| 1 | Small enclosure, header wires, terminals | To suit |

## Repeater (caravan / trailer)

*Optional: only needed when monitoring a caravan or trailer.*

| Qty | Part | Notes |
|---|---|---|
| 1 | **ESP32 dev board** (WROOM-32) **or an ESP32-C3 board** | A board with an external antenna connector gives better range through a caravan body |
| 1 | *optional* 2.4 GHz antenna (IPEX / U.FL) | For boards with an antenna connector |
| 1 | *optional* **CC1101 433 MHz module** with a 433 MHz antenna | Only for 433 MHz sensors |
| 1 | Automotive 12 V → 5 V DC-DC converter, protected and filtered | From the caravan's 12 V house supply |
| 1 | Enclosure, fuse holder, wiring | To suit |

## Tyre sensors

| Qty | Part | Notes |
|---|---|---|
| up to 12 | **BLE TPMS sensors** of a supported type | See [Known TPMS sensors](sensors.md). The SYTPMS / "BR" type (MAC starting `ac:15:85`) is fully verified. Valve-cap (external) and in-wheel types both work if the protocol is supported. |

A typical tow setup needs 4 sensors on the car, 4 on a tandem-axle caravan, plus one for each spare: 10 in all.

## Development and testing (optional)

| Qty | Part | Notes |
|---|---|---|
| 1+ | Spare ESP32 dev board | Runs the [emulator](../wheelstat_emulator) as a fake BLE tyre sensor |
| 1 | USB-to-serial access (USB cable) | Serial console on each unit, 115 200 baud |
| 1 | *optional* RTL-SDR dongle | To capture an unknown 433 MHz sensor with [rtl_433](https://github.com/merbanan/rtl_433) |
| 1 | Tyre pressure gauge | To check decoded readings |
