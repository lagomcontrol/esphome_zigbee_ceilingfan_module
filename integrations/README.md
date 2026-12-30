# Optional extras: Zigbee2MQTT converter and ZHA quirk

The module works without these. Zigbee2MQTT and ZHA both give you a light, a fan with three speeds, and separate switches and numbers for the rest. These files get you all five speeds on the fan card.

## Zigbee2MQTT

With the converter you get one fan card in Home Assistant with all five speeds and direction. The presets and fan models also get names instead of numbers.

1. Copy [`zigbee2mqtt/lagom_ceilingfan.mjs`](zigbee2mqtt/lagom_ceilingfan.mjs) to the `external_converters` folder inside your Zigbee2MQTT data folder. Create the folder if it isn't there. On Home Assistant OS that's `/config/zigbee2mqtt/external_converters/`.
2. Turn on external converters in Zigbee2MQTT's `configuration.yaml`. New installs of 2.11 or later have them off:
   ```yaml
   advanced:
     enable_external_js: true
   ```
   If you already have an `advanced:` section, add the second line to it.
3. Restart Zigbee2MQTT.
4. If the module was already paired, open it in Zigbee2MQTT and click Reconfigure.

Most of the Home Assistant entities get new IDs when you add the converter to a module that's already paired. Check any automations that use them.

Preset and direction also have their own dropdowns in Home Assistant, which are disabled by default.

## ZHA

With the quirk the fan card has all five speeds, and turning the fan on brings back the last speed. ZHA fans don't have a direction control, so Reverse Direction stays a separate switch. Presets, the off timer and the fan model stay as numbers.

It needs Home Assistant 2026.11 or newer.

1. Copy [`zha/lagom_ceilingfan.py`](zha/lagom_ceilingfan.py) to `/config/custom_zha_quirks/`. Create the folder if it isn't there.
2. In Home Assistant's `configuration.yaml`:
   ```yaml
   zha:
     custom_quirks_path: /config/custom_zha_quirks/
   ```
3. Restart Home Assistant. If the module was already paired, open it in ZHA and click Reconfigure.

We've tested the quirk against ZHA's own code with a simulated module, but not on a real fan yet. If you try it, open an issue and let us know how it went.
