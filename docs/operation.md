# Operating guide

How to set up WheelStat and use it day to day, on the touchscreen or the serial console.

- [First start: the setup wizard](#first-start-the-setup-wizard)
- [The main screen](#the-main-screen)
- [Alarms](#alarms)
- [The menu](#the-menu)
- [Adding and placing sensors](#adding-and-placing-sensors)
- [The caravan repeater](#the-caravan-repeater)
- [Alarm limits](#alarm-limits)
- [Alarm log](#alarm-log)
- [Serial console](#serial-console)
- [Command reference](#command-reference)

## First start: the setup wizard

The wizard opens by itself on the first power-up, and on every power-up until a vehicle type has been saved. You can open it again at any time from **Menu → Display → Setup wizard**, or with the serial command `wizard`.

| Step | What you choose |
|---|---|
| 1. Vehicle | **Bike**, **Car** or **Car + trailer**. For a trailer, also choose its number of axles (1–3). Choose whether there are spare tyres. |
| 2. Repeater | Car + trailer only: **No** or **Yes**. With Yes, tap **Search**, then **Pair** next to your repeater ("Caravan"). The repeater must be powered. For a car or a bike this step only says that no repeater is needed. |
| 3. Radios | BLE, 433 MHz or Both, for the car (RF unit) and for the repeater (car + trailer only) |
| 4. Save | A summary of your choices. **Reset alarm limits** puts every limit back to its default. Leave it off to keep limits you have already set. |
| 5. Scan | **Yes, scan now** starts a sensor scan. **Not now** finishes the wizard. |

**Save** also:
- turns the TPMS filter on;
- for car + trailer, sets the repeater to Auto (or Off if you chose No). For a car or a bike, the repeater setting and its pairing are left as they are, ready for when a trailer is set up again;
- starts monitoring if any sensors are saved.

**Skip** saves only the vehicle type, so the wizard doesn't open again.

## The main screen

The vehicles are drawn **from above, driving to the left**:
- the top row of tiles is the **right-hand side** and the bottom row is the **left-hand side**;
- the columns run from the car's front axle to the rear, then the car's spare, then the trailer's axles and the trailer's spare;
- sensors that have no position yet come last.

Each tile shows the tyre's name, pressure and temperature. The tile colour shows its state:

| Tile | Meaning |
|---|---|
| Black text | Reading OK and recent |
| **Amber** | Stale: not heard for 30 seconds, or never decoded |
| **Red border, pink fill** | Alarm |

Tap a tile to open the **close-up**, which shows:
- pressure in psi and bar;
- temperature, battery and signal strength (RSSI);
- when the sensor was last heard, and by which path (RF unit or repeater);
- the sensor family and its key;
- every active alarm.

**Header** (top of the screen):

| Item | What it does |
|---|---|
| **Menu** | Opens the [menu](#the-menu) |
| **Trailer** switch | Shown only when the vehicle is set to car + trailer. See [Trailer on and off](#trailer-on-and-off). |
| **‹ 1 / 2 ›** | Shown when there are more tyres than fit on one screen: switches pages |
| **Dim** | Night setting: dims the whole screen to 60 % brightness (turns green while dimmed). Tap again for full brightness. The level is set in **Menu > Display > Screen dimming**. Saved, so it stays dimmed after a restart. |
| **Status box** | Shows whether the RF unit and the repeater are connected. Tap it to open the matching menu tab. **It flashes red** when the RF unit is not connected (after 8 s) or the repeater is lost. Tap it once to acknowledge, and the flashing stops. |

"Repeater not heard" counts as a fault only when the repeater mode is **On**, or when the repeater has been heard since power-up. A car-only setup with the repeater on Auto never flashes for a repeater that isn't there.

### Trailer on and off

With the vehicle set to **car + trailer**, the header has a **Trailer** switch. Use it when you unhitch and hitch the trailer, so you don't have to set anything up again.

- **Trailer off:** the switch asks first, because it stops the trailer's alarms. Then:
  - the trailer's sensors are kept, with their names and wheels, but their tiles are hidden and they raise no alarms (so unhitching doesn't set off "sensor lost");
  - any trailer alarm that was showing is cleared;
  - the repeater is not used, and "Repeater not heard" is not a fault.
- **Trailer on:** one tap brings everything back as it was. Each trailer tyre then has the full "sensor lost" time (180 s by default) to be heard again before it raises an alarm.

The choice is saved, so it is the same after a restart. From the serial console use `trailer on` or `trailer off`, and on the web page use the same switch in its header.

When the vehicle is set to **car** or **bike**, the trailer's sensors are kept in the same way and the repeater is not used at all: it is only for a trailer. Its pairing and mode are kept. Setting the vehicle back to **car + trailer** (with the setup wizard or `vehicle car+trailer`) turns the trailer on again.

### Dimming at night

The Waveshare board can only switch its backlight fully on or off; it has no brightness control. So **Dim** darkens the picture instead: a dark veil over everything, menus and pop-ups included, that lets through about as much light as the backlight at that percentage would. Taps work as normal through it, and alarms still show in red.

**Menu > Display > Screen dimming** chooses the dimmed brightness: 80, 60 (default), 40 or 25 %. Choosing one dims the screen straight away, so you can see the result. From the serial console: `dim on`, `dim off`, or `dim 30` for any level from 10 to 90 %. The web page is not dimmed: use the phone's own brightness.

## Alarms

| Alarm | Raised when | Default limit |
|---|---|---|
| High pressure | Pressure above the limit | 45 psi |
| Low pressure | Pressure below the limit | 28 psi |
| Pressure loss | Pressure falls faster than the limit. Measured over 20–60 seconds, so a slow leak is caught before the low-pressure limit is reached. | 3 psi/min |
| High temperature | Temperature above the limit | 70 °C |
| Low battery | Sensor battery below the limit | 2.5 V (20 % for sensors that report %) |
| Weak signal | Smoothed signal strength below the limit | −90 dBm |
| Sensor alarm | The sensor sets its own alarm flag | - |
| Sensor lost | Nothing heard from the sensor for longer than the limit | 180 s |

Alarms have a small hysteresis: they clear only once the value is back past the limit by a margin (0.5 psi, 2 °C, 0.1 V, 3 dB). This stops an alarm flickering on and off at the limit.

**When an alarm is raised:**

- The **close-up pops up** with a large red banner. The banner names the alarm, the tyre, the value and how long ago it started. If needed, the screen switches to the page that tyre is on.
- The **alarm bar** along the bottom shows the newest unacknowledged alarm, and how many more there are.
- The tyre's tile turns red.

**The alarm list:** tap the alarm bar to open a list of every active alarm, newest first. Each row shows the tyre, the alarm, the value and how long ago it started. Scroll it if it is long. Alarms not yet acknowledged are red with **Tap to acknowledge**: tap the row to acknowledge that one alarm. **Acknowledge all** acknowledges every alarm at once, including a flashing RF unit or repeater fault. Alarms already acknowledged stay in the list (in black, marked **Acknowledged**) until they clear. **Close** returns to the tyres.

**Acknowledging:** tap a row in the alarm list, **Acknowledge all**, or **Acknowledge** in the pop-up (which acknowledges every alarm of that tyre). An acknowledged alarm stays on the tile while it is still active, but stops demanding attention. If the same alarm clears and comes back, it needs a new acknowledgement. Until it is acknowledged, a "sensor lost" alarm repeats every 60 seconds.

**When the tyre returns to normal:**
- the pop-up closes by itself;
- the alarm leaves the alarm bar;
- the tile goes back to normal.

The alarm stays in the [alarm log](#alarm-log).

## The menu

Tap **Menu** in the header. On/off settings are slide switches (green = on), and choices are segmented buttons. A change takes effect straight away and is saved.

| Tab | Contents |
|---|---|
| **Display** | Monitoring on/off. Vehicle type and whether the trailer is on, with **Setup wizard**. Number of sensors, with **Remove all** (asks first). **Web page (Wi-Fi)** on/off, with the network name, password and phones connected, and **Password** to change it (see [Web page](web.md)). **Screen dimming** level (see [Dimming at night](#dimming-at-night)). About. |
| **RF unit** | Connection status. Radios: **BLE / 433 MHz / Both**. TPMS filter on/off. **Scan**. |
| **Repeater** | Status (name, signal, uptime, sensors it hears). Mode: **Off / Auto / On**. Pairing: **Search**, a list of repeaters in range with **Pair** buttons, and **Unpair**. The repeater's radios and its TPMS filter, which can only be changed while the repeater is paired and connected. |
| **Sensors** | **Scan**, and the list of saved sensors. Tap a sensor to move it to another wheel or remove it. |
| **Limits** | Each alarm limit with **−** and **+** buttons and an on/off switch. A change is sent about a second after the last tap. Switching a limit on sets it back to its default. |
| **Log** | The [alarm log](#alarm-log), newest first, with **Clear** |

**The TPMS filter:** with the filter **on** (normal), only devices that look like tyre sensors are listed and forwarded. Turn it **off** only to find a sensor WheelStat doesn't recognise: every BLE device nearby is then listed, which keeps the RS485 link and the radio busy. Turn it back on afterwards.

## Adding and placing sensors

1. **Wake the sensors up.** Tap **Scan** (in the wizard, Menu → RF unit, or Menu → Sensors). Sensors usually only transmit when pressurised or moving, so fit them to the tyres or shake them during the 10-second scan.
2. **Read the results.** Tyre sensors are listed first, strongest signal first. Each row shows:
   - the sensor family;
   - how it was heard: **LOCAL** (RF unit), **RPT** (repeater) or both;
   - the radio and the signal strength.

   Sensors you already have are tagged **In use**. New ones are tagged **NEW**.
3. **Tap a sensor.** A picture of your vehicle opens, seen from above with the front to the left.
   - **Green:** the wheel this sensor is on now.
   - **Amber:** a wheel that already has another sensor (its name is shown).
   - **Dark:** a free wheel.
4. **Tap the wheel** the sensor is fitted to. The sensor is added if it's new, put on that wheel and named after it (for example "Axle 1 Right"), and monitoring starts. If another sensor was on that wheel, it is moved to "not placed".

The picture also has these buttons:
- **Not on a wheel:** keeps the sensor but removes its position.
- **Remove sensor:** asks first, then removes it.
- **Cancel.**

Axle 1 is always the front axle. A bike has **Front** and **Rear** (1C and 2C).

## The caravan repeater

**Pairing:** power the repeater, then use **Menu → Repeater → Search** and tap **Pair**. From the serial console, use `repeater scan` then `repeater add <idx>`. Pairing is saved.

**Modes:**

| Mode | Behaviour |
|---|---|
| **Auto** (default after the wizard) | Uses the paired repeater whenever it is heard. No fault if it isn't there. |
| **On** | Expects the repeater. "Repeater not heard" is a fault (flashing status) if it is silent for 15 s. |
| **Off** | Ignores the repeater: car-only operation |

Whatever the mode, the repeater is only used while there is a trailer: the vehicle is set to car + trailer and the **Trailer** switch is on. Otherwise it is ignored and never counts as a fault (see [Trailer on and off](#trailer-on-and-off)).

**How readings are used:**
- The car's sensors are always read directly by the RF unit, never only through the repeater.
- A reading that arrives through the repeater is used only if it is newer than what the display already has.
- Every reading is timed from when the sensor itself transmitted. So a value relayed late is shown with its true age, and it turns stale if it is old.

## Alarm limits

Set the limits in **Menu → Limits**, or with `limit <name> <value|off>`. `limit` on its own lists them, and `limit default` resets them all.

| Name | Unit | Default |
|---|---|---|
| `high` | psi | 45 |
| `low` | psi | 28 |
| `loss` | psi per minute | 3 |
| `temp` | °C | 70 |
| `batt` | V | 2.5 |
| `signal` | dBm | −90 |
| `lost` | seconds without data | 180 |

Set limits to suit your tyres: the defaults are only a starting point. A caravan often runs different pressures from the tow vehicle, but the limits apply to all tyres.

## Alarm log

**Menu → Log** lists every alarm and unit fault since the last restart, newest first. For each entry it shows the tyre and alarm, the detail, and the times it was raised, acknowledged and cleared. Alarms that are still active are shown in red.

The log keeps the last 40 entries in memory and is **cleared at restart**. It is also available on the serial console with `log`. `log clear` empties it.

## Serial console

Every unit has a USB serial console: **115 200 baud, line ending Newline**. The display unit's console can do everything the touchscreen does. Each touch action is sent as one of the commands below, so the screen and the console always agree.

The display unit can also run commands on the other units:
- `rf <command>` runs a command on the **RF unit** and prints its answer, for example `rf status`;
- `rpt <command>` runs a command on the **paired repeater** over ESP-NOW, for example `rpt status`.

Monitoring output is prefixed with where the reading came from: `[LOCAL BLE]`, `[LOCAL 433]`, `[RPT BLE]` or `[RPT 433]`.

## Command reference

### Display unit

| Command | Description |
|---|---|
| `help` | List the commands |
| **Sensors** | |
| `scan [sec]` | Listen on all radios and the repeater (default 5 s) and list what was heard |
| `list` | Show the results of the last scan |
| `add <idx> [name]` | Add a device from the scan list |
| `addmac <key> [name]` | Add by key: a BLE MAC (`aa:bb:cc:dd:ee:ff`) or a 433 key (`433:0:a1b2c3d4`) |
| `place <key> car\|trailer\|none [pos]` | Add the sensor if needed and put it on a wheel in one go (what tapping a wheel sends) |
| `name <idx> <name>` | Name a tyre (max 24 characters) |
| `assign <idx> car\|trailer\|none` | Put a tyre on the car or the trailer (`caravan` = trailer) |
| `pos <idx> 1L..4R\|1C\|2C\|spare\|none` | Set the wheel position: axle (1 = front) and side, centre (bike), or spare |
| `remove <idx\|key>` | Remove a sensor |
| `clear` | Remove all sensors |
| `sensors` | Show saved sensors with their latest readings (raw data for undecoded sensors) |
| `save` | Save sensors to flash (done automatically on changes) |
| **Vehicle and setup** | |
| `vehicle [bike\|car\|car+trailer [axles] [spare\|nospare]]` | Show or set the vehicle type (used for the wheel picture). Car or bike sets the trailer's tyres aside and stops using the repeater. |
| `trailer [on\|off]` | Car + trailer only: the trailer is hitched or not (saved). Off keeps its tyres but doesn't show or check them, and doesn't use the repeater. |
| `dim [on\|off\|<10-90>]` | Touchscreen only: dims the screen at night (saved). A number sets the dimmed brightness in % and dims. |
| `wizard` | Open the setup wizard on the screen |
| **Monitoring and alarms** | |
| `monitor on\|off` | Start or stop monitoring (starts at power-up when a screen is fitted and sensors are saved) |
| `alarms` | List active alarms with details |
| `ack [idx [alarm]]` | Acknowledge all alarms, one sensor's, or one alarm (`high low loss temp batt signal flag lost`) |
| `ack status` | Acknowledge the flashing RF unit / repeater fault |
| `limit [name] [value\|off]` | Show or set alarm limits; `limit default` resets them |
| `log [clear]` | Show or clear the alarm log |
| **Web page** | See [Web page](web.md) |
| `web` | Show whether the web page is on, the Wi-Fi network and password, and the phones connected |
| `web on\|off` | Start or stop the Wi-Fi network and web page (saved) |
| `web pass <password>` | Set the Wi-Fi password (8 to 60 characters, no spaces; saved) |
| `load [reset\|save]` | Show how busy the display unit is (CPU, memory, worst cases) |
| **Radios** | |
| `radio` | Show the radio mode and receiver status (also asks the RF unit) |
| `radio ble\|433\|both` | Choose the radios the RF unit listens on (saved) |
| `radio profile <idx>` | Choose the 433 MHz profile |
| `filter on\|off` | TPMS filter (off = list every BLE device, for finding unknown sensors) |
| **RF unit** | |
| `rfunit` | RS485 link status, bytes and bad frames, with a diagnosis |
| `rfunit swap` | Swap the RS485 RX/TX pins for a wiring test (not saved) |
| `rf <command>` | Run a command on the RF unit |
| **Repeater** | |
| `repeater` | Repeater status |
| `repeater auto\|on\|off` | Repeater mode |
| `repeater scan` | List WheelStat repeaters in range |
| `repeater add <idx>` / `repeater mac <mac>` | Pair from the list, or by MAC |
| `repeater unpair` | Forget the paired repeater |
| `rpt <command>` | Run a command on the repeater |

### RF unit and repeater

Type these on the unit's own USB console, or from the display unit with `rf …` / `rpt …`.

| Command | Description |
|---|---|
| `radio` | Radio mode and 433 MHz receiver status |
| `radio ble\|433\|both` | Choose the radios (saved). The RF unit always follows the display unit's setting. |
| `radio profile <idx>` | Choose the 433 MHz profile |
| `filter [on\|off]` | TPMS filter |
| `status` | Link or forwarding counters, and the sensors heard recently |
| `verbose on\|off` | Print every forwarded packet |
| `restart` | Restart the unit |
| `help` | List the commands |

### Emulator

| Command | Description |
|---|---|
| `status` | Current simulated values |
| `auto` | Back to the automatic 3-minute sweep |
| `p <psi>` | Hold a fixed pressure |
| `t <°C>` | Hold a fixed temperature |
| `lowbatt on\|off` | Simulate a low battery |
| `alarm on\|off` | Force the sensor's alarm flag |
