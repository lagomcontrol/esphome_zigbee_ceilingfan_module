#include "zigbee_ceiling_fan.h"

#include <cmath>
#include "esp_system.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::zigbee_ceiling_fan {

static const char *const TAG = "zigbee_ceiling_fan";

// The fan's Tuya datapoints, in FanCore::Field order
static constexpr uint8_t DATAPOINT[FanCore::COUNT] = {1, 3, 8, 15, 16, 19, 2, 22};
static const char *const FIELD_NAME[FanCore::COUNT] = {"fan",   "speed",       "reverse", "light",
                                                       "level", "colour temp", "mode",    "timer"};

// ZCL Fan Control FanMode
static constexpr uint8_t ZCL_FAN_OFF = 0;
static constexpr uint8_t ZCL_FAN_HIGH = 3;  // 1 low, 2 medium, 3 high: speeds 1, 3 and 5

// Watts at speed 0-5 from the data sheets, by Fan Model number (see the YAML), and in eco mode
static constexpr float FAN_WATTS[][FanCore::SPEEDS + 1] = {
    {0, 3, 7, 12, 19.5, 32},      // 0
    {0, 3.6, 8, 15, 22, 32.5},    // 1
    {0, 3.8, 9, 17, 27, 30},      // 2
    {0, 3.9, 9, 15.6, 25.2, 31.8},  // 3
    {0, 3.5, 8, 15, 23, 38},      // 4
    {0, 3.9, 9, 16, 26, 44.2},    // 5
};
static constexpr float ECO_WATTS[] = {4.8, 5.4, 5.8, 5.8, 5.5, 6};
static_assert(sizeof(ECO_WATTS) / sizeof(ECO_WATTS[0]) == sizeof(FAN_WATTS) / sizeof(FAN_WATTS[0]));
static constexpr uint8_t MODE_ECO = 1;
static constexpr float LIGHT_WATTS = 20.0f;

// Fixed key ("LCF1"), so the state survives firmware updates. Change it when FanCore::Saved changes.
static constexpr uint32_t PREF_KEY = 0x4C434631UL;

template<typename T> static T zcl_value(const ezb_zcl_attribute_t &a) { return *static_cast<const T *>(a.data.value); }

