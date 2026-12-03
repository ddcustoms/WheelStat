# Troubleshooting

Start with the display unit's serial console (115 200 baud, Newline). These commands show most problems:
- `rfunit`
- `repeater`
- `radio`
- `sensors`
- `alarms`

- [Units reset, or the screen glitches](#units-reset-or-the-screen-glitches)
- [RF unit not connected](#rf-unit-not-connected)
- [Repeater not heard](#repeater-not-heard)
- [A sensor isn't found by scan](#a-sensor-isnt-found-by-scan)
- [A sensor is found but shows no readings](#a-sensor-is-found-but-shows-no-readings)
- [Readings go amber (stale) or "sensor lost"](#readings-go-amber-stale-or-sensor-lost)
- [Build and upload problems](#build-and-upload-problems)

## Units reset, or the screen glitches

The most likely cause is **the power supply**. See [Power](hardware.md#power).

- Do the resets happen when the engine starts, or when a large load switches on (fridge, inverter, winch, lights)? Then the supply is dipping or noisy. Use a protected, filtered automotive converter, and add a capacitor across the board's 5 V input.
- Check that the RF unit and the display unit share a single ground point.
- Try the unit on a bench USB supply. If the problem goes away, the fault is in the vehicle supply.

A dedicated WheelStat power supply is in development to fix this properly.

## RF unit not connected

The header status flashes "RF unit not connected", or `rfunit` says not connected.

1. **Check that the RF unit is running.** Open its own USB console and type `status`. It reports whether it receives polls from the display.
2. **Run `rfunit` on the display.** It shows the bytes received, the number of its own polls heard back, the bad frames, and a diagnosis:
   - **Nothing received at all:** check A ↔ 485_A, B ↔ 485_B, GND ↔ GND, and the module's power (3.3 V).
   - **Wrong TXD / RXD labels:** on automatic-direction modules the labels are often wrong. Swap the TXD and RXD wires at the RF unit.
   - **Display's pins:** `rfunit swap` swaps the display's RX/TX pins as a test (not saved). It is only needed if the display unit is not a standard Waveshare 5B.
3. **Bad frames** usually mean the line is terminated or the module's levels are wrong:
   - turn Waveshare switch SW2 **off**;
   - remove the 120 Ω resistor (`121`) on the RS485 module;
   - power the module from 3.3 V.
4. **Re-flash both units from the same version** of the code. Units with different protocol versions ignore each other.

## Repeater not heard

1. **Power and version:** the repeater must be powered and flashed with the same version of the code as the display.
2. **Pairing:** `repeater scan` (or Menu → Repeater → Search) should list it. If it is listed, pair it with `repeater add <idx>`. If it isn't listed, check its USB console: it prints its MAC and `status`.
3. **Mode:** check the repeater mode. **Off** ignores the repeater completely.
4. **Range:** ESP-NOW has to pass through the caravan body and the tow vehicle. Move the repeater forward, use a board with an external antenna, and check its signal in Menu → Repeater.
5. **On mode:** the fault appears after 15 s of silence. If the repeater isn't always present, use **Auto** mode instead.

## A sensor isn't found by scan

- **Wake the sensor.** Most sensors transmit only when pressurised or moving, and then only every few seconds to a minute. Fit it to a tyre, or let some air in and out, and scan for longer: `scan 30`.
- **Radio:** make sure the radio that sensor uses is enabled: `radio ble`, `radio 433` or `radio both`.
- **Filter:** turn the TPMS filter off (`filter off`) and scan again. If the sensor now appears, its type isn't recognised yet. Note its MAC and see [Helping add a sensor](sensors.md#helping-add-a-sensor). Turn the filter back on afterwards.
- **Distance:** bring the sensor close to the RF unit for the first scan.

## A sensor is found but shows no readings

Its family is probably only **Recognised**, not decoded. Check [Known TPMS sensors](sensors.md). `sensors` shows its raw data (`raw=…`). Captures of that data help add support.

For a 433 MHz sensor, no decoder exists yet.

## Readings go amber (stale) or "sensor lost"

- **Amber** means the sensor hasn't been heard for 30 s. Many sensors transmit less often when the vehicle is parked. They usually come back once the vehicle moves.
- **"Sensor lost"** is raised after the `lost` limit (default 180 s). If it happens while driving:
  - look at the sensor's signal strength in `sensors` or the close-up, and improve the RF unit's or repeater's placement or antenna;
  - check the sensor's battery.
- **Readings through the repeater** are timed from when the sensor transmitted. If the repeater link drops, they go stale on purpose, so the screen never shows an old value as current.

## Build and upload problems

| Symptom | Fix |
|---|---|
| "Sketch too big" | Choose the partition scheme given in [Board settings](flashing.md#board-settings) (Huge APP, or the 16M 3MB APP scheme on the S3) |
| LVGL errors, or `lv_conf.h` not found | Use **lvgl 8.4**, not 9.x, with **esp32 core 3.x**. Remove any `lv_conf.h` from your `Arduino/libraries` folder. |
| `RadioLib.h` not found | Install RadioLib, or [build without 433 MHz](flashing.md#build-without-433-mhz) |
| No serial output from the Waveshare board | Set **USB CDC On Boot: Enabled** and re-flash |
| Upload can't connect | Hold **BOOT** (and, on the S3, tap **RESET**) while the upload starts. Lower the upload speed. |
| Very slow first build | Normal: LVGL takes 10 minutes or more the first time |
