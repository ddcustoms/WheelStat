# WheelStat

DIY tyre-pressure monitor for a 4WD plus caravan (10 tyres: 4 + 4 + a spare each). Arduino IDE sketches for ESP32 boards. There is no build system in this folder; code is compiled in the Arduino IDE. Claude Code can edit, review and host-test the code, but cannot flash or run it on hardware.

## Layout (each folder is one Arduino sketch; the .ino name must match the folder name)

- `wheelstat_scanner/` - display unit (target: Waveshare ESP32-S3-Touch-LCD-5; developed so far on a plain ESP32). Listens on BLE and/or 433 MHz (CC1101), decodes, runs alarms, takes serial commands, listens to the repeater over ESP-NOW. A touchscreen UI (LVGL) comes later.
- `wheelstat_repeater/` - caravan unit (plain ESP32 or ESP32-C3 with external antenna). Listens on BLE and/or 433 MHz (CC1101), forwards raw sensor payloads over ESP-NOW, sends a heartbeat every 5 s.
- `wheelstat_rfunit/` - the display unit's own receiver (2026-12-03): a separate ESP32 (plain ESP32 for now; a small board with an external antenna, e.g. XIAO ESP32-C3, later) with BLE + CC1101, wired to the Waveshare's onboard RS485. Needed because the Waveshare board has no free GPIOs for a CC1101 (its DI0/DI1/DO0/DO1 terminals are opto-isolated); it also keeps BLE off the S3 so its radio serves Wi-Fi and ESP-NOW. Same scanning code as the repeater (`wheelstat_relay.h`), different transport (`wheelstat_link.h`).
- Web page on the display unit (merged into `main` 2026-12-03 at the user's request): `wheelstat_scanner/wheelstat_web.h` (Wi-Fi AP + server), `wheelstat_web_page.h` (the page) and `wheelstat_load.h` (load monitor). Built in unless `-DWS_ENABLE_WEB=0` (then the sketch's empty stubs are used); switched on/off at run time. The display unit hosts it; the RF unit stays radio-only. All sketch output goes through `Con`.
- Branches: only `main` (everything: touchscreen + web page). `main-gui` and `main-wh` were merged into `main` on 2026-12-03 and deleted on 2026-12-07 (locally and on GitHub); older notes below still name them as where work started.
- User documentation (2026-12-03): `README.md`, `CONTRIBUTING.md` and `docs/` (hardware, bom, flashing, sensors, operation, troubleshooting, web). Update them when pins, commands, board settings, defaults or supported sensors change. The power-supply warning stays until the user's dedicated supply is finished.
- `wheelstat_emulator/` - fake BLE TPMS sensor (ac:15:85 MAC, sweeps pressure and temperature over a 3 minute cycle) for testing the other two.
- Shared headers are copied into each sketch folder that needs them, so keep the copies identical: `wheelstat_filter.h`, `wheelstat_proto.h` and `wheelstat_433.h` (scanner + repeater + rfunit), `wheelstat_relay.h` (repeater + rfunit), `wheelstat_link.h` (scanner + rfunit). `wheelstat_decoders.h` is scanner only.
- Compile check without the IDE: `arduino-cli` ships with the Arduino IDE at `C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe`; use `--config-file %USERPROFILE%\.arduinoIDE\arduino-cli.yaml --fqbn esp32:esp32:esp32:PartitionScheme=huge_app` (BLE + Wi-Fi is ~1.6 MB, too big for the default partition; same in the IDE: Tools > Partition Scheme > Huge APP) and a `--build-path` outside the project. Add `--build-property "compiler.cpp.extra_flags=-DWS_ENABLE_433=0"` to build without RadioLib. The first build takes 10+ minutes. There is no host C++ compiler.
- Git: https://github.com/ddcustoms/WheelStat (private, GPL-3.0). Working copy: `C:\Users\Rober\OneDrive\Documents\GitHub\WheelStat` (since 2026-12-02; `Documents\Projects\WheelStat\r3` is the older pre-git folder). `git` is not on PATH: use GitHub Desktop's bundled git, `%LOCALAPPDATA%\GitHubDesktop\app-<version>\resources\app\git\cmd\git.exe` (the version folder changes when Desktop updates). Pushes authenticate through the GitHub CLI (`C:\Program Files\GitHub CLI\gh.exe`, signed in as ddcustoms), registered as the github.com credential helper in the global git config. Ask before pushing.

