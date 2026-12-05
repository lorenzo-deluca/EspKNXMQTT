#pragma once

#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "knxgate.h"

namespace esphome {
namespace knxgate {

// Longer than the API batch window (100 ms), which merges an immediate ON+OFF into a single OFF;
// shorter than the 400 ms minimum between two taps, so two pulses never overlap.
static const uint32_t DOUBLE_TAP_PULSE_MS = 250;

class KNXGateDoubleTap : public binary_sensor::BinarySensor, public Component, public KNXGateListener {
 public:
  void set_on(bool on) { this->on_ = on; }
  void setup() override { this->publish_initial_state(false); }

  void on_telegram(const Telegram &telegram) override {
    // Only ON/OFF commands are taps: a reply to a read is not a press of a wall switch.
    if (telegram.kind != Telegram::SWITCH || telegram.apci != APCI_WRITE || telegram.on != this->on_ || !this->detector_.tap(millis()))
      return;
    this->publish_state(true);
    this->set_timeout("off", DOUBLE_TAP_PULSE_MS, [this]() { this->publish_state(false); });
  }

 protected:
  bool on_{true};
  DoubleTapDetector detector_;
};

}  // namespace knxgate
}  // namespace esphome
