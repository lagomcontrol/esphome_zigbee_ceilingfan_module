"""Ceiling fan with a Tuya MCU as native Zigbee devices: a fan (On/Off + Fan Control) and a colour temperature light.

Depends on the patched `zigbee` and `tuya` components in this repo.
"""

import esphome.codegen as cg
from esphome.components import number, sensor, switch, tuya
from esphome.components.zigbee.const import ZigbeeAttribute, ZigbeeComponent
from esphome.components.zigbee.const_esp32 import (
    CONF_ATTRIBUTE_ID,
    CONF_ATTRIBUTES,
    CONF_CLUSTERS,
    DEVICE_TYPE,
    ROLE,
)
from esphome.components.zigbee.zigbee_ep_esp32 import add_ep
from esphome.components.zigbee.zigbee_esp32 import validate_attributes
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_TYPE, CONF_VALUE

DEPENDENCIES = ["zigbee", "tuya", "number", "sensor", "switch"]
CODEOWNERS = ["@lagomcontrol"]

zcf_ns = cg.esphome_ns.namespace("zigbee_ceiling_fan")
ZigbeeCeilingFan = zcf_ns.class_("ZigbeeCeilingFan", cg.Component)

CONF_ZIGBEE_ID = "zigbee_id"
CONF_TUYA_ID = "tuya_id"
CONF_FAN_ENDPOINT = "fan_endpoint"
CONF_LIGHT_ENDPOINT = "light_endpoint"
KEY_ATTRS = "zb_attrs"

# config key -> (entity class, setter)
ENTITIES = {
    "speed_number": (number.Number, "set_speed_number"),
    "mode_number": (number.Number, "set_mode_number"),
    "timer_number": (number.Number, "set_timer_number"),
    "reverse_switch": (switch.Switch, "set_reverse_switch"),
    "fan_power_sensor": (sensor.Sensor, "set_fan_power_sensor"),
    "light_power_sensor": (sensor.Sensor, "set_light_power_sensor"),
}

# cluster -> [(key or None for a constant, attribute id, type, start value)]
FAN_CLUSTERS = {
    "GROUPS": [],
    "ON_OFF": [("fan_on", 0x0000, "BOOL", False), ("fan_startup", 0x4003, "ENUM8", 0xFF)],
    "FAN_CONTROL": [
        ("fan_mode", 0x0000, "ENUM8", 0),
        (None, 0x0001, "ENUM8", 0x00),  # FanModeSequence: low, medium, high
    ],
}
LIGHT_CLUSTERS = {
    "GROUPS": [],
    "ON_OFF": [("light_on", 0x0000, "BOOL", False), ("light_startup", 0x4003, "ENUM8", 0xFF)],
    "LEVEL": [
        ("level", 0x0000, "UINT8", 254),
        (None, 0x0002, "UINT8", 1),  # MinLevel
        (None, 0x0003, "UINT8", 254),  # MaxLevel
    ],
    "COLOR_CONTROL": [
        ("ct", 0x0007, "UINT16", 250),
        (None, 0x0008, "ENUM8", 2),  # ColorMode: colour temperature
        (None, 0x4001, "ENUM8", 2),  # EnhancedColorMode
        (None, 0x400A, "MAP16", 0x0010),  # ColorCapabilities: colour temperature only
        (None, 0x400B, "UINT16", 200),  # 5000 K
        (None, 0x400C, "UINT16", 333),  # 3000 K
        (None, 0x400D, "UINT16", 200),  # CoupleColorTempToLevelMin, mandatory with colour temperature
        ("ct_startup", 0x4010, "UINT16", 0xFFFF),
    ],
}
# Reported without needing the coordinator's Configure step: at once on change, else every 30 min
SELF_REPORT = ("fan_on", "fan_mode", "light_on", "level", "ct")


def _endpoint(device_type, clusters, attrs):
    ep = {DEVICE_TYPE: device_type, CONF_CLUSTERS: []}
    for cluster, items in clusters.items():
        cl_attrs = []
        for key, attr_id, type_, value in items:
            attr = {CONF_ATTRIBUTE_ID: attr_id, CONF_TYPE: type_, CONF_VALUE: value, CONF_ID: None}
            if key is not None:
                attr[CONF_ID] = cv.declare_id(ZigbeeAttribute)(None)
                attrs[key] = attr
            validate_attributes(attr)
            cl_attrs.append(attr)
        ep[CONF_CLUSTERS].append({CONF_ID: cluster, ROLE: "SERVER", CONF_ATTRIBUTES: cl_attrs})
    return ep


def _register_endpoints(config):
    if KEY_ATTRS in config:  # validation can run twice
        return config
    attrs = {}
    add_ep(_endpoint("ON_OFF_OUTPUT", FAN_CLUSTERS, attrs), config[CONF_FAN_ENDPOINT], True)
    add_ep(_endpoint("COLOR_TEMPERATURE_LIGHT", LIGHT_CLUSTERS, attrs), config[CONF_LIGHT_ENDPOINT], True)
    config[KEY_ATTRS] = attrs  # in our config so the ID pass names them
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(ZigbeeCeilingFan),
            cv.GenerateID(CONF_ZIGBEE_ID): cv.use_id(ZigbeeComponent),
            cv.GenerateID(CONF_TUYA_ID): cv.use_id(tuya.Tuya),
            cv.Optional(CONF_FAN_ENDPOINT, default=1): cv.int_range(1, 239),
            cv.Optional(CONF_LIGHT_ENDPOINT, default=2): cv.int_range(1, 239),
            **{cv.Required(key): cv.use_id(cls) for key, (cls, _) in ENTITIES.items()},
        }
    ).extend(cv.COMPONENT_SCHEMA),
    _register_endpoints,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_zigbee(await cg.get_variable(config[CONF_ZIGBEE_ID])))
    cg.add(var.set_tuya(await cg.get_variable(config[CONF_TUYA_ID])))
    for key, (_, setter) in ENTITIES.items():
        cg.add(getattr(var, setter)(await cg.get_variable(config[key])))
    for key, attr in config[KEY_ATTRS].items():
        zb_attr = await cg.get_variable(attr[CONF_ID])
        cg.add(getattr(var, f"set_{key}_attr")(zb_attr))
        if key in SELF_REPORT:
            cg.add(zb_attr.set_self_report(500, 1_800_000))