void ZigbeeCeilingFan::setup() {
  this->core_.send = [this](FanCore::Field f, uint8_t v) { this->to_mcu_(f, v); };
  this->core_.publish = [this]() { this->publish_(); };
  this->core_.save = [this](const FanCore::Saved &s) {
    if (!this->pref_.save(&s))
      ESP_LOGW(TAG, "Could not save the state");
  };

  // After a power cut the fan has forgotten its state and the power-on settings apply. After any other restart
  // (firmware update, rejoin) it has kept running, so follow it.
  const esp_reset_reason_t reason = esp_reset_reason();
  const bool power_on = reason == ESP_RST_POWERON || reason == ESP_RST_BROWNOUT;
  ESP_LOGI(TAG, "Reset reason %d: %s", static_cast<int>(reason),
           power_on ? "power cut, restoring the fan" : "software restart, following the fan");

  this->pref_ = global_preferences->make_preference<FanCore::Saved>(PREF_KEY, true);
  FanCore::Saved saved = FanCore::defaults();
  if (!this->pref_.load(&saved))
    saved = FanCore::defaults();
  this->core_.begin(saved, power_on);
  this->publish_startup_();

  this->zb_->set_start_hold([this]() { return !this->core_.ready(); });

  this->tuya_->add_on_initialized_callback([this]() { this->core_.on_mcu_ready(millis()); });
  for (uint8_t i = 0; i < FanCore::COUNT; i++) {
    const auto f = static_cast<FanCore::Field>(i);
    this->tuya_->register_listener(DATAPOINT[i], [this, f](const tuya::TuyaDatapoint &dp) {
      uint32_t v;
      switch (dp.type) {
        case tuya::TuyaDatapointType::BOOLEAN:
          v = dp.value_bool;
          break;
        case tuya::TuyaDatapointType::ENUM:
          v = dp.value_enum;
          break;
        case tuya::TuyaDatapointType::INTEGER:
          v = dp.value_uint;
          break;
        default:
          return;
      }
      this->core_.on_mcu(f, v, millis());
    });
  }

  this->fan_on_->add_on_value_callback([this](ezb_zcl_attribute_t a) {
    const bool on = zcl_value<bool>(a);
    this->fan_on_->note_remote_write<bool>(on);
    this->core_.cmd(FanCore::FAN_ON, on, millis());
  });
  this->fan_mode_->add_on_value_callback([this](ezb_zcl_attribute_t a) {
    const uint8_t mode = zcl_value<uint8_t>(a);
    this->fan_mode_->note_remote_write<uint8_t>(mode);
    this->on_fan_mode_(mode);
  });
  this->light_on_->add_on_value_callback([this](ezb_zcl_attribute_t a) {
    const bool on = zcl_value<bool>(a);
    this->light_on_->note_remote_write<bool>(on);
    this->core_.cmd(FanCore::LIGHT_ON, on, millis());
  });
  // A fade arrives as many small steps. Only the ones that reach another of the fan's levels go to the MCU.
  this->level_->add_on_value_callback([this](ezb_zcl_attribute_t a) {
    const uint8_t level = zcl_value<uint8_t>(a);
    this->level_->note_remote_write<uint8_t>(level);
    this->core_.set_level(level, millis());
  });
  this->ct_->add_on_value_callback([this](ezb_zcl_attribute_t a) {
    this->zcl_ct_ = zcl_value<uint16_t>(a);
    this->ct_->note_remote_write<uint16_t>(this->zcl_ct_);
    this->core_.cmd(FanCore::CT, FanCore::ct_from_mireds(this->zcl_ct_), millis());
  });
  this->fan_startup_->add_on_value_callback([this](ezb_zcl_attribute_t a) {
    this->core_.set_fan_startup(zcl_value<uint8_t>(a));
    this->publish_startup_();
  });
  this->light_startup_->add_on_value_callback([this](ezb_zcl_attribute_t a) {
    this->core_.set_light_startup(zcl_value<uint8_t>(a));
    this->publish_startup_();
  });
  this->ct_startup_->add_on_value_callback([this](ezb_zcl_attribute_t a) {
    this->core_.set_ct_startup(zcl_value<uint16_t>(a));
    this->publish_startup_();
  });
}

void ZigbeeCeilingFan::loop() {
  this->tuya_->set_online(this->zb_->is_joined());
  this->core_.loop(millis());
}

void ZigbeeCeilingFan::to_mcu_(FanCore::Field f, uint8_t v) {
  ESP_LOGD(TAG, "To the fan: %s = %u", FIELD_NAME[f], v);
  const uint8_t dp = DATAPOINT[f];
  // Forced: the core has already dropped the ones that change nothing
  switch (f) {
    case FanCore::FAN_ON:
    case FanCore::LIGHT_ON:
      this->tuya_->force_set_boolean_datapoint_value(dp, v);
      break;
    case FanCore::SPEED:
    case FanCore::LEVEL:
      this->tuya_->force_set_integer_datapoint_value(dp, v);
      break;
    default:
      this->tuya_->force_set_enum_datapoint_value(dp, v);
      break;
  }
}

