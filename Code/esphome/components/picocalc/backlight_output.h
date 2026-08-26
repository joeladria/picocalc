#pragma once

#include "esphome/components/output/float_output.h"
#include "esphome/core/helpers.h"

#include "picocalc.h"

namespace esphome {
namespace picocalc {

/// One of the two backlights, dimmed by the south bridge rather than by a local PWM pin.
class PicoCalcBacklightOutput : public output::FloatOutput, public Parented<PicoCalcSouthBridge> {
 public:
  void set_channel(BacklightChannel channel) { this->channel_ = channel; }

 protected:
  void write_state(float state) override { this->parent_->set_backlight(this->channel_, state); }

  BacklightChannel channel_{BACKLIGHT_LCD};
};

}  // namespace picocalc
}  // namespace esphome