## Design rules to keep

- Repeater and RF unit forward RAW payloads; all decoding, alarms and UI live on the display unit.
- Local scanning never depends on the repeater: in-car sensors are always read directly (by the RF unit when `WS_ENABLE_LINK` is 1, which counts as LOCAL). Repeater data only updates a sensor if newer than what the display unit already has.
- BLE callbacks (and ESP-NOW / radio callbacks) must stay short: copy data under `portENTER_CRITICAL(&mux)` and decode in `loop()`.
- Sensors are identified by a key string: a lowercase MAC for BLE (`aa:bb:cc:dd:ee:ff`); 433 MHz sensors use `433:<profile index>:<id hex>`. The profile index is in saved keys and in `WsRf433Pkt`, so `RF433_PROFILES` is append-only and must match on both units. `TpmsFamily` values are saved as numbers: append only (before `FAM_COUNT`).
- Decoders are per sensor family (`decodeTPMS(family, bytes, len, out)` in `wheelstat_decoders.h`). The SYTPMS/"BR" family (ac:15:85) is implemented and verified by the user. Sysgration/TP630 (80..87:ea:ca) is implemented from a byte table the user supplied (2026-12-02), cross-checked with the Theengs Decoder, but not yet verified on a real sensor. LyTPMS (`FAM_LYTPMS`, company ID 0x00AC) is implemented from community docs (julianjc84/TPMS PROTOCOL.md, bkbilly/tpms_ble); the user checked one frame against a gauge. The other families are stubs that return false. Do not invent byte layouts for them.
- Alarm limits use NAN for "disabled" and are persisted in flash; all pressures in psi.
- Must compile on arduino-esp32 core 2.x and 3.x (user is on 3.3.12, ESP-IDF 5.x): ESP-NOW receive callback and some BLE types differ, handled with `ESP_ARDUINO_VERSION` checks.
- Settings live in the Preferences namespace `"wheelstat"` (renamed from `"tpms"`, so old saved settings are not picked up).

## Current status

