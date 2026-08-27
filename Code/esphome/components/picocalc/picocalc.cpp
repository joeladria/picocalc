#include "picocalc.h"

#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>

namespace esphome {
namespace picocalc {

static const char *const TAG = "picocalc";

std::string key_code_to_string(uint8_t key) {
  switch (key) {
    case 0x01:
      return "joy_up";
    case 0x02:
      return "joy_down";
    case 0x03:
      return "joy_left";
    case 0x04:
      return "joy_right";
    case 0x05:
      return "joy_center";
    case 0x06:
      return "button_left1";
    case 0x07:
      return "button_right1";
    case 0x08:
      return "backspace";
    case 0x09:
      return "tab";
    case 0x0A:
      return "enter";
    case 0x11:
      return "button_left2";
    case 0x12:
      return "button_right2";
    case 0x81:
      return "f1";
    case 0x82:
      return "f2";
    case 0x83:
      return "f3";
    case 0x84:
      return "f4";
    case 0x85:
      return "f5";
    case 0x86:
      return "f6";
    case 0x87:
      return "f7";
    case 0x88:
      return "f8";
    case 0x89:
      return "f9";
    case 0x90:
      return "f10";
    case 0x91:
      return "power";
    case 0xA1:
      return "alt";
    case 0xA2:
      return "shift_left";
    case 0xA3:
      return "shift_right";
    case 0xA4:
      return "sym";
    case 0xA5:
      return "control";
    case 0xB1:
      return "escape";
    case 0xB4:
      return "left";
    case 0xB5:
      return "up";
    case 0xB6:
      return "down";
    case 0xB7:
      return "right";
    case 0xC1:
      return "caps_lock";
    case 0xD0:
      return "break";
    case 0xD1:
      return "insert";
    case 0xD2:
      return "home";
    case 0xD4:
      return "delete";
    case 0xD5:
      return "end";
    case 0xD6:
      return "page_up";
    case 0xD7:
      return "page_down";
    default:
      break;
  }
  if (key >= 0x20 && key <= 0x7E)
    return std::string(1, static_cast<char>(key));
  return str_snprintf("0x%02X", 5, key);
}

static const char *key_state_to_string(uint8_t state) {
  switch (state) {
    case KEY_STATE_PRESSED:
      return "pressed";
    case KEY_STATE_HOLD:
      return "held";
    case KEY_STATE_RELEASED:
      return "released";
    default:
      return "idle";
  }
}

void PicoCalcSouthBridge::setup() {
  // The version register doubles as a probe: a PicoCalc south bridge always answers it.
  if (!this->select_register_(REG_VERSION)) {
    ESP_LOGE(TAG, "South bridge did not acknowledge");
    this->mark_failed();
    return;
  }
  delay(this->transaction_delay_ == 0 ? 1 : this->transaction_delay_);

  uint8_t data[2];
  if (this->read(data, sizeof(data)) != i2c::ERROR_OK) {
    ESP_LOGE(TAG, "Reading the firmware version failed");
    this->mark_failed();
    return;
  }
  this->firmware_version_ = data[1];
}

void PicoCalcSouthBridge::loop() {
  const uint32_t now = millis();

  if (this->pending_ != Request::NONE) {
    if (now - this->request_started_ < this->transaction_delay_)
      return;

    const Request request = this->pending_;
    this->pending_ = Request::NONE;

    uint8_t data[2];
    if (this->read(data, sizeof(data)) != i2c::ERROR_OK) {
      ESP_LOGW(TAG, "Reading the south bridge failed");
      this->status_set_warning();
      return;
    }
    this->status_clear_warning();

    switch (request) {
      case Request::FIFO:
        // The FIFO register answers with the key state first, then the key code.
        this->handle_key_event_(data[0], data[1]);
        break;
      case Request::BATTERY:
        // The battery register echoes its own number, then charge flag + percentage.
        this->handle_battery_(data[1]);
        break;
      default:
        break;
    }
    return;
  }

  if (this->battery_update_interval_ != 0 && now - this->last_battery_update_ >= this->battery_update_interval_) {
    this->last_battery_update_ = now;
    this->start_request_(Request::BATTERY, REG_BATTERY);
  } else if (this->drain_fifo_ || now - this->last_key_poll_ >= this->key_poll_interval_) {
    this->last_key_poll_ = now;
    this->start_request_(Request::FIFO, REG_FIFO);
  }
}

void PicoCalcSouthBridge::dump_config() {
  ESP_LOGCONFIG(TAG, "PicoCalc south bridge:");
  LOG_I2C_DEVICE(this);
  if (this->is_failed()) {
    ESP_LOGE(TAG, "  Communication failed");
    return;
  }
  ESP_LOGCONFIG(TAG,
                "  Firmware version: %u.%u\n"
                "  Key poll interval: %" PRIu32 " ms\n"
                "  Battery update interval: %" PRIu32 " ms\n"
                "  Transaction delay: %" PRIu32 " ms",
                this->firmware_version_ >> 4, this->firmware_version_ & 0x0F, this->key_poll_interval_,
                this->battery_update_interval_, this->transaction_delay_);
}

void PicoCalcSouthBridge::set_backlight(BacklightChannel channel, float level) {
  const uint8_t value = static_cast<uint8_t>(lroundf(clamp(level, 0.0f, 1.0f) * 255.0f));
  const uint8_t reg = channel == BACKLIGHT_LCD ? REG_LCD_BACKLIGHT : REG_KBD_BACKLIGHT;
  this->write_register_(reg, value);
}

void PicoCalcSouthBridge::power_off(uint8_t delay_seconds) {
  const uint8_t seconds = std::max(delay_seconds, MIN_POWER_OFF_DELAY);
  ESP_LOGI(TAG, "Powering off in %u s", seconds);
  this->write_register_(REG_POWER_OFF, seconds);
}

bool PicoCalcSouthBridge::select_register_(uint8_t reg) { return this->write(&reg, 1) == i2c::ERROR_OK; }

bool PicoCalcSouthBridge::write_register_(uint8_t reg, uint8_t value) {
  // A write leaves a reply the south bridge expects nobody to collect, so drop any read we
  // were about to make instead of pairing it with the wrong register.
  this->pending_ = Request::NONE;

  const uint8_t data[2] = {static_cast<uint8_t>(reg | REG_WRITE_MASK), value};
  if (this->write(data, sizeof(data)) != i2c::ERROR_OK) {
    ESP_LOGW(TAG, "Writing register 0x%02X failed", reg);
    this->status_set_warning();
    return false;
  }
  this->status_clear_warning();
  return true;
}

void PicoCalcSouthBridge::start_request_(Request request, uint8_t reg) {
  if (!this->select_register_(reg)) {
    ESP_LOGW(TAG, "Selecting register 0x%02X failed", reg);
    this->status_set_warning();
    return;
  }
  this->pending_ = request;
  this->request_started_ = millis();
}

void PicoCalcSouthBridge::handle_key_event_(uint8_t state, uint8_t key) {
  if (state == KEY_STATE_IDLE || key == 0) {
    this->drain_fifo_ = false;
    return;
  }
  // Something was queued, so more events may be waiting: poll again without pausing.
  this->drain_fifo_ = true;

  const std::string name = key_code_to_string(key);
  ESP_LOGD(TAG, "Key 0x%02X (%s) %s", key, name.c_str(), key_state_to_string(state));

#ifdef USE_TEXT_SENSOR
  if (this->key_text_sensor_ != nullptr && state == KEY_STATE_PRESSED)
    this->key_text_sensor_->publish_state(name);
#endif
#ifdef USE_BINARY_SENSOR
  for (auto &entry : this->key_binary_sensors_) {
    if (entry.first == key)
      entry.second->publish_state(state != KEY_STATE_RELEASED);
  }
#endif

  for (auto *trigger : this->key_triggers_)
    trigger->trigger(key, state, name);
}

void PicoCalcSouthBridge::handle_battery_(uint8_t value) {
  const bool charging = (value & 0x80) != 0;
  const uint8_t percentage = value & 0x7F;

#ifdef USE_SENSOR
  if (this->battery_level_sensor_ != nullptr)
    this->battery_level_sensor_->publish_state(percentage);
#endif
#ifdef USE_BINARY_SENSOR
  if (this->charging_binary_sensor_ != nullptr)
    this->charging_binary_sensor_->publish_state(charging);
#endif
  ESP_LOGV(TAG, "Battery %u%%%s", percentage, charging ? " (charging)" : "");
}

}  // namespace picocalc
}  // namespace esphome
