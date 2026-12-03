# Web variant (branch `main-wh`)

The `main-wh` branch is the same code as `main`, plus a web page. The display unit runs its own Wi-Fi network, and a phone or tablet shows the same screens as the touchscreen: the tyre view, alarm pop-ups, menus, scan, wheel picture, setup wizard and alarm log. Everything that can be set on the touchscreen can be set on the page.

You can use it in two ways:

| Build | Display | Sensors are heard by |
|---|---|---|
| Waveshare ESP32-S3-Touch-LCD-5B (as on `main`) | Touchscreen **and** web page, both live at once | the RF unit over RS485, and the repeater |
| Plain ESP32 board, no screen | Web page only | the display unit's own BLE (and a CC1101 if fitted), and the repeater |

The plain ESP32 build is a cheap display unit for testing, or for a vehicle where a phone mounted on the dash is enough.

> [!NOTE]
> The web page has not yet been tested on hardware. The touchscreen version on `main` has.

## Getting the code

```powershell
git clone --branch main-wh https://github.com/ddcustoms/WheelStat.git
```

The branch adds three files to `wheelstat_scanner/`:
- `wheelstat_web.h`: the Wi-Fi access point, web server and commands;
- `wheelstat_web_page.h`: the page itself;
- `wheelstat_load.h`: the load monitor.

The sketch builds the web page in when `wheelstat_web.h` is present, so nothing else differs from `main`.

## Flashing

Flash as described in [Flashing](flashing.md). No extra libraries are needed: the web server is the `WebServer` library that comes with the ESP32 core.

For a plain ESP32 board, choose **Tools > Partition Scheme > Huge APP (3MB No OTA/1MB SPIFFS)**. BLE and Wi-Fi together do not fit the default partition.

## Connecting

1. Power up the display unit.
2. On the phone or tablet, join the Wi-Fi network **WheelStat**. The default password is `tpms1234`.
3. Open **http://192.168.4.1/** in the browser.

Up to two phones can be connected at once. The network has no internet connection, so some phones ask whether to stay connected: choose yes.

Change the password from **Menu > Display > Wi-Fi > Change password**, or with the serial command `web pass <new password>`. It must be 8 to 63 characters with no spaces. Connected phones must then join again with the new password.

> [!IMPORTANT]
> Anyone who knows the Wi-Fi password can change alarm limits and sensors. Change the default password.

## Using the page

The page works like the touchscreen, so the [Operating guide](operation.md) applies. The differences:

- **Portrait or landscape.** In landscape the tyres are laid out as on the touchscreen. In portrait the vehicle drives up the screen: the front axle is at the top, and the left tyres are on the left.
- **Menu > Display** also has **Wi-Fi** (network, password, phones connected), **Load** (how busy the display unit is) and **About**.
- **Menu > Console** runs any serial command and shows its output. A long command, such as `scan 60`, holds the page until it finishes.
- **Lost connection.** When the page stops hearing from the display unit, it says so at the top and keeps trying. Old readings are not shown as current: each tile shows how long ago its sensor was heard, and turns amber when the reading is stale.

The page asks the display unit for new data every second. It makes no sound. A phone that locks its screen or puts the browser to sleep stops updating the page and so stops showing alarms: keep the screen on while driving.

## Serial commands added on `main-wh`

| Command | What it does |
|---|---|
| `web` | Shows whether the page is on, the network name, password and address, and how many phones are connected |
| `web on` / `web off` | Starts or stops the Wi-Fi network and the page (saved; on by default) |
| `web pass <password>` | Sets the Wi-Fi password (saved) |
| `load` | Shows CPU use per core, free memory, task stack margins, receive-queue peaks and the slowest web request |
| `load reset` | Clears the saved worst-case values |
| `load save` | Saves the worst-case values now (they are also saved every 10 minutes when they get worse) |

## How it works

The Wi-Fi network uses the same channel as the repeater's ESP-NOW link, so the repeater keeps working while phones are connected.

The web server runs in its own task on the second core, so the page still answers while the display unit is scanning. The page receives the same data the touchscreen gets, twice a second, from the main loop. Taps on the page are sent back as the same serial commands the touchscreen uses, and the main loop runs them. So the page, the touchscreen and the serial console always agree.

## Keeping `main-wh` up to date

Changes are made on `main` first. Then `main` is merged into `main-wh`:

```powershell
git checkout main-wh
git merge main
```

Because `main-wh` only adds files, this merge normally has no conflicts.
