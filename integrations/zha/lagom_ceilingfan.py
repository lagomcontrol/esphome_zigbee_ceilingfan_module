"""ZHA quirk for the Lagom Control ceiling fan module (LC-CF-ZB1), firmware 1.0.2 or newer.

Without it ZHA builds a fan with three speeds, because the Zigbee fan modes only have low, medium and high.
This gives the fan all five, using the module's own speed control on endpoint 3 (0 = off, 1 to 5). Turning the
fan on without picking a speed brings back the last one.

ZHA has no direction on its fans, so that stays a separate switch.

Install: copy this file to /config/custom_zha_quirks/ and add to configuration.yaml
    zha:
      custom_quirks_path: /config/custom_zha_quirks/
then restart Home Assistant and reconfigure the device.
"""

import functools

from zha.application.helpers import safe_read, write_attributes_safe
from zha.application.platforms.fan import Fan
from zha.exceptions import ZHAException
from zigpy.zcl import (
    AttributeReadEvent,
    AttributeReportedEvent,
    AttributeUpdatedEvent,
    AttributeWrittenEvent,
)
from zigpy.zcl.clusters.general import AnalogOutput, OnOff
from zigpy.zcl.clusters.hvac import Fan as FanCluster

from zhaquirks.builder import QuirkBuilder

SPEED_ENDPOINT = 3
PRESENT_VALUE = AnalogOutput.AttributeDefs.present_value.name


class LagomCeilingFan(Fan):
    """Five speed ceiling fan."""

    _attr_group_member = False  # ZHA groups only know the three Zigbee fan modes

    @property
    def _speed(self):
        """The module's speed control."""
        return self._cluster.endpoint.device.endpoints[SPEED_ENDPOINT].analog_output

    def on_add(self) -> None:
        """Follow the speed control as well."""
        super().on_add()
        for event in (AttributeReadEvent, AttributeReportedEvent, AttributeUpdatedEvent, AttributeWrittenEvent):
            self._on_remove_callbacks.append(
                self._speed.on_event(event.event_type, self.handle_attribute_updated)
            )

    @functools.cached_property
    def speed_range(self) -> tuple[int, int]:
        """Speeds without off."""
        return (1, 5)

    @functools.cached_property
    def preset_modes_to_name(self) -> dict[int, str]:
        """No presets on the fan. Eco and sleep are the Fan Preset number."""
        return {}

    @property
    def _fan_mode(self) -> int | None:
        """Current speed, 0 when the fan is off."""
        value = self._speed.get(PRESENT_VALUE)
        return None if value is None else round(value)

    async def _async_set_fan_mode(self, fan_mode: int) -> None:
        """Set the speed, 0 turns the fan off."""
        await write_attributes_safe(self._speed, {PRESENT_VALUE: float(fan_mode)})
        self.maybe_emit_state_changed_event()

    async def async_turn_on(self, speed=None, percentage=None, preset_mode=None) -> None:
        """Turn on at the last speed unless one is given. The module reports which speed that is."""
        if speed is None and percentage is None and preset_mode is None:
            result = await self._cluster.endpoint.on_off.on()
            if getattr(result, "status", 0) != 0:
                raise ZHAException(f"Failed to turn on: {result.status}")
            return
        await super().async_turn_on(speed, percentage, preset_mode)

    async def async_update(self) -> None:
        """Read the speed from the module."""
        await safe_read(self._speed, [PRESENT_VALUE], allow_cache=False, only_cache=False)
        self.maybe_emit_state_changed_event()


(
    QuirkBuilder("Lagom Control", "LC-CF-ZB1")
    .replaces_entity(Fan, LagomCeilingFan, endpoint_id=1, cluster_id=FanCluster.cluster_id)
    # The fan already turns on and off, so ZHA's extra switch for it isn't needed
    .prevent_default_entity_creation(endpoint_id=1, cluster_id=OnOff.cluster_id)
    .add_to_registry()
)
