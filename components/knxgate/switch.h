#pragma once

#include "esphome/components/switch/switch.h"
#include "esphome/core/helpers.h"
#include "knxgate.h"

namespace esphome {
namespace knxgate {

class KNXGateSwitch : public switch_::Switch, public KNXGateListener, public Parented<KNXGate> {
 public:
  void on_telegram(const Telegram &telegram) override {
    if (telegram.has_state())
      this->publish_state(telegram.on);
  }

 protected:
  void write_state(bool state) override {
    // Optimistic, like the Arduino firmware: the bus is not asked to confirm.
    if (this->parent_->send_switch(this->address_, state))
      this->publish_state(state);
  }
};

}  // namespace knxgate
}  // namespace esphome
