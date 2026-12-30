#pragma once

#include "fan_core.h"
#include "esphome/components/number/number.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/tuya/tuya.h"
#include "esphome/components/zigbee/zigbee_attribute_esp32.h"
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"

namespace esphome::zigbee_ceiling_fan {

using zigbee::ZigbeeAttribute;

// Connects FanCore (the rules) to the Zigbee attributes, the fan's Tuya MCU and the flash
class ZigbeeCeilingFan : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_zigbee(zigbee::ZigbeeComponent *zb) { this->zb_ = zb; }
  void set_tuya(tuya::Tuya *tuya) { this->tuya_ = tuya; }
  void set_speed_number(number::Number *n) { this->speed_number_ = n; }
  void set_mode_number(number::Number *n) { this->mode_number_ = n; }
  void set_timer_number(number::Number *n) { this->timer_number_ = n; }
  void set_reverse_switch(switch_::Switch *s) { this->reverse_switch_ = s; }
  void set_fan_power_sensor(sensor::Sensor *s) { this->fan_power_ = s; }
  void set_light_power_sensor(sensor::Sensor *s) { this->light_power_ = s; }
  void set_fan_on_attr(ZigbeeAttribute *a) { this->fan_on_ = a; }
  void set_fan_mode_attr(ZigbeeAttribute *a) { this->fan_mode_ = a; }
  void set_fan_startup_attr(ZigbeeAttribute *a) { this->fan_startup_ = a; }
  void set_light_on_attr(ZigbeeAttribute *a) { this->light_on_ = a; }
  void set_light_startup_attr(ZigbeeAttribute *a) { this->light_startup_ = a; }
  void set_level_attr(ZigbeeAttribute *a) { this->level_ = a; }
  void set_ct_attr(ZigbeeAttribute *a) { this->ct_ = a; }
  void set_ct_startup_attr(ZigbeeAttribute *a) { this->ct_startup_ = a; }

  // For the YAML's number and switch actions
  void set_speed(float x);  // 0 = off, 1-6
  void set_reverse(bool x);
  void set_mode(float x);
  void set_timer(float x);
  void set_model(float index);  // which fan, for the power estimate

 protected:
  void to_mcu_(FanCore::Field f, uint8_t v);
  void publish_();
  float fan_watts_() const;
  void publish_startup_();
  void on_fan_mode_(uint8_t mode);

  FanCore core_;
  ESPPreferenceObject pref_;
  uint16_t zcl_ct_{250};  // as last set over Zigbee, the fan only has 3 colour temperatures
  uint8_t model_{1};

  zigbee::ZigbeeComponent *zb_{nullptr};
  tuya::Tuya *tuya_{nullptr};
  number::Number *speed_number_{nullptr};
  number::Number *mode_number_{nullptr};
  number::Number *timer_number_{nullptr};
  switch_::Switch *reverse_switch_{nullptr};
  sensor::Sensor *fan_power_{nullptr};
  sensor::Sensor *light_power_{nullptr};
  ZigbeeAttribute *fan_on_{nullptr};
  ZigbeeAttribute *fan_mode_{nullptr};
  ZigbeeAttribute *fan_startup_{nullptr};
  ZigbeeAttribute *light_on_{nullptr};
  ZigbeeAttribute *light_startup_{nullptr};
  ZigbeeAttribute *level_{nullptr};
  ZigbeeAttribute *ct_{nullptr};
  ZigbeeAttribute *ct_startup_{nullptr};
};

}  // namespace esphome::zigbee_ceiling_fan
