# Known TPMS sensors

WheelStat reads aftermarket tyre-pressure sensors that broadcast their readings openly, over Bluetooth Low Energy (BLE) or 433 MHz. It never connects or pairs with a sensor. It just listens to what the sensor broadcasts, so a sensor can be used with WheelStat and with its own phone app at the same time.

> [!IMPORTANT]
> Only buy sensors marked **Supported** below if you want the system to work out of the box. A **Recognised** sensor shows up in a scan, but its readings can't be decoded yet.

## Support levels

| Level | Meaning |
|---|---|
| **Supported, verified** | Decoded and confirmed on real sensors |
| **Supported** | Decoded. Some fields are still being confirmed (see the notes). |
| **Decoder written** | Decoded from published documentation, not yet checked on a real sensor |
| **Recognised** | Found by `scan` and can be added. Its raw data is shown, but there are no readings and no pressure, temperature or battery alarms. |

## BLE sensors

| Family | How WheelStat recognises it | Readings | Level |
|---|---|---|---|
| **SYTPMS / "BR"** | MAC starting `ac:15:85`, service UUID `0x27A5`, or BLE name `BR` | Pressure (psi), temperature, battery voltage, alarm / rotating / pressure-rising / pressure-falling flags | **Supported, verified** |
| **LyTPMS** (sensors used with the "LYTPMS" app) | Manufacturer company ID `0x00AC` (also advertise UUID `0xFBB0`) | Pressure, temperature, battery (tentative), rising / falling status | **Supported**: pressure checked against a gauge (1.98 bar read vs 2.0 bar on the gauge). Temperature and battery not confirmed yet. |
| **Sysgration / TP630** (also sold under other brands, e.g. TomTom, Zeepin) | MAC `80:ea:ca` to `87:ea:ca`, company ID `0x0100`, UUID `0xFBB0` | Pressure, temperature, battery %, alarm bit | **Decoder written**: not verified on a real sensor. Whether the pressure is gauge or absolute is not confirmed: an unmounted sensor should read about 0 psi if it is gauge. |
| Goodyear | MAC `7c:e1:52`, company ID `0x0B99` | - | Recognised |
| Woan / SwitchBot OEM | MAC `b0:e9:fe` or `b0:a6:04`, UUID `0xFD3D` | - | Recognised |
| Telink-based generic (e.g. Steelmate, Jansite) | MAC `a4:c1:38` | - | Recognised |
| Generic | MAC `4c:65:a8`, or a BLE name starting with `TPMS` | - | Recognised |

Notes:

- **Pressures are gauge pressure in psi** throughout WheelStat. The close-up also shows bar.
- **The low-battery alarm** uses volts (default 2.5 V) for sensors that report volts. For sensors that report a percentage it uses a fixed 20 %.
- **How sensors are matched:** WheelStat checks, in this order, the MAC prefix, the manufacturer company ID, the advertised service UUID, then the name. The company ID comes before the UUID because LyTPMS and Sysgration sensors both advertise UUID `0xFBB0`.
- **Wrongly identified sensors:** a sensor saved as Sysgration also tries the LyTPMS decoder, so it still decodes if it was really a LyTPMS sensor.
- **Prefixes vary:** MAC prefixes and IDs are collected from the community and from our own sensors. Brands rebadge the same hardware, so the name on the box often tells you less than the MAC prefix.

## 433 MHz sensors

The CC1101 receiver and the whole receive path work: frames are received, forwarded and shown in hex. **No 433 MHz sensor decoder exists yet.**

There is one template profile (`433/A template`, 433.92 MHz FSK). Its radio settings are placeholders and have to be set for the actual sensor. Until a real sensor has been captured and its layout worked out, 433 MHz sensors show up only as raw frames with IDs like `433:0:a1b2c3d4`.

We don't guess layouts. A 433 MHz decoder must check the sensor's own checksum. Radio noise produces random frames, and without a checksum check those would turn into false readings.

## Helping add a sensor

If you have a sensor that is only Recognised, or not found at all, a capture helps a lot:

1. **Find it.** Run `scan 10` with the sensor close to the RF unit (shake or pressurise it to wake it up). If it doesn't appear, run `filter off` and scan again: every BLE device is then listed, and you can look for its MAC address. Run `filter on` when you're done.
2. **Add it.** Use `add <idx>`, or tap it in the scan list on the touchscreen.
3. **Record the raw data.** For a sensor that can't be decoded, `sensors` prints `raw=…`, and with `monitor on` each new packet is printed as `not decoded, raw=…`. Write down several frames, together with:
   - the pressure measured with a gauge at the same time;
   - the air temperature;
   - ideally, readings at two or three different pressures.
4. **For 433 MHz,** capture the sensor with an RTL-SDR and [rtl_433](https://github.com/merbanan/rtl_433). It may already know the protocol, along with the frequency, modulation, bit rate and checksum.
5. Open an issue with the brand, model, MAC prefix or 433 MHz details, and the captures. See [CONTRIBUTING.md](../CONTRIBUTING.md).

## Sources

The decoders are based on the developer's own sensors and these community reverse-engineering projects:

- [Theengs Decoder](https://github.com/theengs/decoder) "TPMS" model: Sysgration / TP630 layout, used as a cross-check.
- [julianjc84/TPMS](https://github.com/julianjc84/TPMS) protocol notes: LyTPMS layout.
- [bkbilly/tpms_ble](https://github.com/bkbilly/tpms_ble): LyTPMS layout.