Done:
- BLE scan, family filter (`wheelstat_filter.h`), per-family decoder dispatch, serial UI (scan/list/add/addmac/remove/sensors/monitor/filter/limit/alarms/ack/repeater ...).
- Alarms: high/low pressure, pressure loss (psi/min), high temperature, low battery, low signal, sensor flag, sensor lost (repeats every 60 s until `ack`; mute cleared when valid data returns). Serial lines are prefixed with path and radio: `[LOCAL BLE]`, `[LOCAL 433]`, `[RPT BLE]`, `[RPT 433]`.
- ESP-NOW repeater link: heartbeat with role and name, `repeater scan|add|mac|unpair|auto|on|off`, sensor limit 12.
- Alarm logic was host-tested with small Arduino stand-ins; nothing has been compiled for or run on the ESP32 boards.
- Project renamed to WheelStat (files, folders, protocol macros `WS_*`, packet structs `Ws*`, magic bytes 'W','S').
- Protocol v4 (`wheelstat_proto.h`) is used by both sketches: `family` in `WsSensorPkt`, `radioMode` + `WS_FLAG_RF433_OK` in the heartbeat, `WS_PKT_RF433` frames, 32-bit `ageMs` (v4).
- Freshness (user requirement: a shown value must be provably recent, within a few minutes): the display unit's `lastSeen` is when the sensor itself was heard (repeater `ageMs` subtracted), never when a packet arrived. The repeater re-sends each sensor's latest reading every 10 s (`RESEND_MS`) with its true age while it is under 5 min old, so a lost ESP-NOW broadcast is covered; 433 IDs are only re-sent after 2+ frames (one-offs are noise); new data goes before re-sends under the 433 cap, round-robin. The display unit ignores repeater copies within `RPT_DUP_MS` (500 ms) of what it has, and drops packets older than its own uptime. Lost alarm (`limit lost`, default 180 s) and STALE (30 s) in `sensors` are based on `lastSeen`.
- Wheel position (2026-12-02, for the touchscreen layout): `pos <idx> 1L..4R|spare|none`. Axle 1 is the front; values are saved as numbers: 0 none, 1 spare, 2 + (axle-1)*2 + (right?1:0). A name still at its default ("S3", or the long name of the old position) follows the position, e.g. "Axle 1 Right". Saved as a 5th field: `key|name|family|vehicle|pos;`.
- Alarm acknowledge (2026-12-02): `ack [idx [high|low|loss|temp|batt|signal|flag|lost]]` acknowledges any active alarm, not only "sensor lost". Per sensor there is an `acked` mask, cleared bit by bit when an alarm clears, so a new alarm needs a new ack. Each sensor also keeps `alarmAt[8]` and `alarmText[8][48]` (the latest detail of each active alarm) for the display; `alarms` prints them.
- Sensor naming: `name <idx> <name>` (max 24 chars, no `|` `;`) and `assign <idx> car|trailer|none` ('caravan' = trailer), saved as `key|name|family|vehicle;` (older saves without vehicle still load). `Vehicle` enum is saved as a number: append only. `sensors` groups by vehicle; serial lines use `sensorTitle()` ("Car Axle 1 Right").
- 433 MHz support (CC1101 via RadioLib), written 2026-12-01:
  - `wheelstat_433.h`: `WS_ENABLE_433` switch, `RF433_PROFILES` table (one PLACEHOLDER template profile, `FAM_RF433_A`), key helpers, default pins per target (the ESP32-S3 pins are placeholders: check the Waveshare board for free GPIOs), a FreeRTOS task woken by the GDO0 interrupt, `radio` mode helpers and `rf433PrintStatus()`. The CC1101 listens on one profile at a time (`radio profile <idx>`); CRC filtering is off.
  - Both units: `radio [ble|433|both]` and `radio profile <idx>`, saved as `radio` / `rfprof` in flash (default BLE only). BLE is initialised even when off so it can be switched on without a reboot.
  - Repeater (rewritten): BLE table + 433 table (dedupe by profile + ID bytes, 1.5 s per sensor, max 5 433-packets/s overall against noise), serial `radio|status|verbose|help`.
  - Display unit: local 433 frames and all repeater packets go through a POD receive queue (`RxItem`, `rxPushLocked`/`rxPop`) and are handled in `loop()` by `ingestRx()`, which feeds `noteFound()` and the sensor table. Local BLE still writes from its callback. `scan` runs BLE in 1 s slices and drains the queue between them; the list has one row per key and path, with Radio/Via columns. `addmac` takes BLE MACs or 433 keys (`validKey()`, `familyFromKey()`). `repeater` status shows the repeater's radios.
  - `TPMSReading.batteryV` defaults to NAN (no battery reading); `describe()` and the low-battery alarm cope with it.
- Sysgration/TP630 decoder (`decodeSysgration`): an 18-byte frame (company ID `00 01`, then a position byte 0x80..0x87, then `EA CA`, then a 3-byte ID). The fields are:
  - pressure: uint32 LE, in Pa
  - temperature: int32 LE, in 0.01 C
  - battery: a percentage byte
  - alarm: bit 0 of the last byte

  There is no checksum, so frames are rejected when a fixed byte or a value is out of range. Battery % goes in `TPMSReading.batteryPct` (NAN when the sensor does not send it). The low-battery alarm uses a fixed `LOW_BATT_PCT` of 20 % with 5 % hysteresis, so the saved `Limits` struct is unchanged; `limit batt off` turns it off as well.

