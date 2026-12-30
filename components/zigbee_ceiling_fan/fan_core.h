#pragma once

#include <cstdint>
#include <cstring>
#include <functional>

// The fan's state and rules, with no ESPHome or Zigbee in it so test/test_fan_core.cpp can run it on a PC.
//
// Two sides change the state: Zigbee (cmd, set_speed) and the fan's own controller, the MCU (on_mcu), which also
// reports what its RF remote did. `want_` is the state shown to Zigbee, `got_` what the MCU last reported.
// A command stays pending until the MCU reports it back. It is sent again twice, then the MCU's value wins.

namespace esphome::zigbee_ceiling_fan {

class FanCore {
 public:
  enum Field : uint8_t { FAN_ON, SPEED, REVERSE, LIGHT_ON, LEVEL, CT, MODE, TIMER, COUNT };
  // The fan has 5 speeds. It also accepts 6 and reports it back, but keeps running at the speed it was on. Firmware up
  // to 1.0.1 offered 6, so it can still turn up in flash, from Zigbee or as the last thing the fan was told.
  static constexpr uint8_t SPEEDS = 5;
  static constexpr uint8_t OLD_FULL_SPEED = 6;

  static constexpr uint8_t SAVED_FIELDS = 6;  // mode and timer are not restored after a power cut

  // ZCL StartUpOnOff values
  static constexpr uint8_t START_OFF = 0x00;
  static constexpr uint8_t START_ON = 0x01;
  static constexpr uint8_t START_TOGGLE = 0x02;
  static constexpr uint8_t START_PREVIOUS = 0xFF;
  static constexpr uint16_t CT_PREVIOUS = 0xFFFF;

  static constexpr uint32_t RESTORE_DELAY_MS = 3000;  // the MCU sends its start-up state first
  static constexpr uint32_t ADOPT_DELAY_MS = 1000;
  static constexpr uint32_t ACK_MS = 1000;
  static constexpr uint8_t RETRIES = 2;
  static constexpr uint32_t QUIET_MS = 500;  // no Zigbee command for this long: a fade is over
  static constexpr uint32_t SAVE_MS = 2000;
  static constexpr uint32_t LIGHT_WINDOW_MS = 100;  // collect light changes this long, then send the result
  static constexpr uint32_t RAMP_GAP_MS = 200;      // the library steps a ramp every 100 ms; a longer gap ends it

  struct Saved {
    uint8_t v[SAVED_FIELDS];
    uint8_t fan_startup;
    uint8_t light_startup;
    uint16_t ct_startup;
    bool operator==(const Saved &o) const {
      return memcmp(v, o.v, sizeof(v)) == 0 && fan_startup == o.fan_startup && light_startup == o.light_startup &&
             ct_startup == o.ct_startup;
    }
  };
  static Saved defaults() { return {{0, 3, 0, 0, 5, 1}, START_PREVIOUS, START_PREVIOUS, CT_PREVIOUS}; }

  std::function<void(Field, uint8_t)> send;   // to the MCU
  std::function<void()> publish;              // to Zigbee
  std::function<void(const Saved &)> save;    // to flash

  // power_on: this start follows a power cut, so the fan has lost its state too. After a software restart (firmware
  // update, rejoin) the fan has kept running and must be left alone.
  void begin(const Saved &saved, bool power_on) {
    Saved s = saved;
    if (s.v[SPEED] == OLD_FULL_SPEED)
      s.v[SPEED] = SPEEDS;  // or the whole record would be thrown away, power-on settings included
    this->saved_ = valid_(s) ? s : defaults();
    this->power_on_ = power_on;
    memcpy(this->want_, this->saved_.v, SAVED_FIELDS);
    this->zcl_level_ = level_to_zcl(this->want_[LEVEL]);
    this->dirty_ = true;
  }

  // The MCU has answered, or has restarted and answered again (a dip that this chip survived)
  void on_mcu_ready(uint32_t now) {
    this->since_ = now;
    this->pending_ = 0;
    this->light_due_ = 0;
    this->have_ = 0;
    this->save_due_ = false;
    this->restoring_ = this->power_on_ || this->seen_mcu_;
    this->adopting_ = !this->restoring_;
    this->seen_mcu_ = true;
  }

