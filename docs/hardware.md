# Hardware guide

This guide covers what each WheelStat unit needs, how the units are wired, and how to power them. For part numbers and quantities, see the [Bill of materials](bom.md).

> [!WARNING]
> **Use a clean power supply.** Read [Power](#power) before you install anything in a vehicle. A dedicated WheelStat power supply is being developed.

- [System overview](#system-overview)
- [Display unit](#display-unit)
- [RF unit](#rf-unit)
- [Repeater](#repeater)
- [RF unit to display unit (RS485)](#rf-unit-to-display-unit-rs485)
- [CC1101 433 MHz receiver](#cc1101-433-mhz-receiver)
- [Antennas and placement](#antennas-and-placement)
- [Power](#power)
- [Test bench setup](#test-bench-setup)

## System overview

| Unit | Location | Board | Radios | Talks to the display by |
|---|---|---|---|---|
| Display unit | Dashboard | Waveshare ESP32-S3-Touch-LCD-5B | ESP-NOW (from the repeater) | - |
| RF unit | Car, near the display | ESP32 (ESP32-C3 planned) | BLE, plus 433 MHz with a CC1101 | RS485 cable |
| Repeater | Caravan / trailer | ESP32 or ESP32-C3 | BLE, plus 433 MHz with a CC1101 | ESP-NOW |

Requirements:

- A **display unit** and an **RF unit** are always needed. The Waveshare board has no free pins for a 433 MHz radio. Moving BLE scanning to the RF unit also leaves the display's own 2.4 GHz radio free for ESP-NOW.
- A **repeater** is only needed for a caravan or trailer. Without one, the system monitors the car alone.
- A **CC1101** module is only needed for 433 MHz sensors. BLE sensors need no extra radio.
- The display unit holds at most **12 sensors** in total.

The display sketch also runs on a plain ESP32 dev board **without a screen**, using its own BLE radio and an optional CC1101. In that mode it is driven from the USB serial console only. This is useful for development and bench testing.

## Display unit

**Board:** [Waveshare ESP32-S3-Touch-LCD-5B](https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-5B): a 5-inch 1024 × 600 IPS panel with capacitive touch, an ESP32-S3 with 16 MB flash and octal PSRAM, and an onboard RS485 transceiver.

Make sure you get the **5B** (1024 × 600). The software is configured for that board.

Board facts that matter to WheelStat (from the Waveshare V1.2 schematic):

| Item | Detail |
|---|---|
| USB | One USB-C port on the S3's native USB (GPIO19/20). Used for flashing and for the serial console. *USB CDC On Boot* must be enabled (see [Flashing](flashing.md#board-settings)). |
| RS485 | SP3485 transceiver with **automatic direction**: RO → GPIO43, DI ← GPIO44. Screw terminals 485_A and 485_B. |
| Termination | Switch SW2 adds a 120 Ω terminator. **Leave it off** (see [RS485](#rf-unit-to-display-unit-rs485)). |
| Free GPIO | None suitable for a CC1101. The DI0/DI1 and DO0/DO1 terminals are opto-isolated I/O, not GPIO. |
| I/O expander | CH422G drives touch reset, the backlight, LCD reset and the SD card chip select. |

WheelStat uses the board's RS485 port for the RF unit and its 2.4 GHz radio for ESP-NOW from the repeater. It doesn't use the CAN port, the SD card or the isolated I/O.

## RF unit

The RF unit is the display unit's receiver. It listens for the car's tyre sensors and passes the raw data to the display over RS485. It has no user interface of its own: its settings come from the display unit, and its USB port is only for flashing and bench tests.

**Board options:**

| Board | Status |
|---|---|
| ESP32 dev board (ESP32-WROOM-32) | Used during development, working |
| Seeed Studio XIAO ESP32-C3 with external antenna | Planned target (pins already defined, not yet tested) |

**Pinout:** the defaults are in `wheelstat_link.h` and `wheelstat_433.h`.

| Signal | ESP32 (WROOM-32) | XIAO ESP32-C3 |
|---|---|---|
| RS485 RO → ESP32 RX | GPIO16 | D7 (GPIO20) |
| RS485 DI ← ESP32 TX | GPIO17 | D6 (GPIO21) |
| RS485 DE + /RE (tied together) | GPIO25 | D1 (GPIO3) |
| CC1101 SCK | GPIO18 | GPIO4 |
| CC1101 MISO (SO) | GPIO19 | GPIO5 |
| CC1101 MOSI (SI) | GPIO23 | GPIO6 |
| CC1101 CSN | GPIO5 | GPIO7 |
| CC1101 GDO0 | GPIO4 | GPIO10 |
| CC1101 GDO2 | not connected | not connected |

The DE pin is only used by transceivers that have DE and /RE pins (MAX3485, SP3485 breakouts). Automatic-direction modules don't have one: leave GPIO25 / D1 unconnected.

## Repeater

The repeater sits in the caravan or trailer. It listens for the trailer's sensors and broadcasts the raw data to the display unit over ESP-NOW every time it hears them. While a reading is less than 5 minutes old, it also repeats it every 10 seconds, so a lost packet doesn't leave a gap. It sends a heartbeat every 5 seconds. The display unit uses the heartbeat to show the repeater's status and to detect when the repeater is lost.

**Board:** an ESP32 dev board (WROOM-32), or an ESP32-C3. Pick a board with an **external antenna connector** if the caravan body is metal or the trailer is long.

**Pinout:** the CC1101 uses the same pins as on the RF unit (see the table above). The repeater has no RS485.

**Name:** the repeater calls itself "Caravan" on the display. To change the name, edit `RELAY` near the top of `wheelstat_repeater.ino` (at most 12 characters).

## RF unit to display unit (RS485)

| RF unit RS485 module | Display unit (Waveshare 5B) |
|---|---|
| A | 485_A terminal |
| B | 485_B terminal |
| GND | GND |

- **Cable:** use twisted pair for A and B (one pair of a Cat5 cable is ideal), plus a ground wire. The link runs at 115 200 baud. The display polls the RF unit 20 times a second, and the RF unit answers each poll.
- **Module supply:** power the RS485 module from **3.3 V**, not 5 V, so its logic levels match the ESP32.
- **Termination: start with none.** The Waveshare transceiver switches direction by itself. It drives only the 0 bits and relies on bias resistors for the 1 bits, so a 120 Ω terminator can make the 1 bits unreadable. Keep Waveshare switch SW2 **off**. If the display reports bad frames, remove the 120 Ω resistor on the RS485 module as well (usually marked `121`).
- **Automatic-direction modules** (for example "TTL485 V2", with pins VCC, GND, TXD, RXD) work and are what the developer uses. Different makers label TXD and RXD differently. If nothing arrives, swap the two wires; at 3.3 V the wrong way round does no harm.
- **Check the link:** type `rfunit` on the display unit's serial console. It shows whether the RF unit is connected, the bytes received and bad frames, and a diagnosis. `rfunit swap` exchanges the display's RX and TX pins for a test, without saving the change. See [Troubleshooting](troubleshooting.md#rf-unit-not-connected).

## CC1101 433 MHz receiver

The CC1101 is optional. It is only needed for 433 MHz tyre sensors and can be fitted to the RF unit, the repeater or both.

- Use a **433 MHz** CC1101 module. They are also sold for 315 MHz and 868 MHz, and the antenna and filter on the board must match the band.
- The CC1101 is a **3.3 V part**. Never connect it to 5 V.
- Wire it as in the [RF unit pinout](#rf-unit). Only GDO0 is used, as the "frame received" interrupt.
- Choose the radios with `radio ble|433|both` (the RF unit follows the display's setting) and `rpt radio ...` for the repeater. You can also use the menu or the setup wizard.

> [!NOTE]
> No 433 MHz sensor decoder exists yet. The receiver works and shows the raw frames in hex. A decoder will be written once a real sensor has been captured and its layout checked. See [Known TPMS sensors](sensors.md#433-mhz-sensors).

## Antennas and placement

- **BLE tyre sensors are weak transmitters** and wheels are made of steel. Mount the RF unit low and central in the cabin, away from metal panels. Mount the repeater where it can see the trailer's wheels. A board with an external antenna helps a lot.
- **Repeater to display:** ESP-NOW runs on Wi-Fi channel 1 at 2.4 GHz. The signal has to get from the caravan, through the tow vehicle's body, to the dash. If the repeater keeps dropping out, move it towards the front of the caravan or use an external antenna.
- **Signal reports:** `sensors` and the tyre close-up show the RSSI (signal strength) of each sensor. There is an alarm for a weak signal (default −90 dBm).

## Power

> [!WARNING]
> **Electrical noise and voltage spikes on a vehicle's supply are the most likely cause of resets, a corrupted RS485 link or damaged boards.**

A vehicle's "12 V" system typically:
- runs at about 14.4 V while the engine is running;
- can drop to 6–8 V while the engine cranks;
- carries short spikes far above its normal voltage when a large load switches off;
- carries noise from the alternator, inverters, fridge compressors and pumps.

None of the WheelStat boards is designed to take this directly.

**Until the WheelStat power supply is available:**

- Feed each unit from a **good-quality, automotive-rated 12 V to 5 V DC-DC converter** that has reverse-polarity protection, transient (load-dump) protection and input filtering.
- **Don't use a cheap cigarette-lighter USB adapter.** Many have no filtering and pass spikes straight through.
- Take power from a **fused** circuit. If you want the system on only with the ignition, use a switched circuit.
- Keep supply wiring away from the RS485 cable. Connect the RS485 ground between the RF unit and the display unit, and use **one common ground point** for both units.
- Add a capacitor (for example 470 µF) across the 5 V input of each board if you see resets when loads switch on.
- In the caravan, run the repeater from the caravan's 12 V house battery through a similar converter. It draws much less than one amp.
- If you power the display through its USB-C port, keep the cable short and use a good one. Thin cables drop voltage when the backlight and the radio draw current together.

**WheelStat power supply:** a dedicated supply board is in development. It is meant to take the vehicle's 12 V directly, filter and protect it, and feed the display unit and the RF unit. This section will be updated when it is ready.

## Test bench setup

On the bench, all units can run from a PC's USB ports:

1. Flash the [emulator](../wheelstat_emulator) to a spare ESP32. It appears as a SYTPMS / "BR" BLE sensor whose pressure and temperature sweep over a 3-minute cycle, triggering alarms on the way. To emulate more tyres, flash more boards with different `SENSOR_ID` values.
2. Connect the RF unit to the display unit over RS485, and power the repeater from any USB port.
3. Open the display unit's serial console at 115 200 baud.