- Web UI (rebuilt 2026-12-03 as a copy of the touchscreen UI, merged into `main` the same day; tested in a browser against a fake unit, not yet run on hardware):
  - `web [on|off|pass <pw>]`, saved as `web` / `webpass`. When `web` was never saved: on without a touchscreen, off with one (`webBegin(!haveScreen)`). Also switched from the touchscreen (Menu > Display > "Web page (Wi-Fi)": switch, network/password/phones, Password button with an LVGL keyboard; asks before turning off with phones connected) and from the page (Turn off). The snapshot carries `webAvail`, `webOn`, `webClients`, `webPass` (the password is shown on the touchscreen only, never in the JSON). Password 8-60 characters (`WS_WEB_PASS_MAX`: "web pass <60>" must fit `WS_GUI_CMD_LEN`). Access point SSID `WS_WEB_SSID` "WheelStat", WPA2, default password `tpms1234` (the user asked for "tpms", but WPA2 needs 8+ characters), channel = `WS_NOW_CHANNEL` so ESP-NOW keeps working, max 2 phones, http://192.168.4.1/. Runs alongside the touchscreen on the S3, or alone on a plain ESP32 (own BLE, `WS_ENABLE_LINK 0`).
  - Core `WebServer` library (no extra libraries) in a task pinned to core 0; `loop()` stays on core 1. The web task never touches sensors/settings. It gets the same `GuiSnapshot` / `GuiLog` as the touchscreen (`guiPublish` ends with `webSubmit` / `webSubmitLog`, copied under a mutex) and streams them as chunked JSON.
  - Hooks in the sketch: `webBegin(defaultOn)` in setup, `webService(webRunCommand)` in loop, `webTakeCommand` in `guiService` (taps), `webHandleCommand` in `handleCommand` (`web`, `load`), `webNoteRxQueue` in `serviceRx`, `webRunning()` (wizard text, monitoring auto-start).
  - Endpoints: `GET /` page, `GET /api/s` snapshot (short keys: see `webHandleStatus`; the page reads the same names), `GET /api/log`, `GET /api/load`, `POST /api/q` (tap: queued command, no reply), `POST /api/cmd` (Console tab: one-slot bridge, `loop()` runs `handleCommand()` with `Con` capturing output for that task only, 70 s timeout; the server answers nothing else meanwhile).
  - Page (`wheelstat_web_page.h`, one PROGMEM string, plain JS, text via textContent): header, tiles (landscape as on the screen; portrait drives up the screen), alarm bar, close-up pop-up with Acknowledge, menus (Display incl. Wi-Fi/Load/About, RF unit, Repeater, Sensors, Limits, Log, Console), scan, wheel picture, setup wizard. Polls `/api/s` every second; "No connection" in the status box after 4 s without an answer. No alarm sound. When a touchscreen screen changes, make the same change to the page.
  - Load monitor: `load`, `load reset`, `load save`. An esp_timer samples every second: CPU % per core (idle run-time counters, core 3.x only), free heap / largest block, stack high-water marks (loop, web, rf433); plus rx queue peak/drops, slowest web request, web command wait, phones connected. Worst values are saved in flash (`loadpk`) every 10 min when worse, hourly otherwise.
  - No PIN on settings changes: anyone with the Wi-Fi password can change limits.