  void on_mcu(Field f, uint32_t value, uint32_t now) {
    if (f >= COUNT || value < min_(f) || value > max_(f))
      return;
    const uint8_t v = value;
    this->got_[f] = v;
    this->have_ |= bit_(f);
    if (this->restoring_)
      return;  // its start-up state, about to be replaced
    if (this->light_due_ & bit_(f))
      return;  // a newer command is about to go out
    if (this->pending_ & bit_(f)) {
      if (v == this->want_[f]) {
        this->pending_ &= ~bit_(f);
        this->dirty_ = true;
      }
      return;  // otherwise an answer to an earlier command
    }
    if (v && !this->want_[f]) {
      // Turned on at the fan: it runs at its own speed / brightness, not at the ones kept here
      if (f == FAN_ON) {
        this->adopt_(SPEED);
        this->adopt_(REVERSE);
      } else if (f == LIGHT_ON) {
        this->adopt_(LEVEL);
        this->adopt_(CT);
      }
    }
    this->want_[f] = v;
    this->dirty_ = true;
  }

  // From Zigbee
  void cmd(Field f, uint8_t v, uint32_t now) {
    if (this->restoring_)
      this->restore_(now);
    this->last_cmd_ = now;
    this->dirty_ = true;
    if (f >= COUNT || v < min_(f) || v > max_(f))
      return;
    this->want_[f] = v;
    switch (f) {
      case FAN_ON:
        this->push_(FAN_ON, now);
        if (v) {
          this->push_(SPEED, now);
          this->push_(REVERSE, now);
        } else {
          this->pending_ &= ~bit_(SPEED);  // sending a speed again could start the fan
        }
        break;
      case LIGHT_ON:
        if (v) {
          this->light_later_(bit_(LIGHT_ON) | bit_(LEVEL) | bit_(CT), now);
        } else {
          if (this->ramping_ && now - this->last_level_ < RAMP_GAP_MS) {
            // The library ramps the level down to 1 before every off. That is not a brightness anyone asked for
            this->zcl_level_ = this->ramp_from_;
            this->want_[LEVEL] = level_from_zcl(this->ramp_from_);
          }
          this->light_later_(bit_(LIGHT_ON), now);
        }
        break;
      case SPEED:
        if (this->want_[FAN_ON])
          this->push_(SPEED, now);
        break;
      case LEVEL:
      case CT:
        this->light_later_(bit_(f), now);
        break;
      default:
        this->push_(f, now);
        break;
    }
  }

  // Brightness from Zigbee, 1-254. Also called for every step of a ramp
  void set_level(uint8_t zcl, uint32_t now) {
    if (!this->ramping_ || now - this->last_level_ >= RAMP_GAP_MS)
      this->ramp_from_ = this->zcl_level_;
    this->ramping_ = true;
    this->last_level_ = now;
    this->zcl_level_ = zcl;
    this->cmd(LEVEL, level_from_zcl(zcl), now);
  }

  // 0 = off, 1-5 = on at that speed
  void set_speed(uint8_t speed, uint32_t now) {
    if (speed == OLD_FULL_SPEED)
      speed = SPEEDS;
    if (speed == 0 || speed > max_(SPEED)) {
      this->cmd(FAN_ON, speed == 0 ? 0 : this->want_[FAN_ON], now);
      return;
    }
    if (this->want_[FAN_ON]) {
      this->cmd(SPEED, speed, now);
    } else {
      if (this->restoring_)
        this->restore_(now);
      this->want_[SPEED] = speed;
      this->cmd(FAN_ON, 1, now);
    }
  }

