<p align="center">
  <img src="docs/logo/wheelstat-banner.png" alt="WheelStat: DIY tyre-pressure monitor for 4WD and caravan" width="100%">
</p>

# WheelStat

**An open-source tyre-pressure monitor for a vehicle and its trailer, built from ESP32 boards and off-the-shelf TPMS sensors.**

![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)
![Platform: ESP32](https://img.shields.io/badge/platform-ESP32%20%7C%20ESP32--S3-informational)
![Arduino core 3.x](https://img.shields.io/badge/arduino--esp32-3.x-00979D)
![Status: beta](https://img.shields.io/badge/status-beta-orange)

WheelStat reads Bluetooth (BLE) and 433 MHz tyre-pressure sensors and shows every tyre on a 5-inch touchscreen. It covers a car, a 4WD or a bike, and a caravan or trailer behind it. It raises alarms for high or low pressure, fast pressure loss, high temperature, low battery, weak signal and lost sensors. A repeater in the caravan relays the trailer tyres, so the display in the cab always sees every wheel.

> [!WARNING]
> **WheelStat needs a clean, stable power supply.**
>
> A vehicle's 12 V system has voltage spikes, deep dips while the engine cranks, and electrical noise from the alternator, inverters and pumps. On a poor supply the ESP32 boards can reset, the RS485 link between the units can corrupt data, and the electronics can be damaged.
>
> Power every unit from a good-quality, automotive-rated 12 V to 5 V converter with input protection and filtering. Do not use a cheap cigarette-lighter USB adapter. See [Power](docs/hardware.md#power).
>
> **A dedicated WheelStat power supply is being developed** and will be documented here when it is ready.

> [!CAUTION]
> WheelStat is a hobby project and is not a certified safety device. It can miss a fault or show an old value. Keep checking your tyres with a gauge, and don't operate the touchscreen while driving.

---

## Contents

- [Features](#features)
- [How it works](#how-it-works)
- [Hardware at a glance](#hardware-at-a-glance)
- [Quick start](#quick-start)
- [Documentation](#documentation)
- [Project status](#project-status)
- [Repository layout](#repository-layout)
- [Contributing](#contributing)
- [Licence](#licence)

## Features

- **Up to 12 tyres** in total, from bikes to a car with a three-axle caravan, each with its spare.
- **BLE and 433 MHz receivers.** Choose BLE, 433 MHz or both, separately for the car and the caravan.
- **5-inch touchscreen (1024 × 600)**:
  - an overhead view of the vehicles, with one tile per tyre showing its pressure and temperature;
  - a close-up pop-up for each tyre;
  - a menu for every setting.
- **Web page on a phone or tablet**, switched on from the touchscreen or the serial console. The display unit runs its own Wi-Fi network and shows the same screens and settings in the browser. It also works on a plain ESP32 without a screen. See [Web page](docs/web.md).
- **Alarms**:
  - high pressure, low pressure and fast pressure loss (psi per minute);
  - high temperature, low battery and weak signal;
  - the sensor's own alarm flag, and sensor lost.

  Each limit can be set or turned off. Alarms are acknowledged with one tap, and their pop-ups close by themselves when the tyre returns to normal.
- **Alarm log** of when each alarm started, when it was acknowledged and when it cleared, kept since the last restart.
- **Setup wizard** on first boot: choose the vehicle type, the repeater and the radios, then scan for sensors.
- **Tap-to-assign.** After a scan, tap a sensor and then tap its wheel on a picture of your vehicle.
- **Caravan repeater** over ESP-NOW. It needs no Wi-Fi network, and it re-sends readings so that a lost radio packet doesn't leave a gap.
- **Trailer switch.** Unhitch the caravan and turn the trailer off with one switch at the top of the screen: its tyres are kept but not shown or checked, and the repeater is not used. Turn it back on and everything returns as it was.
- **Night dimming.** A Dim button at the top of the screen drops it to 60 % brightness (adjustable) for driving at night.
- **Values are always fresh.** Every reading is timed from when the sensor itself was heard, not from when a packet arrived. Old readings turn amber and then raise a "sensor lost" alarm.
- **Full serial console** on USB. Every touchscreen action is also a serial command, so you can set up and debug without the screen. The RF unit and the repeater can be controlled from the display unit's console.
- **Tyre sensor emulator** sketch for bench testing without real sensors.

## How it works

```mermaid
flowchart LR
  subgraph CAR["Car / 4WD"]
    S1(["Tyre sensors<br/>BLE / 433 MHz"])
    RF["RF unit<br/>ESP32 + CC1101"]
    D["Display unit<br/>Waveshare ESP32-S3<br/>5-inch touchscreen"]
    S1 -. radio .-> RF
    RF == "RS485 (wired)" ==> D
  end
  subgraph VAN["Caravan / trailer"]
    S2(["Tyre sensors<br/>BLE / 433 MHz"])
    R["Repeater<br/>ESP32 + CC1101"]
    S2 -. radio .-> R
  end
  R -- "ESP-NOW (2.4 GHz)" --> D
```

| Unit | Sketch | Job |
|---|---|---|
| **Display unit** | [`wheelstat_scanner`](wheelstat_scanner) | Decodes all sensor data, runs the alarms, draws the touchscreen, hosts the web page and holds every setting. |
| **RF unit** | [`wheelstat_rfunit`](wheelstat_rfunit) | The display's own radio receiver, wired to it over RS485. It listens for the car's sensors and passes the raw data on. |
| **Repeater** | [`wheelstat_repeater`](wheelstat_repeater) | Sits in the caravan, listens for the caravan's sensors, and forwards the raw data to the display unit over ESP-NOW. |
| **Emulator** | [`wheelstat_emulator`](wheelstat_emulator) | A fake BLE tyre sensor for testing (optional). |

All decoding happens on the display unit. The RF unit and the repeater forward raw sensor data, so new sensor types are added in one place. The car's sensors are always read directly by the RF unit, so the car keeps working when the repeater is off or out of range.

## Hardware at a glance

| | Needed for | Main parts |
|---|---|---|
| Display unit | always | Waveshare **ESP32-S3-Touch-LCD-5B** (5", 1024 × 600, capacitive touch, onboard RS485) |
| RF unit | always (with the Waveshare display) | ESP32 board, 3.3 V RS485 module, CC1101 module (only for 433 MHz sensors) |
| Repeater | a caravan or trailer | ESP32 or ESP32-C3 board (external antenna recommended), CC1101 module (only for 433 MHz sensors) |
| Sensors | always | Supported BLE TPMS sensors, see [Known TPMS sensors](docs/sensors.md) |
| Power | always | A clean 5 V supply for each unit, see the warning above |

For the full list and the wiring:
- the [Bill of materials](docs/bom.md);
- the [Hardware guide](docs/hardware.md).

## Quick start

1. **Get the parts.** Use the [Bill of materials](docs/bom.md) and check that your sensors are on the [supported list](docs/sensors.md).
2. **Wire the RF unit to the display unit.** Connect A, B and GND, as described in the [Hardware guide](docs/hardware.md#rf-unit-to-display-unit-rs485).
3. **Install the tools.**
   - Install the Arduino IDE 2.x.
   - Install the **esp32 by Espressif Systems** core, version 3.x.
   - Install these libraries: **RadioLib**, **lvgl 8.4**, **ESP32_Display_Panel**, **ESP32_IO_Expander** and **esp-lib-utils**.

   See [Flashing](docs/flashing.md).
4. **Flash the units** with the board settings given in [Flashing](docs/flashing.md#board-settings). Flash all three from the same version of the code, because the units must speak the same protocol version.

   **No compiling:** if your boards and wiring match the documentation exactly, flash the ready-built `.bin` files from the [latest release](https://github.com/ddcustoms/WheelStat/releases) instead of steps 3 and 4. You can do that from a web browser. See [Flashing a prebuilt release](docs/flashing.md#flashing-a-prebuilt-release-no-compiling).
5. **Power up the display unit.** The setup wizard opens: pick your vehicle, pair the repeater, choose the radios and scan for sensors. Then tap each sensor and tap the wheel it is fitted to.

The [Operating guide](docs/operation.md) covers daily use, alarms, the menus and the serial commands.

## Documentation

| Document | Contents |
|---|---|
| [Hardware guide](docs/hardware.md) | Requirements, wiring and pin tables, RS485 and antenna notes, power |
| [Bill of materials](docs/bom.md) | Parts list for each unit |
| [Flashing](docs/flashing.md) | Toolchain, libraries, board settings, uploading, building from the command line |
| [Known TPMS sensors](docs/sensors.md) | Which sensors work and how they are recognised; how to help add a new one |
| [Operating guide](docs/operation.md) | Setup wizard, screens, alarms, menus, repeater, alarm log, serial commands |
| [Troubleshooting](docs/troubleshooting.md) | Common problems and how to diagnose them |
| [Web page](docs/web.md) | The display and settings on a phone or tablet over the display unit's own Wi-Fi |
| [Contributing](CONTRIBUTING.md) | How to report problems and add sensor support |

## Project status

WheelStat is in **beta**. What works today:

| Area | Status |
|---|---|
| BLE scanning, decoding, alarms, serial console | Working |
| RF unit ↔ display unit over RS485 | Working on hardware |
| Repeater over ESP-NOW | Working on hardware |
| SYTPMS / "BR" BLE sensors | Supported and verified |
| LyTPMS BLE sensors | Supported; pressure checked against a gauge |
| Sysgration / TP630 BLE sensors | Decoder written, not yet verified on a real sensor |
| Touchscreen: tyre view, alarm pop-ups, menus, setup wizard, wheel picture, alarm log | Working on hardware (Waveshare 5B) |
| Web page on a phone or tablet | Written and tested in a browser; not yet tested on hardware |
| 433 MHz sensors | Receiver works and shows raw frames; no sensor decoder yet |
| Dedicated power supply | In development |

Everything is on the `main` branch: touchscreen display, web page, RF unit over RS485, and everything described here.

## Repository layout

```
WheelStat/
├── wheelstat_scanner/      Display unit (Waveshare ESP32-S3 touchscreen, or a plain ESP32 with serial only)
├── wheelstat_rfunit/       RF unit: the display unit's receiver, on RS485
├── wheelstat_repeater/     Caravan repeater: forwards over ESP-NOW
├── wheelstat_emulator/     Fake BLE tyre sensor for bench tests
├── docs/                   Documentation
├── CONTRIBUTING.md
└── LICENSE                 GNU GPL v3
```

Each folder is one Arduino sketch, and the `.ino` file must keep the folder's name.

Shared headers are copied into each sketch that uses them, and the copies must stay identical:
- `wheelstat_proto.h`, `wheelstat_filter.h` and `wheelstat_433.h` (all three radio units);
- `wheelstat_relay.h` (repeater and RF unit);
- `wheelstat_link.h` (display unit and RF unit).

## Contributing

Bug reports and sensor captures are very welcome, especially raw data from sensor types that aren't supported yet. Read [CONTRIBUTING.md](CONTRIBUTING.md) first. A sensor decoder is only added once its byte layout has been checked against a real sensor and a gauge. We don't guess layouts.

## Licence

WheelStat is free software under the [GNU General Public License v3.0](LICENSE). It comes with **no warranty**. You use it at your own risk.

### Acknowledgements

The community reverse-engineering work behind the sensor decoders is credited in [Known TPMS sensors](docs/sensors.md#sources). The touchscreen uses [LVGL](https://lvgl.io) and Espressif's [ESP32_Display_Panel](https://github.com/esp-arduino-libs/ESP32_Display_Panel). The 433 MHz receiver uses [RadioLib](https://github.com/jgromes/RadioLib).
