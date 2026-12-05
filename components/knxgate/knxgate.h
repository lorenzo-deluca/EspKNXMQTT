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
  virtual void on_telegram(const Telegram &telegram) = 0;

 protected:
  uint16_t address_{0};
};

class KNXGate : public PollingComponent, public uart::UARTDevice {
 public:
  void setup() override;
  void update() override;
  void dump_config() override;

  void register_listener(KNXGateListener *listener) { this->listeners_.push_back(listener); }
  void set_read_on_start(bool read_on_start) { this->read_on_start_ = read_on_start; }
  // false when the command queue is full and the command was dropped
  bool send_switch(uint16_t address, bool on) { return this->queue_telegram_(address, APCI_WRITE | (on ? 1 : 0)); }
  // Asks the actuators of the group for their state; the reply updates the entities.
  bool send_read(uint16_t address) { return this->queue_telegram_(address, APCI_READ); }

 protected:
  struct Command {
    uint16_t address;
    uint8_t apci_value;
  };

  void run_init_step_();
  void write_spaced_(const uint8_t *data, size_t len);
  void handle_reply_(const uint8_t *data, size_t len);
  void remember_unknown_(uint16_t address);
  bool queue_telegram_(uint16_t address, uint8_t apci_value);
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
  size_t read_index_{0};  // next listener to read at start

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
