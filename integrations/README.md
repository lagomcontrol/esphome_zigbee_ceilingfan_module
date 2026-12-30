# Zigbee2MQTT converter

The module works without this. Zigbee2MQTT gives you a light, a fan with low, medium and high, and separate switches and numbers for the rest.

With the converter you get one fan card in Home Assistant with all five speeds and direction. The presets and fan models also get names instead of numbers.

## Install it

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