  void loop(uint32_t now) {
    if (this->restoring_ && now - this->since_ >= RESTORE_DELAY_MS)
      this->restore_(now);
    if (this->adopting_ && now - this->since_ >= ADOPT_DELAY_MS) {
      this->adopting_ = false;
      this->ready_ = true;
      this->dirty_ = true;
    }
    if (this->ramping_ && now - this->last_level_ >= RAMP_GAP_MS)
      this->ramping_ = false;
    if (this->light_due_ && now - this->light_since_ >= LIGHT_WINDOW_MS)
      this->push_light_(now);
    if (this->pending_ && now - this->sent_ >= ACK_MS)
      this->on_no_answer_(now);
    if (this->dirty_ && !this->pending_ && !this->light_due_ && !this->restoring_ && !this->adopting_ &&
        (this->last_cmd_ == 0 || now - this->last_cmd_ >= QUIET_MS)) {
      this->dirty_ = false;
      if (level_from_zcl(this->zcl_level_) != this->want_[LEVEL])  // changed at the fan
        this->zcl_level_ = level_to_zcl(this->want_[LEVEL]);
      this->publish();
      // Only save once the MCU's state is known. The delay (plus ESPHome's flash interval) also keeps out an "off"
      // the MCU may report while its supply collapses.
      this->save_due_ = this->ready_;
      this->changed_ = now;
    }
    if (this->save_due_ && now - this->changed_ >= SAVE_MS) {
      this->save_due_ = false;
      Saved s = this->saved_;
      memcpy(s.v, this->want_, SAVED_FIELDS);
      this->store_(s);
    }
  }

  void set_fan_startup(uint8_t v) {
    Saved s = this->saved_;
    s.fan_startup = v;
    if (valid_(s))
      this->store_(s);
  }
  void set_light_startup(uint8_t v) {
    Saved s = this->saved_;
    s.light_startup = v;
    if (valid_(s))
      this->store_(s);
  }
  void set_ct_startup(uint16_t v) {
    Saved s = this->saved_;
    s.ct_startup = v;
    this->store_(s);
  }

  uint8_t get(Field f) const { return this->want_[f]; }
  uint8_t zcl_level() const { return this->zcl_level_; }  // as set over Zigbee: 30 % stays 30 %, the fan has 5 levels
  // Mode and timer: false until the fan has reported them, some models may not have them
  bool known(Field f) const { return this->have_ & bit_(f); }
  bool ready() const { return this->ready_; }  // the state shown is the fan's real one
  const Saved &saved() const { return this->saved_; }

  // The fan has 5 brightness levels and 3 colour temperatures: 0 = 5000 K, 1 = 4000 K, 2 = 3000 K
  static uint8_t level_from_zcl(uint8_t zcl) {
    const uint8_t n = (zcl * 5 + 127) / 254;
    return n < 1 ? 1 : n > 5 ? 5 : n;
  }
  static uint8_t level_to_zcl(uint8_t level) { return (level * 254 + 2) / 5; }
  static uint8_t ct_from_mireds(uint16_t mireds) { return mireds > 291 ? 2 : mireds > 225 ? 1 : 0; }
  static uint16_t ct_to_mireds(uint8_t ct) { return ct == 2 ? 333 : ct == 1 ? 250 : 200; }

 protected:
  static constexpr uint16_t bit_(uint8_t f) { return 1u << f; }
  static uint8_t min_(uint8_t f) { return f == SPEED || f == LEVEL ? 1 : 0; }
  static uint8_t max_(uint8_t f) {
    static const uint8_t MAX[COUNT] = {1, SPEEDS, 1, 1, 5, 2, 2, 12};
    return MAX[f];
  }
  static bool startup_ok_(uint8_t v) { return v <= START_TOGGLE || v == START_PREVIOUS; }
  static bool valid_(const Saved &s) {
    for (uint8_t f = 0; f < SAVED_FIELDS; f++) {
      if (s.v[f] < min_(f) || s.v[f] > max_(f))
        return false;
    }
    return startup_ok_(s.fan_startup) && startup_ok_(s.light_startup);
  }
  static uint8_t startup_state_(uint8_t behaviour, uint8_t previous) {
    return behaviour == START_PREVIOUS ? previous : behaviour == START_TOGGLE ? !previous : behaviour;
  }

  void store_(const Saved &s) {
    if (s == this->saved_)
      return;
    this->saved_ = s;
    this->save(s);
  }

  void adopt_(uint8_t f) {
    if ((this->have_ & bit_(f)) && !(this->pending_ & bit_(f)))
      this->want_[f] = this->got_[f];
  }

