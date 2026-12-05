#pragma once

#include <string>
#include <vector>

#include "esphome/components/uart/uart.h"
#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "telegram.h"

namespace esphome {
namespace knxgate {

class KNXGateListener {
 public:
  void set_address(uint16_t address) { this->address_ = address; }
  uint16_t get_address() const { return this->address_; }
  // Relay that drives the group address, for the state query at start
  void set_state_relay(uint16_t device, uint16_t index) {
    this->state_device_ = device;
    this->state_index_ = index;
  }
  uint16_t get_state_device() const { return this->state_device_; }
  uint16_t get_state_index() const { return this->state_index_; }
  bool matches(const Telegram &telegram) const {
    if (telegram.kind == Telegram::RELAY_STATE)
      return this->state_device_ != 0 && telegram.address == this->state_device_ &&
             telegram.index == this->state_index_;
    return telegram.group && telegram.address == this->address_;
  }
  virtual void on_telegram(const Telegram &telegram) = 0;

 protected:
  uint16_t address_{0};
  uint16_t state_device_{0};  // 0: no relay configured
  uint16_t state_index_{0};
};

class KNXGate : public PollingComponent, public uart::UARTDevice {
 public:
  void setup() override;
  void update() override;
  void dump_config() override;

  void register_listener(KNXGateListener *listener) { this->listeners_.push_back(listener); }
  void set_read_on_start(bool read_on_start) { this->read_on_start_ = read_on_start; }
  // false when the command queue is full and the command was dropped
  bool send_switch(uint16_t address, bool on);
  // KNX GroupValueRead. Not tested on a Vimar bus: only from MQTT, to find out if the actuators reply.
  bool send_group_read(uint16_t address);
  // Vimar relay state query; the reply updates the entities with the same state_device and state_index.
  bool send_state_read(uint16_t device, uint16_t index);

 protected:
  struct Command {
    uint8_t len;
    uint8_t frame[MAX_FRAME];
  };

  void run_init_step_();
  void write_spaced_(const uint8_t *data, size_t len);
  void handle_reply_(const uint8_t *data, size_t len);
  void remember_unknown_(uint16_t address);
  bool queue_frame_(const uint8_t *frame, size_t len);
  void read_next_state_();
#ifdef USE_MQTT
  void on_mqtt_command_(const std::string &topic, const std::string &payload);
  void publish_diagnostics_();
  void trace_(const char *direction, const uint8_t *data, size_t len);
#endif

  std::vector<KNXGateListener *> listeners_;
  std::vector<Command> queue_;
  uint8_t init_step_{0};
  bool read_on_start_{true};
  size_t read_index_{0};  // next listener to query at start

  // Diagnostics, published on <prefix>/diag
  bool bus_trace_{false};
  uint32_t polls_{0};
  uint32_t rx_bytes_{0};
  uint32_t telegrams_{0};
  uint32_t invalid_{0};
  uint32_t sent_{0};
  uint32_t dropped_{0};
  uint32_t last_telegram_ms_{0};
  std::vector<uint16_t> unknown_;
};

}  // namespace knxgate
}  // namespace esphome