- Touchscreen UI (started 2026-12-02 on `main-gui`; `main-gui` became `main` on 2026-12-03 after the user's hardware test), for the Waveshare ESP32-S3-Touch-LCD-5B (1024x600, landscape):
  - Libraries: lvgl 8.4.0, ESP32_Display_Panel 2.0.0, ESP32_IO_Expander 2.0.0, esp-lib-utils 0.2.3. These were installed with arduino-cli.
  - Files in `wheelstat_scanner/`, all on `main-gui`:
    - `wheelstat_gui_cfg.h`: the `WS_ENABLE_GUI` switch. It is 1 only when `CONFIG_IDF_TARGET_ESP32S3`, so a plain ESP32 build needs no LVGL.
    - `wheelstat_gui.h`: the UI.
    - `lvgl_v8_port.h` and `lvgl_v8_port.cpp`: copied from the library's lvgl_v8 simple_port example. The `.cpp` is wrapped in `#if WS_ENABLE_GUI`.
    - `lv_conf.h`: montserrat 14/16/20/24/28/48 only, no perf monitor.
    - `esp_panel_board_supported_conf.h`: `BOARD_WAVESHARE_ESP32_S3_TOUCH_LCD_5_B` is enabled.
    - `esp_panel_drivers_conf.h` and `esp_utils_conf.h`: unchanged copies.
  - S3 build: `--fqbn "esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB"`, build path `...\wheelstat-build\scanner-s3`.
  - Threading: `loop()` calls `guiService()`.
    - Every 500 ms it publishes a plain-data `GuiSnapshot` (`guiPublish` -> `guiSubmit`, under a FreeRTOS mutex).
    - It runs touch commands taken from a queue (`guiTakeCommand` -> `handleCommand`), one per `loop()` pass.
    - An `lv_timer` (250 ms) in the LVGL port task copies the snapshot and updates the widgets.
    - The UI never touches `sensors` or the settings.
  - Layout: an overhead view with the vehicles driving left.
    - Top row = right side, bottom row = left side.
    - Columns: car axles front to rear, then car spare (centred), then caravan axles, caravan spare, then tyres with no position or no vehicle.
    - Tile width scales; `GUI_MAX_COLS` = 6 at 1024 px (minimum 150 px tiles).
    - More columns than that go on pages (< > in the header). A vehicle is kept on one page when it fits.
  - Colours: light grey background, black = OK, amber = stale (not heard for `STALE_MS`, or never decoded), red = alarm. An alarm tile also gets a thick red border and a pink fill.
  - Alarm bar along the bottom: shows the newest unacknowledged alarm in full. With no new alarms it shows "All tyres OK" or "N acknowledged, still active".
  - Tapping the bar (2026-12-04, user request) opens the active alarm list (`alOpen` in `wheelstat_gui.h`, `alOpen` on the web page): every active alarm of tyres not set aside, newest first, scrolling, max 40 rows. Tapping an unacknowledged row sends `ack <idx> <alarm>` and marks it pending (shown acknowledged straight away, up to 5 s for the snapshot to confirm). "Acknowledge all" sends plain `ack` (also acknowledges the unit fault). Rebuilt only when the set of key+alarm changes, so the scroll position is kept; ages and states update in place.
  - Close-up window (tap a tile, or opens itself on a new unacknowledged alarm, switching page if needed):
    - Shows pressure (psi and bar), temperature, battery, RSSI, last heard and path, sensor family and key.
    - Shows every active alarm with its detail and when it was raised.
    - Closed with Close. It does not cover the alarm bar.
  - With a screen fitted, monitoring starts at power-up when sensors are saved.
  - Menus, wizard, log (2026-12-03, `main-gui`):
    - `wheelstat_gui_menu.h` (included by `wheelstat_gui.h`): Menu overlay with tabs Display / RF unit / Repeater / Sensors / Limits / Log; scan results; wheel picture (`asOpen`); setup wizard (`wzOpen`). On/off settings are `lv_switch` (green when on), choices are one-checked `lv_btnmatrix` segments. A control keeps the user's choice for `GUI_HOLD_MS` (repeater settings `GUI_HOLD_RPT_MS`, its heartbeat is 5 s) before following the snapshot again.
    - Every touch action is a serial command through a 12-slot queue (`guiSendCommand`, 72 chars). The snapshot grew: settings, limits + defaults, RF unit / repeater state, heard repeaters (`GuiRpt.slot` = `repeater add` index), last scan (`GuiFound`, one row per key, TPMS first, max 30, `foundSeq`), `note` (toast text from `guiNote()`).
    - New commands: `place <key> car|trailer|none [pos]` (adds if needed, sets vehicle + position, moves a sensor already on that wheel to not placed, starts monitoring), `vehicle [bike|car|car+trailer] [axles] [spare|nospare]` (saved `vtype`/`taxles`/`spares`; `VT_*` in `wheelstat_gui.h`, append only), `wizard`, `log [clear]`, `ack status`, `remove <key>`.
    - Centre positions for bikes: `POS_CENTER` 10.. (1C = Front, 2C = Rear); `POS_MAX` is now 13. A bike uses `VEH_CAR`; `vehicleName()` says "Bike".
    - Wizard opens on the first snapshot while `vehType` is `VT_NONE`: vehicle (trailer axles, spares) -> repeater yes/no + pair -> radios -> save (sends `vehicle`, `repeater auto|off`, `radio`, `filter on`, optional `limit default`, `monitor on`, `rpt radio`) -> "scan now?". Skip saves only the vehicle type.
    - Alarm pop-up: red banner with the newest alarm (48 pt), Acknowledge button, closes by itself when the tyre has no alarms left (only if it showed one).
    - Header status: `serviceStatus()` raises a unit fault ("RF unit not connected" after 8 s, or "Repeater not heard" when mode ON or it was heard since start-up). It flashes red until tapped (`ack status`; plain `ack` also acknowledges it). Tapping a non-flashing status opens the matching menu tab.
    - Alarm log: `GuiLog` ring of 40 in RAM (lost at restart), raised / acknowledged / cleared times per alarm, unit faults with bit 0 and key "". Handed to the UI with `guiSubmitLog` only when `seq` changes.
  - Tested on hardware by the user (2026-12-03): menus, wizard, wheel picture, alarm banner, status flash and alarm log all work.
  - Trailer switch (2026-12-04, user request: unhitching must not need re-configuring; the repeater is only for trailers; not yet run on hardware):
    - `trailer [on|off]`, saved as `trailer` (default on); only accepted while `vehType` is `VT_CAR_TRAILER`. `vehicle car+trailer` from another type turns it on.
    - `trailerActive()` = `VT_NONE` (never set up, e.g. serial only: unchanged behaviour) or car+trailer with the trailer on. `sensorParked()` = a `VEH_TRAILER` sensor while it is not active: kept with name and wheel, still receives data, but no alarms (`serviceAlarms` skips it and drops any it has, `processFresh` skips `evalAlarms` and printing), no tile (`GuiTyre.parked`, JSON `pk`), "(trailer off)" in the sensor lists.
    - `applyTrailerState()` (after `trailer`/`vehicle` and at start-up) sets `rptAllowed`, clears the trailer's alarms when it goes off, and sets `trailerSinceMs` when it comes on (lost grace like `monitorStartMs`). `rptAllowed` false makes `repeaterState()` RS_DISABLED and the ESP-NOW handler ignore the paired repeater, so "Repeater not heard" is never a fault without a trailer. `rptMode` and the pairing are not changed.
    - Header switch (`uiTrailerBox`, shown only for car+trailer; web: `#trl`): on at once, off asks first. Header x positions were shifted to make room; the page label is now "1 / 2".
    - Wizard: for car or bike, step 2 says no repeater is needed and Save sends no `repeater` command.
  - Night dimming (2026-12-04, user request: too bright at night; not yet run on hardware): the 5B backlight is CH422G EXIO2, on/off only (no PWM), so `uiDimApply` puts a black, non-clickable veil on `lv_layer_sys()` with opacity 1 - p^(1/2.2) (about the light output of a p % backlight). Header button "Dim" (green while on; x 664-724, status box narrowed to 732-1016, page buttons 496-656), Menu > Display > Screen dimming (80/60/40/25 %, choosing one dims at once). `dim [on|off|<10-90>]`, saved as `dim` / `dimpct` (default off, 60 %). Snapshot `dimOn` / `dimPct`; not on the web page (phones have their own brightness).

- RF unit over RS485 (2026-12-03, on `main-gui`):
  - Waveshare 5B facts from its schematic (V1.2): one USB-C, the S3's native USB (GPIO19/20), so the IDE needs USB CDC On Boot: Enabled for Serial. RS485 is an SP3485 with automatic direction: RO -> GPIO43, DI <- GPIO44 (swapped vs UART0 defaults), terminals 485_A / 485_B, 120R switch SW2. CAN (TJA1051) is GPIO15/16. CH422G EXIO1 TP_RST, EXIO2 backlight, EXIO3 LCD_RST, EXIO4 SD_CS, EXIO0/EXIO5 = isolated inputs DI0/DI1 (there is no USB_SEL on this board).
  - `wheelstat_link.h`: frames `A5 5A type len payload crc16` (CCITT-FALSE), 115200 baud, `Serial1`, pins per target (S3 43/44 no DE; classic ESP32 RX16 TX17 DE25; XIAO C3 D7/D6/D1). The display polls every 50 ms (`WsLinkPoll`: ack seq + its saved radio mode and 433 profile); the RF unit answers each poll with one DATA frame of `[len][packet]` entries (proto packets), repeated until acked. So nothing is lost on the wire, and the RF unit always follows the display's `radio` settings.
  - Freshness over the link: packets are only queued while the display is polling; time spent in the queue or in a repeated frame is added to `ageMs`.
  - Protocol v5: `WsHeartbeat.rfProfile`, `WS_ROLE_RFUNIT`. Repeater and display must both be rebuilt (v4 units ignore v5 packets).
  - Repeater split (same behaviour): `wheelstat_relay.h` holds tables, callbacks, forwarding, heartbeat, `radio|status|verbose|help`; the sketch supplies `RELAY` (name, role, heartbeat interval, re-send on/off), `relaySend()` and `relayPrintLink()`. The RF unit has re-sends off (the link repeats frames itself) and a 1 s heartbeat.
  - Display (`WS_ENABLE_LINK`, default 1 on ESP32-S3): no own BLE init and no CC1101; `startLink()` runs `linkTask`, which turns packets into `RxItem`s with `VIA_LOCAL` via `pktToRxItem()` (shared with the ESP-NOW handler). `rfunit` command, `radio` shows the RF unit, the GUI status shows "RF unit not connected".
  - TPMS filter: `filter on|off` exists on the repeater and RF unit too (`relayFilter`, saved as `filter`; heartbeat flag `WS_FLAG_FILTER_OFF`). The display's `filter` setting travels in every poll (`WsLinkPoll.filter`), so `filter off` on the display makes the RF unit forward every BLE device, including ones without manufacturer data (sent with `len` 0: listed by `scan`, never decoded). Meant only for finding a sensor: it keeps the link busy.
  - The RF unit has no console of its own in the product (only the RS485 link; its USB is for flashing and bench tests). Treat it as a dedicated module of the display.
- Remote console + protocol v6 (2026-12-03, `main-gui`):
  - v6: `WsSensorPkt.name[16]` (advertised BLE name, so `scan` shows names through the RF unit / repeater), `WS_PKT_TEXT` (`WsTextPkt`: cmdId, flags `WS_TEXT_END`, up to 100 chars) and `WS_PKT_CMD` (`WsCmdPkt`: cmdId + up to 120 chars). All three units must be rebuilt (v5 units ignore v6 packets).
  - Display `rf <command>` runs any RF unit command (`radio`, `radio profile`, `filter`, `status`, `verbose`, `restart`, `help`): the command rides in every poll (`WsLinkPoll.cmdId` + text after the struct) until the answer's END text arrives. `rpt <command>` sends a `WsCmdPkt` by ESP-NOW unicast to the paired repeater (re-sent up to 3 times if nothing comes back); the repeater answers by unicast to the sender. `remoteCommand()` blocks until END or 4 s without output, draining the receive queue meanwhile. `radio` (no args) and `rfunit` on the display also fetch the RF unit's own `radio` / `status` output.
  - Relay core (`wheelstat_relay.h`): `relayCon` (a `Print`) tees output to Serial and, during a remote command (`conTag`), to `WsTextPkt`s via `relaySend`, ending with an END packet. `RelayConfig.forwardLog`: the RF unit also sends what it prints by itself (shown on the display as `[RF unit] ...`); the repeater does not (it would be broadcast). Commands arrive through `relayQueueCommand()` (any task) and run in `loop()` (`relayServiceRemote`). Each cmdId runs once; the display starts its ids at a random value, and the RF unit forgets the last id when the display has been absent.
  - Relay core also: tracking table 48 devices, a forward task (20 ms) instead of forwarding from `loop()`, filter off forwards devices without manufacturer data and keeps the last advertised name.
  - RS485 termination: the Waveshare's automatic-direction circuit drives only the 0 bits and relies on bias resistors for 1s, so a 120R load may make 1s unreadable. Start with no termination (Waveshare SW2 off, no 120R on the module); `rfunit` shows bad-frame counts.

  - RS485 receive fix (2026-12-03, verified on hardware: all three units talk): GPIO43 is UART0's TX pin and the ESP-IDF 5.x UART driver only routes its input to UART1, leaving UART0 driving it high. `wsLinkClaimRxPin()` makes the RX pin a plain GPIO input after `begin()`. The user's RF unit module is a TTL485 V2 (automatic direction, no DE/RE; its TXD/RXD labels needed swapping). Display `rfunit` shows bytes received / own polls heard back and a diagnosis; `rfunit swap` exchanges RX/TX for a test (not saved).

Not verified yet:
- Remote console (`rf` / `rpt`) and v6 names: the link works on hardware; `rf` / `rpt` output not confirmed by the user yet.
- Nothing has run on hardware. User has RadioLib 8.0.0; 8.x uses `begin(ConfigFSK_t)` (Hz/bps integers) and `setIrqAction`, 6.x/7.x the float `begin()` and `setPacketReceivedAction` (switched on `RADIOLIB_VERSION_MAJOR` in `wheelstat_433.h`). Only the 8.x branch has been compiled.
- LyTPMS decoder (`decodeLyTpms`) handles the sensors used with the "LYTPMS" app. Frames are 17 bytes and start with `ac 00`; the payload `p` follows.
  - Pressure: `p[1]` plus bit 8 in `p[6]`, times 0.03144 bar, gauge. The user checked it: `3f` read 1.98 bar against a 2.0 bar gauge.
  - Temperature: `p[2]` − 55. It read 26 °C with 22 °C ambient, which is not confirmed yet.
  - Battery: `p[4..5]` in mV, big-endian (tentative). Another source reads `p[0]` as the battery instead.
  - Status: `p[3]` is mapped to the falling/rising flags only. It is not mapped to the alarm flag, because 0x03 was seen on a healthy tyre.
  - Family detection: the filter now checks the company ID before the UUID, because LyTPMS and Sysgration both advertise UUID 0xFBB0. A sensor saved as Sysgration still decodes LyTPMS frames, because the dispatcher tries both decoders.
- Sysgration pressure is decoded as gauge pressure. That is unverified: Theengs only gives Pa (divided by 100000 for bar). A sensor off the tyre should read about 0 psi if the value is gauge, or about 14.7 psi if it is absolute. The user's example, `E3 6D 00 00`, is 28131 Pa, which is 4.1 psi.
- Unknown on purpose: which 433 sensor the user will use. Do not guess its protocol; frames are forwarded raw and shown in hex so the layout can be worked out. Then fill in the profile and `decodeRf433A()` (which must validate the sensor's checksum, since noise produces junk frames and junk IDs).

## Next steps

- Wire a CC1101 to the RF unit and check `radio` there reports "listening".
- Identify the 433 sensor (SDR + rtl_433), set its profile, write the decoder.

## Conventions

- Plain Arduino C++, two-space indent, comments explain why.
- After changing a shared header, copy it to every sketch folder that has a copy.
- Verify what you can on the host (brace balance, struct size `static_assert`s, small stub-based tests of pure logic) and say clearly what was not compiled for the ESP32.
