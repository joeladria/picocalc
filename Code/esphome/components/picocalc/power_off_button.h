#pragma once

#include "esphome/components/button/button.h"
#include "esphome/core/helpers.h"

#include "picocalc.h"

namespace esphome {
namespace picocalc {

/// Asks the PMU, through the south bridge, to cut power to the whole machine.
class PicoCalcPowerOffButton : public button::Button, public Parented<PicoCalcSouthBridge> {
 public:
  void set_shutdown_delay(uint8_t seconds) { this->shutdown_delay_ = seconds; }

 protected:
  void press_action() override { this->parent_->power_off(this->shutdown_delay_); }

  uint8_t shutdown_delay_{MIN_POWER_OFF_DELAY};
};

}  // namespace picocalc
}  // namespace esphome
