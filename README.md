# Zigbee ceiling fan ESPHome module

> [!WARNING]
> Lagom Control is not affiliated with, endorsed by, or approved by Ventair or SkyFan, and this module is not intended to provide OEM functionality. Use of this module will void any warranties you may have with them.
>
> The official Ventair app needs the factory module. This module is for local smart home control over Zigbee only.

This is the ESPHome firmware for our Zigbee ceiling fan module, a small ESP32-C6 board that goes where the SKYAPPCM or FLINKPIX module sits in compatible Ventair SkyFan DC fans. It joins your Zigbee network as a fan and a light.

It's new. We run it in one of our own fans with Zigbee2MQTT, and the first few are going out to testers now. If something doesn't work, open an issue.

The Zigbee module isn't in our shop yet. We do sell a WiFi version:
https://lagomcontrol.com.au/product/wifi-ceiling-fan/

The WiFi firmware is in [its own repo](https://github.com/lagomcontrol/esphome_wifi_ceilingfan_module).

## Features
- Fan: on and off, 5 speeds, forward and reverse
- Light: on and off, brightness (5 steps), colour temperature (3000K, 4000K, 5000K)
- Changes made with the fan's remote show up in Home Assistant
- What the fan and the light do when the power comes back: on, off or whatever they were
- Presets (normal, eco, sleep) and an off timer from 1 to 12 hours
- Estimated fan and light power use, based on the fan model you pick
- Firmware updates over Zigbee

The module is also a Zigbee router, so it repeats for your other devices. Leave the wall switch on, or anything connected through it can drop off.

## Compatible fans
The 900, 1200, 1300, 1400 and 1500 mm DC models that use the SKYAPPCM or FLINKPIX module. The full model list is on the [WiFi module's product page](https://lagomcontrol.com.au/product/wifi-ceiling-fan/). Both versions fit the same fans.

## Hardware
- ESP32-C6 Super Mini (esp32-c6-devkitm-1, 4 MB)
- Custom adaptor PCB with a USB-A plug that fits the fan's module socket
- Tuya MCU on UART, TX GPIO16 and RX GPIO17 at 9600 baud
- Status LED on GPIO15, which blinks until the module is on a network

> [!CAUTION]
> Never connect the USB-C port while the module is plugged into the fan, and never put the USB-A plug into a computer or charger. That plug is wired for the fan's socket, not for normal USB. To flash the module, take it out of the fan and use USB-C.

## Pairing
1. Turn on permit join in Zigbee2MQTT, or add a device in ZHA.
2. Turn the fan's power off at the switchboard. Unplug the factory module from the fan controller, plug this one in and turn the power back on. A new module looks for an open network every 30 seconds until it finds one.
3. If you want all five speeds on the fan card, add the [Zigbee2MQTT converter or the ZHA quirk](integrations/).
4. Set Fan Model to your fan's size. The power estimate uses it.

It shows up as manufacturer `Lagom Control`, model `LC-CF-ZB1`.

If your coordinator goes down for a while, the module keeps its network keys and rejoins when it's back. Deleting it in Zigbee2MQTT doesn't make it forget the network either. To pair it somewhere else, do one of these:
- While it's still on the network, open the device in Zigbee2MQTT, go to Dev console, and send `resetFactDefault` to cluster `genBasic` on endpoint 1 with payload `{}`.
- Hold BOOT on the board for 5 seconds.

## Flashing
Our modules come flashed. For your own board, download the factory image from [Releases](../../releases) and flash it at offset `0x0`:

```bash
esptool --chip esp32c6 -p /dev/ttyACM0 -b 921600 write-flash --erase-all 0x0 ceilingfan_zigbee_factory_1.0.2.bin
```

`--erase-all` wipes any old Zigbee network keys, so the module pairs fresh. Leave it out if you want a paired module to stay on its network.

To build it yourself, use ESPHome 2026.11.1:

```bash
esphome compile lagom-ceilingfan-zigbee.yaml
```

The YAML loads the patched components from `components/`, so keep the two together.

## Updating over Zigbee
We're adding this module to Zigbee2MQTT's own update list. Once it's in, new versions show up on the OTA page without any setup. An update took 16 minutes on ours, and the fan kept running.

The module checks the whole image before it switches over. If the new firmware can't stay up and on the network for a minute, it goes back to the old version the next time it restarts.

## Tested with
Zigbee2MQTT 2.14, with and without the converter. We haven't paired one with ZHA yet. There's a [ZHA quirk](integrations/) for it, tested only with a simulated module so far. If you try it, open an issue and let us know how it went.

## Technical details

### Endpoints

| Endpoint | What it is |
| --- | --- |
| 1 | Fan: on/off, and low, medium, high (speeds 1, 3 and 5) |
| 2 | Light: on/off, brightness, colour temperature |
| 3 | Fan Speed (0 off, 1 to 5) |
| 4 | Reverse Direction |
| 5 | Fan Power (W, estimate) |
| 6 | Light Power (W, estimate) |
| 7 | Fan Preset (0 normal, 1 eco, 2 sleep) |
| 8 | Off Timer (hours, 0 for none) |
| 9 | Fan Model (0 = 903, 1 = 1203, 2 = 1204, 3 = 1303, 4 = 1404, 5 = 1503) |

### Fan speed
The fan's MCU accepts a speed 6 and reports it back, but the fan stays at the speed it was on. The firmware only uses 1 to 5.

### Settings after a power cut
The module saves its state within about 12 seconds of a change. If the power goes off sooner than that, the last change may not come back.

### Changes to ESPHome's components
`components/zigbee/` and `components/tuya/` are modified copies from ESPHome 2026.11.1. Changes are marked `LAGOM PATCH` in the code.

- `zigbee`: fan control, light, group and OTA clusters, a 30 second retry when looking for a network, and network keys that are kept until you reset the module
- `tuya`: tells the fan the module is online once it's on a Zigbee network

`components/zigbee_ceiling_fan/` connects the two, and `components/zigbee_ota/` handles updates.

## License

Released under the GNU General Public License v3.0, see [LICENSE](LICENSE). ESPHome's C++ runtime is GPLv3 and its Python code is MIT, and those licenses carry over to the modified files.

## Credits

The fan's datapoints and the original idea came from:
- https://github.com/jeggleston1981/skyfandc

ESPHome and its Zigbee and Tuya components are from:
- https://github.com/esphome/esphome
