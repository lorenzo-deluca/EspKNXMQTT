#pragma once

#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "knxgate.h"

namespace esphome {
namespace knxgate {

// Longer than the API batch window (100 ms), which merges an immediate ON+OFF into a single OFF;
// shorter than the 400 ms minimum between two taps, so two pulses never overlap.
static const uint32_t PULSE_MS = 250;

// Pulse on a double tap of the same ON or OFF command, or on a scene activation
class KNXGatePulse : public binary_sensor::BinarySensor, public Component, public KNXGateListener {
 public:
  void set_on(bool on) { this->on_ = on; }
  void set_scene(bool scene) { this->scene_ = scene; }
  void setup() override { this->publish_initial_state(false); }

  void on_telegram(const Telegram &telegram) override {
    if (this->scene_) {
      if (telegram.kind == Telegram::SCENE)
        this->pulse_();
      return;
    }
    // Only ON/OFF commands are taps: a reply to a read is not a press of a wall switch.
    if (telegram.kind != Telegram::SWITCH || telegram.apci != APCI_WRITE || telegram.on != this->on_ || !this->detector_.tap(millis()))
      return;
    this->pulse_();
  }

 protected:
  void pulse_() {
    this->publish_state(true);
    this->set_timeout("off", PULSE_MS, [this]() { this->publish_state(false); });
  }

  bool on_{true};
  bool scene_{false};
  DoubleTapDetector detector_;
};

}  // namespace knxgate
}  // namespace esphome