void ZigbeeCeilingFan::publish_() {
  const bool fan_on = this->core_.get(FanCore::FAN_ON);
  const uint8_t speed = this->core_.get(FanCore::SPEED);
  const bool reverse = this->core_.get(FanCore::REVERSE);
  const bool light_on = this->core_.get(FanCore::LIGHT_ON);
  const uint8_t level = this->core_.get(FanCore::LEVEL);
  const uint8_t ct = this->core_.get(FanCore::CT);
  ESP_LOGD(TAG, "Fan %s, speed %u%s; light %s, level %u, %u mireds", ONOFF(fan_on), speed, reverse ? ", reverse" : "",
           ONOFF(light_on), level, FanCore::ct_to_mireds(ct));

  this->fan_on_->set_attr<bool>(fan_on);
  this->fan_mode_->set_attr<uint8_t>(fan_on ? (speed + 1) / 2 : ZCL_FAN_OFF);
  this->speed_number_->publish_state(fan_on ? speed : 0);
  if (this->reverse_switch_->state == reverse) {
    // Switches drop a publish that changes nothing, but a direction the fan refused has to be put back in Zigbee.
    // Only the last value of a loop reaches the stack.
    this->reverse_switch_->publish_state(!reverse);
  }
  this->reverse_switch_->publish_state(reverse);
  if (this->core_.known(FanCore::MODE))
    this->mode_number_->publish_state(this->core_.get(FanCore::MODE));
  if (this->core_.known(FanCore::TIMER))
    this->timer_number_->publish_state(this->core_.get(FanCore::TIMER));

  if (FanCore::ct_from_mireds(this->zcl_ct_) != ct)
    this->zcl_ct_ = FanCore::ct_to_mireds(ct);
  this->light_on_->set_attr<bool>(light_on);
  this->level_->set_attr<uint8_t>(this->core_.zcl_level());
  this->ct_->set_attr<uint16_t>(this->zcl_ct_);

  this->fan_power_->publish_state(this->fan_watts_());
  this->light_power_->publish_state(light_on ? LIGHT_WATTS * level / 5 : 0.0f);
}

void ZigbeeCeilingFan::publish_startup_() {
  const FanCore::Saved &s = this->core_.saved();
  this->fan_startup_->set_attr<uint8_t>(s.fan_startup);
  this->light_startup_->set_attr<uint8_t>(s.light_startup);
  this->ct_startup_->set_attr<uint16_t>(s.ct_startup);
}

void ZigbeeCeilingFan::on_fan_mode_(uint8_t mode) {
  const uint32_t now = millis();
  if (mode == ZCL_FAN_OFF) {
    this->core_.set_speed(0, now);
  } else if (mode <= ZCL_FAN_HIGH) {
    const uint8_t speed = this->core_.get(FanCore::SPEED);
    // Speeds 2 and 4 show as low and medium: already there, so keep them
    this->core_.set_speed((speed + 1) / 2 == mode ? speed : mode * 2 - 1, now);
  } else {
    this->core_.cmd(FanCore::FAN_ON, 1, now);  // on / auto / smart
  }
}

void ZigbeeCeilingFan::set_speed(float x) { this->core_.set_speed(lroundf(x), millis()); }
void ZigbeeCeilingFan::set_reverse(bool x) { this->core_.cmd(FanCore::REVERSE, x, millis()); }
void ZigbeeCeilingFan::set_mode(float x) { this->core_.cmd(FanCore::MODE, lroundf(x), millis()); }
void ZigbeeCeilingFan::set_timer(float x) { this->core_.cmd(FanCore::TIMER, lroundf(x), millis()); }

void ZigbeeCeilingFan::set_model(float index) {
  const long i = lroundf(index);
  if (i < 0 || i >= static_cast<long>(sizeof(FAN_WATTS) / sizeof(FAN_WATTS[0])))
    return;
  this->model_ = i;
  if (this->core_.ready() && this->core_.get(FanCore::FAN_ON))
    this->fan_power_->publish_state(this->fan_watts_());
}

float ZigbeeCeilingFan::fan_watts_() const {
  if (!this->core_.get(FanCore::FAN_ON))
    return 0.0f;
  if (this->core_.known(FanCore::MODE) && this->core_.get(FanCore::MODE) == MODE_ECO)
    return ECO_WATTS[this->model_];
  return FAN_WATTS[this->model_][this->core_.get(FanCore::SPEED)];
}

void ZigbeeCeilingFan::dump_config() {
  const FanCore::Saved &s = this->core_.saved();
  ESP_LOGCONFIG(TAG,
                "Zigbee ceiling fan\n"
                "  Fan answered: %s\n"
                "  Power-on behaviour: fan 0x%02X, light 0x%02X",
                YESNO(this->core_.ready()), s.fan_startup, s.light_startup);
}

}  // namespace esphome::zigbee_ceiling_fan
