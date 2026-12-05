#include "knxgate.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#ifdef USE_MQTT
#include "esphome/components/mqtt/mqtt_client.h"
#endif

namespace esphome {
namespace knxgate {

static const char *const TAG = "knxgate";

// Timings and sizes the Arduino firmware ran with on a real KNXgate; not re-tuned.
static const uint32_t STARTUP_DELAY_MS = 10000;
static const uint32_t INIT_STEP_DELAY_MS = 50;
static const uint32_t BYTE_GAP_US = 100;
static const size_t MAX_QUEUE = 32;
static const size_t MAX_REPLY = 32;
static const size_t MAX_UNKNOWN = 16;
// Polls between two reads at start, to collect the replies before the next read
static const uint32_t POLLS_PER_READ = 3;

static const char *value_text(uint8_t apci_value) {
  if ((apci_value & APCI_MASK) == APCI_READ)
    return "READ";
  return (apci_value & 0x01) ? "ON" : "OFF";
}

// query, LED low-frequency ("@" then 0xF0), hex mode, clear @A and @B filters, filter ACKs, "@c", clear buffer
static const char *const INIT_SEQUENCE[] = {"@q", "@", "\xF0", "@MX", "@A0", "@B0", "@F2", "@c", "@b"};
static const uint8_t INIT_STEPS = sizeof(INIT_SEQUENCE) / sizeof(INIT_SEQUENCE[0]);

void KNXGate::setup() {
  this->set_timeout(STARTUP_DELAY_MS, [this]() { this->run_init_step_(); });
#ifdef USE_MQTT
  if (mqtt::global_mqtt_client != nullptr) {
    mqtt::global_mqtt_client->subscribe(
        mqtt::global_mqtt_client->get_topic_prefix() + "/cmd/#",
        [this](const std::string &topic, const std::string &payload) { this->on_mqtt_command_(topic, payload); });
  }
#endif
}

void KNXGate::run_init_step_() {
  const char *command = INIT_SEQUENCE[this->init_step_++];
  this->write_spaced_(reinterpret_cast<const uint8_t *>(command), strlen(command));
  if (this->init_step_ < INIT_STEPS) {
    this->set_timeout(INIT_STEP_DELAY_MS, [this]() { this->run_init_step_(); });
  } else {
    ESP_LOGI(TAG, "KNXgate initialized");
    if (!this->read_on_start_)
      this->read_index_ = this->listeners_.size();
  }
}

void KNXGate::write_spaced_(const uint8_t *data, size_t len) {
  for (size_t i = 0; i < len; i++) {
    this->write_byte(data[i]);
    delayMicroseconds(BYTE_GAP_US);
  }
}

void KNXGate::update() {
  if (this->init_step_ < INIT_STEPS)
    return;

  // Whatever arrived since the previous tick is the reply to the previous command.
  uint8_t reply[MAX_REPLY];
  size_t len = 0;
  uint8_t byte;
  while (this->available() && this->read_byte(&byte)) {
    this->rx_bytes_++;
    if (len < sizeof(reply))
      reply[len++] = byte;
  }
  if (len > 4)
    this->handle_reply_(reply, len);

  if (!this->queue_.empty()) {
    Command command = this->queue_.front();
    this->queue_.erase(this->queue_.begin());
    // "@W", length, telegram. The Arduino firmware also sent one trailing 0x00 (its loop ran one byte
    // too far); kept until it is checked on hardware whether the gate needs it.
    uint8_t out[3 + SWITCH_TELEGRAM_SIZE + 1] = {'@', 'W', SWITCH_TELEGRAM_SIZE};
    build_group_telegram(command.address, command.apci_value, out + 3);
    this->write_spaced_(out, sizeof(out));
    this->sent_++;
    ESP_LOGD(TAG, "TX >> %04X %s", command.address, value_text(command.apci_value));
#ifdef USE_MQTT
    this->trace_("TX >>", out + 3, SWITCH_TELEGRAM_SIZE);
#endif
    return;
  }

  if (this->polls_ % POLLS_PER_READ == 0)
    this->read_next_state_();  // sent on the next tick

  this->polls_++;
  this->write_spaced_(reinterpret_cast<const uint8_t *>("@r"), 2);
}

// Queues a read for the next configured address that is not read yet. One per call, so that the replies
// come between polls and a large configuration cannot fill the queue.
void KNXGate::read_next_state_() {
  while (this->read_index_ < this->listeners_.size()) {
    const uint16_t address = this->listeners_[this->read_index_++]->get_address();
    bool already_read = false;
    for (size_t i = 0; i + 1 < this->read_index_; i++)
      already_read |= this->listeners_[i]->get_address() == address;
    if (!already_read) {
      this->send_read(address);
      return;
    }
  }
}

void KNXGate::handle_reply_(const uint8_t *data, size_t len) {
  char hex[format_hex_pretty_size(MAX_REPLY)];
  format_hex_pretty_to(hex, sizeof(hex), data, len, ' ');
  ESP_LOGD(TAG, "RX << [%s]", hex);
#ifdef USE_MQTT
  this->trace_("RX <<", data, len);
#endif

  Telegram telegram;
  if (!parse_reply(data, len, &telegram)) {
    this->invalid_++;
    return;
  }
  this->telegrams_++;
  this->last_telegram_ms_ = millis();

  bool known = false;
  for (auto *listener : this->listeners_) {
    if (listener->get_address() == telegram.address) {
      known = true;
      listener->on_telegram(telegram);
    }
  }
  // Replaces the runtime discovery of the Arduino firmware: copy these addresses into the YAML.
  if (!known) {
    ESP_LOGI(TAG, "Unconfigured group address %04X: %s", telegram.address,
             telegram.group_switch ? value_text(telegram.apci | telegram.on) : "scene or other");
    this->remember_unknown_(telegram.address);
  }
}

void KNXGate::remember_unknown_(uint16_t address) {
  for (uint16_t seen : this->unknown_) {
    if (seen == address)
      return;
  }
  if (this->unknown_.size() < MAX_UNKNOWN)
    this->unknown_.push_back(address);
}

bool KNXGate::queue_telegram_(uint16_t address, uint8_t apci_value) {
  if (this->queue_.size() >= MAX_QUEUE) {
    this->dropped_++;
    ESP_LOGW(TAG, "Command queue full, dropping %04X %s", address, value_text(apci_value));
    return false;
  }
  this->queue_.push_back({address, apci_value});
  return true;
}

#ifdef USE_MQTT
// Exactly four hexadecimal digits, as in the YAML
static bool parse_address(const char *text, uint16_t *address) {
  for (int i = 0; i < 4; i++) {
    if (!isxdigit(static_cast<unsigned char>(text[i])))
      return false;
  }
  if (text[4] != '\0')
    return false;
  *address = strtoul(text, nullptr, 16);
  return true;
}

// <prefix>/cmd/bus_trace ON|OFF, <prefix>/cmd/send/<address> ON|OFF, <prefix>/cmd/read/<address>,
// <prefix>/cmd/diag (any payload)
void KNXGate::on_mqtt_command_(const std::string &topic, const std::string &payload) {
  const std::string base = mqtt::global_mqtt_client->get_topic_prefix() + "/cmd/";
  if (topic.compare(0, base.size(), base) != 0)
    return;
  const std::string command = topic.substr(base.size());
  const ParseOnOffState state = parse_on_off(payload.c_str());
  uint16_t address;

  if (command == "diag") {
    this->publish_diagnostics_();
  } else if (command == "bus_trace" && (state == PARSE_ON || state == PARSE_OFF)) {
    this->bus_trace_ = state == PARSE_ON;
    ESP_LOGI(TAG, "Bus trace %s", ONOFF(this->bus_trace_));
  } else if (command.size() == 9 && command[4] == '/' && parse_address(command.c_str() + 5, &address)) {
    const std::string action = command.substr(0, 4);
    if (action == "read") {
      ESP_LOGI(TAG, "MQTT command: read %04X", address);
      this->send_read(address);
    } else if (action == "send" && (state == PARSE_ON || state == PARSE_OFF)) {
      ESP_LOGI(TAG, "MQTT command: send %04X %s", address, ONOFF(state == PARSE_ON));
      this->send_switch(address, state == PARSE_ON);
    } else {
      ESP_LOGW(TAG, "Unknown MQTT command '%s' with payload '%s'", command.c_str(), payload.c_str());
    }
  } else {
    ESP_LOGW(TAG, "Unknown MQTT command '%s' with payload '%s'", command.c_str(), payload.c_str());
  }
}

void KNXGate::publish_diagnostics_() {
  char unknown[MAX_UNKNOWN * 7 + 1] = "";
  size_t pos = 0;
  for (uint16_t address : this->unknown_)
    pos += snprintf(unknown + pos, sizeof(unknown) - pos, "%s\"%04X\"", pos == 0 ? "" : ",", address);

  char last[12] = "null";
  if (this->telegrams_ > 0)
    snprintf(last, sizeof(last), "%u", (unsigned) ((millis() - this->last_telegram_ms_) / 1000));

  char json[400];
  snprintf(json, sizeof(json),
           "{\"uptime_s\":%u,\"gate_ready\":%s,\"entities\":%u,\"polls\":%u,\"rx_bytes\":%u,\"telegrams\":%u,"
           "\"invalid\":%u,\"sent\":%u,\"dropped\":%u,\"last_telegram_s\":%s,\"bus_trace\":%s,\"unknown\":[%s]}",
           (unsigned) (millis() / 1000), this->init_step_ >= INIT_STEPS ? "true" : "false",
           (unsigned) this->listeners_.size(), (unsigned) this->polls_, (unsigned) this->rx_bytes_,
           (unsigned) this->telegrams_, (unsigned) this->invalid_, (unsigned) this->sent_, (unsigned) this->dropped_,
           last, this->bus_trace_ ? "true" : "false", unknown);
  mqtt::global_mqtt_client->publish(mqtt::global_mqtt_client->get_topic_prefix() + "/diag", json);
}

// Same text as the Arduino firmware on knxhome/bus, so existing consumers can read it.
void KNXGate::trace_(const char *direction, const uint8_t *data, size_t len) {
  if (!this->bus_trace_ || mqtt::global_mqtt_client == nullptr)
    return;
  char hex[MAX_REPLY * 2 + 1];
  format_hex_pretty_to(hex, sizeof(hex), data, len, '\0');
  char line[100];
  snprintf(line, sizeof(line), "%s [%s] len = %u", direction, hex, (unsigned) (len * 2));
  mqtt::global_mqtt_client->publish(mqtt::global_mqtt_client->get_topic_prefix() + "/bus", line);
}
#endif

void KNXGate::dump_config() {
  ESP_LOGCONFIG(TAG, "KNXgate: %u entities", (unsigned) this->listeners_.size());
  LOG_UPDATE_INTERVAL(this);
}

}  // namespace knxgate
}  // namespace esphome
