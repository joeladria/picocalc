#pragma once

#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/components/i2c/i2c.h"

#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif

#include <string>
#include <utility>
#include <vector>

namespace esphome {
namespace picocalc {

// Register map of the STM32 "south bridge" (Code/picocalc_keyboard/reg.h).
static const uint8_t REG_VERSION = 0x01;         // firmware version, nibble encoded
static const uint8_t REG_CONFIG = 0x02;          // configuration bits
static const uint8_t REG_INTERRUPT = 0x03;       // interrupt status
static const uint8_t REG_KEY_STATUS = 0x04;      // fifo count + caps/num lock
static const uint8_t REG_LCD_BACKLIGHT = 0x05;   // display backlight, 0..255
static const uint8_t REG_DEBOUNCE = 0x06;        // debounce configuration
static const uint8_t REG_POLL_FREQ = 0x07;       // matrix scan interval
static const uint8_t REG_RESET = 0x08;           // reset the south bridge
static const uint8_t REG_FIFO = 0x09;            // pop one key event
static const uint8_t REG_KBD_BACKLIGHT = 0x0A;   // keyboard backlight, 0..255
static const uint8_t REG_BATTERY = 0x0B;         // charge flag + percentage
static const uint8_t REG_POWER_OFF = 0x0E;       // ask the PMU to shut down

// Registers are written by setting the top bit of the register number.
static const uint8_t REG_WRITE_MASK = 0x80;

// The firmware refuses to shut down sooner than this (picocalc_keyboard.ino).
static const uint8_t MIN_POWER_OFF_DELAY = 6;

/// Key event states reported through the FIFO register.
enum KeyState : uint8_t {
  KEY_STATE_IDLE = 0,
  KEY_STATE_PRESSED = 1,
  KEY_STATE_HOLD = 2,
  KEY_STATE_RELEASED = 3,
};

/// The two backlights driven by the south bridge.
enum BacklightChannel : uint8_t {
  BACKLIGHT_LCD = 0,
  BACKLIGHT_KEYBOARD = 1,
};

/// Human readable name for a key code reported by the keyboard.
std::string key_code_to_string(uint8_t key);

class KeyTrigger : public Trigger<uint8_t, uint8_t, std::string> {};

/// Talks to the STM32 south bridge that owns the keyboard, the backlights and the PMU.
///
/// The south bridge is an I2C slave with a very simple protocol: the master writes the
/// register number in one transaction and reads two bytes back in a second one. It needs
/// a short pause between the two, so requests are split over two loop() iterations rather
/// than blocking with a delay.
class PicoCalcSouthBridge : public Component, public i2c::I2CDevice {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_key_poll_interval(uint32_t interval) { this->key_poll_interval_ = interval; }
  void set_battery_update_interval(uint32_t interval) { this->battery_update_interval_ = interval; }
  void set_transaction_delay(uint32_t delay) { this->transaction_delay_ = delay; }

#ifdef USE_SENSOR
  void set_battery_level_sensor(sensor::Sensor *sensor) { this->battery_level_sensor_ = sensor; }
#endif
#ifdef USE_BINARY_SENSOR
  void set_charging_binary_sensor(binary_sensor::BinarySensor *sensor) { this->charging_binary_sensor_ = sensor; }
  /// Publish one key's up/down state, e.g. to drive an LVGL keypad.
  void add_key_binary_sensor(uint8_t key, binary_sensor::BinarySensor *sensor) {
    this->key_binary_sensors_.emplace_back(key, sensor);
  }
#endif
#ifdef USE_TEXT_SENSOR
  void set_key_text_sensor(text_sensor::TextSensor *sensor) { this->key_text_sensor_ = sensor; }
#endif

  void register_key_trigger(KeyTrigger *trigger) { this->key_triggers_.push_back(trigger); }

  /// Set one of the backlights, 0.0 (off) to 1.0 (full).
  void set_backlight(BacklightChannel channel, float level);
  /// Ask the PMU to cut power after the given number of seconds.
  void power_off(uint8_t delay_seconds);

 protected:
  enum class Request : uint8_t {
    NONE = 0,
    FIFO,
    BATTERY,
  };

  bool select_register_(uint8_t reg);
  bool write_register_(uint8_t reg, uint8_t value);
  void start_request_(Request request, uint8_t reg);
  void handle_key_event_(uint8_t state, uint8_t key);
  void handle_battery_(uint8_t value);

  uint32_t key_poll_interval_{20};
  uint32_t battery_update_interval_{60000};
  uint32_t transaction_delay_{5};

  Request pending_{Request::NONE};
  uint32_t request_started_{0};
  uint32_t last_key_poll_{0};
  uint32_t last_battery_update_{0};
  bool drain_fifo_{false};
  uint8_t firmware_version_{0};

#ifdef USE_SENSOR
  sensor::Sensor *battery_level_sensor_{nullptr};
#endif
#ifdef USE_BINARY_SENSOR
  binary_sensor::BinarySensor *charging_binary_sensor_{nullptr};
  std::vector<std::pair<uint8_t, binary_sensor::BinarySensor *>> key_binary_sensors_;
#endif
#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *key_text_sensor_{nullptr};
#endif
  std::vector<KeyTrigger *> key_triggers_;
};

}  // namespace picocalc
}  // namespace esphome