  // One Zigbee command can arrive as several changes: "off" as level 1 then off, a brightness set from level 1 as off,
  // on, new level. Sent one by one the light would visibly dip or blink, so wait for the last one.
  void light_later_(uint16_t fields, uint32_t now) {
    if (!this->light_due_)
      this->light_since_ = now;
    this->light_due_ |= fields;
  }

  void push_light_(uint32_t now) {
    const uint16_t due = this->light_due_;
    this->light_due_ = 0;
    if (due & bit_(LIGHT_ON))
      this->push_(LIGHT_ON, now);
    if (!this->want_[LIGHT_ON]) {
      this->pending_ &= ~(bit_(LEVEL) | bit_(CT));  // kept until the light is turned on
      return;
    }
    if (due & bit_(LEVEL))
      this->push_(LEVEL, now);
    if (due & bit_(CT))
      this->push_(CT, now);
  }

  // Send want_[f], unless the MCU already has it and no other value is on its way
  void push_(Field f, uint32_t now) {
    if (!(this->pending_ & bit_(f)) && (this->have_ & bit_(f)) && this->got_[f] == this->want_[f])
      return;
    if ((this->pending_ & bit_(f)) && this->sent_v_[f] == this->want_[f])
      return;  // already on its way, and sent again if it gets lost
    this->pending_ |= bit_(f);
    this->tries_ = 0;
    this->sent_ = now;
    this->sent_v_[f] = this->want_[f];
    this->send(f, this->want_[f]);
  }

  void restore_(uint32_t now) {
    this->restoring_ = false;
    this->ready_ = true;
    this->dirty_ = true;
    memcpy(this->want_, this->saved_.v, SAVED_FIELDS);
    this->want_[FAN_ON] = startup_state_(this->saved_.fan_startup, this->saved_.v[FAN_ON]);
    this->want_[LIGHT_ON] = startup_state_(this->saved_.light_startup, this->saved_.v[LIGHT_ON]);
    if (this->saved_.ct_startup != CT_PREVIOUS)
      this->want_[CT] = ct_from_mireds(this->saved_.ct_startup);
    this->adopt_(MODE);
    this->adopt_(TIMER);
    this->push_(FAN_ON, now);
    if (this->want_[FAN_ON]) {
      this->push_(SPEED, now);
      this->push_(REVERSE, now);
    }
    this->push_(LIGHT_ON, now);
    if (this->want_[LIGHT_ON]) {
      this->push_(LEVEL, now);
      this->push_(CT, now);
    }
  }

  void on_no_answer_(uint32_t now) {
    const bool again = this->tries_ < RETRIES;
    for (uint8_t f = 0; f < COUNT; f++) {
      if (!(this->pending_ & bit_(f)) || (this->light_due_ & bit_(f)))
        continue;  // light_due_: may still change, goes out when the window closes
      const bool have = this->have_ & bit_(f);
      if (have && this->got_[f] == this->want_[f]) {
        this->pending_ &= ~bit_(f);  // was back at this value before the MCU could answer
      } else if (again) {
        this->send(static_cast<Field>(f), this->want_[f]);
      } else {
        this->pending_ &= ~bit_(f);
        if (have)
          this->want_[f] = this->got_[f];
      }
    }
    this->tries_++;
    this->sent_ = now;
    this->dirty_ = true;
  }

  Saved saved_{defaults()};
  uint8_t want_[COUNT]{};
  uint8_t got_[COUNT]{};
  uint8_t sent_v_[COUNT]{};
  uint16_t have_{0};     // bit per field: the MCU has reported it
  uint16_t pending_{0};  // bit per field: sent, not reported back yet
  uint16_t light_due_{0};  // bit per light field: changed, goes out when the window closes
  uint32_t light_since_{0};
  uint8_t zcl_level_{254};
  uint8_t ramp_from_{254};  // the level before the current ramp
  uint32_t last_level_{0};
  bool ramping_{false};
  uint8_t tries_{0};
  uint32_t sent_{0};
  uint32_t last_cmd_{0};
  uint32_t since_{0};
  uint32_t changed_{0};
  bool power_on_{false};
  bool seen_mcu_{false};
  bool restoring_{false};
  bool adopting_{false};
  bool ready_{false};
  bool dirty_{false};
  bool save_due_{false};
};

}  // namespace esphome::zigbee_ceiling_fan
