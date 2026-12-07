# Flashing

How to build the WheelStat sketches and upload them to each unit, using either the Arduino IDE or the command line. If your hardware matches the standard build exactly, you can instead [flash a prebuilt release](#flashing-a-prebuilt-release-no-compiling) without installing anything to compile.

- [Flashing a prebuilt release (no compiling)](#flashing-a-prebuilt-release-no-compiling)
- [1. Install the toolchain](#1-install-the-toolchain)
- [2. Install the libraries](#2-install-the-libraries)
- [3. Get the code](#3-get-the-code)
- [4. Board settings](#board-settings)
- [5. Upload](#5-upload)
- [6. Check each unit](#6-check-each-unit)
- [Build options](#build-options)
- [Command-line builds (arduino-cli)](#command-line-builds-arduino-cli)

> [!IMPORTANT]
> **Flash all units from the same version of the code.** The display unit, RF unit and repeater share a protocol version (currently **v6**) and ignore packets from a different version. After an update, re-flash all three.

## Flashing a prebuilt release (no compiling)

Each [GitHub release](https://github.com/ddcustoms/WheelStat/releases) has ready-built firmware files for the standard hardware. You flash them with a web page or with Espressif's `esptool`, without the Arduino IDE or any libraries.

> [!WARNING]
> **Prebuilt firmware only works if your hardware matches the documentation exactly.** The board type, flash size, pins and build options are fixed when the firmware is built, and you can't change them afterwards. Before flashing, check that:
> - the display unit is a **Waveshare ESP32-S3-Touch-LCD-5B**;
> - the RF unit and the repeater are **ESP32 dev boards (ESP32-WROOM-32, 4 MB flash)**;
> - the RS485 module and the CC1101 are wired to **exactly the pins in the [Hardware guide](hardware.md)**.
>
> If anything differs, build from source with your changes instead (steps 1 to 5 below). This includes another board, a XIAO ESP32-C3, or other pins. Firmware that doesn't match its hardware may start up and still not work: for example, the display unit can't reach the RF unit, the CC1101 isn't found, or the screen stays dark.

### Which file

Each unit has two files. The **full** image is a complete install. The **app** image only replaces the program.

| File | Unit | Board | Flash at |
|---|---|---|---|
| `wheelstat-<version>-display-s3-full.bin` | Display unit | Waveshare ESP32-S3-Touch-LCD-5B | `0x0` |
| `wheelstat-<version>-display-s3-app.bin` | Display unit | Waveshare ESP32-S3-Touch-LCD-5B | `0x10000` |
| `wheelstat-<version>-rfunit-esp32-full.bin` | RF unit | ESP32 dev board | `0x0` |
| `wheelstat-<version>-rfunit-esp32-app.bin` | RF unit | ESP32 dev board | `0x10000` |
| `wheelstat-<version>-repeater-esp32-full.bin` | Repeater | ESP32 dev board | `0x0` |
| `wheelstat-<version>-repeater-esp32-app.bin` | Repeater | ESP32 dev board | `0x10000` |
| `wheelstat-<version>-display-esp32-full.bin` | Display unit without a screen (serial console and web page; own BLE radio and optional CC1101) | ESP32 dev board | `0x0` |
| `wheelstat-<version>-display-esp32-app.bin` | Same | ESP32 dev board | `0x10000` |

- **Full image, at `0x0`:** for a new board, or a board that ran something else. It contains the bootloader, the partition table and the program. **It erases all saved WheelStat settings**: sensors, names, wheel positions, alarm limits, radio choices and pairing.
- **App image, at `0x10000`:** for updating a unit that already runs WheelStat. **It keeps the saved settings.**

The prebuilt firmware includes 433 MHz support and, on the display unit, the [web page](web.md).
- 433 MHz stays off until you choose it under the radio settings.
- The web page starts switched off on the touchscreen display unit. On the version without a screen it starts switched on. The emulator is not included, because each emulator board needs its own `SENSOR_ID`. Build it from source.

`SHA256SUMS.txt` in the release lists a checksum for each file. To check a download in PowerShell, run `Get-FileHash <file> -Algorithm SHA256` and compare the result with that list.

### Put the board in download mode

Connect the board by USB. Most boards enter download mode by themselves. If flashing can't connect:
- **ESP32 dev boards:** hold **BOOT** while flashing starts, and release it once writing begins.
- **Waveshare S3:** hold **BOOT**, tap **RESET**, then release **BOOT**. The COM port number may change.

### Option A: in the browser

This needs Chrome or Edge on a computer, because Firefox and Safari don't support Web Serial.

1. Open Espressif's web flasher, [espressif.github.io/esptool-js](https://espressif.github.io/esptool-js/).
2. Set **Baudrate** to 921600, or to 115200 if flashing fails. Click **Connect** and pick the board's port.
3. Under **Flash Address**, enter `0x0` for a full image or `0x10000` for an app image. Then choose the `.bin` file.
4. Click **Program** and wait until it finishes.
5. Press **RESET**, or unplug the board and plug it back in.

### Option B: esptool on the command line

Install `esptool` with `pip install esptool` (Python 3), or download `esptool.exe` from [Espressif's esptool releases](https://github.com/espressif/esptool/releases). The Arduino IDE also has a copy in `%LOCALAPPDATA%\Arduino15\packages\esp32\tools\esptool_py\`. In the commands below, replace `COM5` with your board's port and `<version>` with the release's version, for example `v0.1.0`.

Full image (new board, erases the settings):

```powershell
esptool --port COM5 --baud 921600 write-flash 0x0 wheelstat-<version>-display-s3-full.bin
```

App image (update, keeps the settings):

```powershell
esptool --port COM5 --baud 921600 write-flash 0x10000 wheelstat-<version>-display-s3-app.bin
```

esptool finds the chip type by itself. Versions before 5 spell the command `write_flash`.

### After flashing

- Flash **every** unit from the same release: the display unit, the RF unit and the repeater must use the same protocol version.
- Then [check each unit](#6-check-each-unit). To watch the serial console without the IDE, use any serial terminal at 115 200 baud. For example, the Arduino IDE's Serial Monitor or PuTTY.

## 1. Install the toolchain

1. Install the [Arduino IDE 2.x](https://www.arduino.cc/en/software).
2. Open **Tools → Board → Boards Manager**, search for **esp32**, and install **esp32 by Espressif Systems**, version **3.x**.
   - WheelStat is developed on core 3.3.x (ESP-IDF 5.x).
   - Core 2.x is supported in the code, but the touchscreen needs 3.x.

## 2. Install the libraries

Open **Tools → Manage Libraries** and install:

| Library | Version | Needed by |
|---|---|---|
| **RadioLib** (Jan Gromes) | 8.x (tested 8.0.0; 6.x and 7.x are supported in the code but not compiled) | All units, for the CC1101. Not needed if you [build without 433 MHz](#build-without-433-mhz). |
| **lvgl** | **8.4.0**: must be 8.x, **not 9.x** | Display unit (touchscreen) |
| **ESP32_Display_Panel** (Espressif) | 2.0.0 | Display unit (touchscreen) |
| **ESP32_IO_Expander** (Espressif) | 2.0.0 | Display unit (touchscreen) |
| **esp-lib-utils** (Espressif) | 0.2.3 | Display unit (touchscreen) |

BLE, Wi-Fi, ESP-NOW and Preferences come with the ESP32 core.

Note the following:
- **Use the config files in the sketch folder.** The display unit's LVGL and panel configuration files are already in `wheelstat_scanner/` (`lv_conf.h`, `esp_panel_board_supported_conf.h`, `esp_panel_drivers_conf.h`, `esp_utils_conf.h`). Core 3.x picks them up from there, so don't copy them into the library folders. Remove any `lv_conf.h` you may have placed in your `Arduino/libraries` folder for another project: it would be used instead.
- **Plain ESP32 builds don't need the touchscreen libraries.** They are only compiled when building for the ESP32-S3.

## 3. Get the code

```powershell
git clone https://github.com/ddcustoms/WheelStat.git
```

You can also download the ZIP of the `main` branch from GitHub. Open each sketch's `.ino` file in the Arduino IDE. The other files in the folder open as tabs.

## Board settings

Choose the board and settings under **Tools** before uploading. These settings matter: the sketches with BLE and Wi-Fi are too large for the default partition.

### Display unit: `wheelstat_scanner` on the Waveshare ESP32-S3-Touch-LCD-5B

| Setting | Value |
|---|---|
| Board | **ESP32S3 Dev Module** |
| USB CDC On Boot | **Enabled** (the serial console uses the S3's native USB) |
| Flash Size | **16MB (128Mb)** |
| Partition Scheme | **16M Flash (3MB APP/9.9MB FATFS)** |
| PSRAM | **OPI PSRAM** |
| Upload Speed | 921600 (lower it if uploads fail) |

### RF unit and repeater: `wheelstat_rfunit` / `wheelstat_repeater`

| Setting | ESP32 dev board (WROOM-32) | XIAO ESP32-C3 *(not yet tested)* |
|---|---|---|
| Board | **ESP32 Dev Module** | **XIAO_ESP32C3** |
| Partition Scheme | **Huge APP (3MB No OTA/1MB SPIFFS)** | **Huge APP** |
| USB CDC On Boot | - | Enabled |

### Emulator: `wheelstat_emulator`

| Setting | Value |
|---|---|
| Board | **ESP32 Dev Module** |
| Partition Scheme | Huge APP (3MB No OTA/1MB SPIFFS) |

Before uploading, set `SENSOR_ID` near the top of the sketch. Give each emulator board a different value: each one gets its own MAC address (`ac:15:85:00:00:11` for ID 1, `…:12` for ID 2, and so on) and its own point in the pressure cycle.

### Display unit on a plain ESP32 (no screen)

For development, `wheelstat_scanner` also builds for an **ESP32 Dev Module** with **Huge APP**. In this build:
- the touchscreen is left out automatically;
- the board receives with its own BLE radio and an optional CC1101, instead of an RF unit;
- you control it from the serial console.

## 5. Upload

1. Connect the board by USB and choose its port under **Tools → Port**.
2. Click **Upload**. The first build of the display unit compiles LVGL and can take 10 minutes or more. Later builds are much faster.
3. If the upload can't connect:
   - **ESP32 dev boards:** hold **BOOT** while the upload starts, and release it when "Connecting..." changes to "Writing".
   - **Waveshare S3:** hold **BOOT**, tap **RESET**, release **BOOT**, then upload. Press **RESET** after the upload finishes. The COM port number may change between the bootloader and the running sketch.

Suggested order: **RF unit → repeater → display unit**. Each unit can then report the others as soon as the display starts.

### Settings survive re-flashing

Sensors, names, positions, alarm limits, radio choices and pairing are kept in flash, in the Preferences namespace `wheelstat`. A normal upload keeps them.

To start from scratch, you have two options:
- set **Tools → Erase All Flash Before Sketch Upload → Enabled** for one upload;
- or, on the display unit, run `clear` (removes the sensors), `limit default` (resets the limits) and `wizard` (opens the setup wizard).

## 6. Check each unit

Open **Tools → Serial Monitor** at **115 200 baud**, with line ending **Newline**.

| Unit | What to check |
|---|---|
| RF unit | Type `status`: it shows its radios and whether the display unit is polling it. Once connected, what it prints is also shown on the display unit's console, as `[RF unit] ...`. |
| Repeater | It prints its **Repeater MAC**. `status` shows the sensors it hears. |
| Display unit | `rfunit` should say the RF unit is **connected**. `repeater scan` lists repeaters in range, and `radio` shows the radios on the RF unit. On the touchscreen, the header status box shows the same. |

Next, follow the [Operating guide](operation.md#first-start-the-setup-wizard) for first-time setup.

## Build options

| Option | Where | Effect |
|---|---|---|
| `WS_ENABLE_433 0` | Uncomment `// #define WS_ENABLE_433 0` at the top of the sketch, or pass `-DWS_ENABLE_433=0` | Build without RadioLib: no 433 MHz support |
| `WS_ENABLE_WEB 0` | `-DWS_ENABLE_WEB=0` | Display unit: build without the [web page](web.md) (it is built in by default and switched on or off at run time) |
| `WS_ENABLE_GUI 0/1` | `-DWS_ENABLE_GUI=…` | Forces the touchscreen off or on. The default is on only for the ESP32-S3. |
| `WS_ENABLE_LINK 0/1` | `-DWS_ENABLE_LINK=…` | Display unit: 1 = receive through the RF unit over RS485 (the default on the ESP32-S3), 0 = use the board's own radios |
| `WS_LINK_RX/TX/DE` | Before `#include "wheelstat_link.h"` | Override the RS485 pins |
| `WS_CC1101_SCK/MISO/MOSI/CS/GDO0` | Before `#include "wheelstat_433.h"` | Override the CC1101 pins |

### Build without 433 MHz

If you only use BLE sensors and don't want to install RadioLib, uncomment this line near the top of each sketch:

```cpp
#define WS_ENABLE_433 0   // uncomment to build without RadioLib (433 MHz support disabled)
```

## Command-line builds (arduino-cli)

[`arduino-cli`](https://arduino.github.io/arduino-cli/) builds the same sketches without the IDE. The Arduino IDE 2.x ships a copy at `C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe`, and it can share the IDE's settings with `--config-file "$env:USERPROFILE\.arduinoIDE\arduino-cli.yaml"`.

Install the core and libraries:

```powershell
arduino-cli core install esp32:esp32
arduino-cli lib install RadioLib "lvgl@8.4.0" "ESP32_Display_Panel@2.0.0" "ESP32_IO_Expander@2.0.0" "esp-lib-utils@0.2.3"
```

Board IDs (FQBN):

| Sketch | FQBN |
|---|---|
| `wheelstat_scanner` (Waveshare 5B) | `esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,CDCOnBoot=cdc` |
| `wheelstat_rfunit`, `wheelstat_repeater`, `wheelstat_emulator`, or `wheelstat_scanner` on a plain ESP32 | `esp32:esp32:esp32:PartitionScheme=huge_app` |

Compile and upload, keeping the build output outside the repository:

```powershell
arduino-cli compile --fqbn "esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,CDCOnBoot=cdc" --build-path "$env:TEMP\wheelstat-build\scanner-s3" wheelstat_scanner
```

```powershell
arduino-cli upload -p COM5 --fqbn "esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,CDCOnBoot=cdc" --build-path "$env:TEMP\wheelstat-build\scanner-s3" wheelstat_scanner
```

Replace `COM5` with your board's port (`arduino-cli board list`).

To build without RadioLib, add this to `compile`:

```powershell
--build-property "compiler.cpp.extra_flags=-DWS_ENABLE_433=0"
```

Typical sizes:

| Build | Flash used | RAM used |
|---|---|---|
| Display unit on the S3 | about 1.5 MB (48 %) | 32 % |
| Display unit on a plain ESP32 | about 1.7 MB (54 %) | 22 % |
