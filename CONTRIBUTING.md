# Contributing to WheelStat

Thanks for your interest. Bug reports, sensor captures and code improvements are all welcome.

## Reporting a problem

Please open an issue with:

- which unit is affected (display unit, RF unit or repeater), its board, and the branch or commit you built from;
- the ESP32 core version and the library versions (see [Flashing](docs/flashing.md#2-install-the-libraries));
- what you expected and what happened;
- the serial output of the relevant commands, for example `rfunit`, `repeater`, `radio`, `sensors` or `alarms`;
- how each unit is powered. Many odd faults turn out to be power problems: see [Power](docs/hardware.md#power).

## Adding support for a sensor

Captures of unsupported sensors are the most useful contribution. Follow [Helping add a sensor](docs/sensors.md#helping-add-a-sensor), and include:

- the brand and model, and where you bought it;
- the MAC address prefix (the first three bytes), or for 433 MHz the frequency and what rtl_433 reports;
- several raw frames (`raw=…`), each with the gauge pressure and the temperature at the time.

**We don't guess byte layouts.** A decoder is only added once its layout has been checked against real readings. A layout taken from published reverse-engineering must be cited in the code and in [Known TPMS sensors](docs/sensors.md#sources). 433 MHz decoders must check the sensor's own checksum.

## Code changes

- **Toolchain:** plain Arduino C++ for the ESP32, with two-space indents. Comments explain *why*, not what.
- **Shared headers:** these are copied into each sketch that uses them. After changing one, copy it to every folder that has it, and keep the copies identical:

  | Header | Sketches |
  |---|---|
  | `wheelstat_proto.h`, `wheelstat_filter.h`, `wheelstat_433.h` | scanner, rfunit, repeater |
  | `wheelstat_relay.h` | rfunit, repeater |
  | `wheelstat_link.h` | scanner, rfunit |

- **Values saved as numbers are append-only.** These are saved in flash or sent between units, so never reorder or remove their entries, only add at the end:
  - `TpmsFamily`
  - `Vehicle`
  - `GuiVehType`
  - wheel positions
  - `RF433_PROFILES`
- **Protocol changes:** changing a packet in `wheelstat_proto.h` means a new protocol version. All units must then be re-flashed together, so say so in the pull request.
- **Callbacks stay short.** BLE, ESP-NOW and radio callbacks only copy data under a lock. Decoding happens in `loop()`.
- **Raw forwarding.** The RF unit and the repeater forward raw data; decoding, alarms and the user interface belong on the display unit.
- **Compile every affected sketch** before opening a pull request: the ESP32-S3 build for the display unit, and the plain ESP32 build for the others. Say what you tested on real hardware.

## Licence

By contributing, you agree that your contributions are licensed under the [GNU GPL v3.0](LICENSE), the same licence as the project.
