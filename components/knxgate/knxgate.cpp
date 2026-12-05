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
// Polls between two state queries at start, to collect the reply before the next query
static const uint32_t POLLS_PER_READ = 3;

static const char *value_text(const Telegram &telegram) {
  if (telegram.kind == Telegram::SCENE)
    return "scene";
  if (telegram.kind != Telegram::SWITCH)
    return "other";
  if (telegram.apci == APCI_READ)
    return "READ";
  return telegram.on ? "ON" : "OFF";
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
    const Command command = this->queue_.front();
    this->queue_.erase(this->queue_.begin());
    // "@W", length, frame. The Arduino firmware also sent one trailing 0x00 (its loop ran one byte
    // too far); kept because that is what works on the hardware.
    uint8_t out[3 + MAX_FRAME + 1] = {'@', 'W', command.len};
    memcpy(out + 3, command.frame, command.len);
    out[3 + command.len] = 0x00;
    this->write_spaced_(out, command.len + 4);
    this->sent_++;
    char hex[format_hex_pretty_size(MAX_FRAME)];
    format_hex_pretty_to(hex, sizeof(hex), command.frame, command.len, ' ');
    ESP_LOGD(TAG, "TX >> [%s]", hex);
#ifdef USE_MQTT
    this->trace_("TX >>", command.frame, command.len);
#endif
    return;
  }

  if (this->polls_ % POLLS_PER_READ == 0)
    this->read_next_state_();  // sent on the next tick

  this->polls_++;
  this->write_spaced_(reinterpret_cast<const uint8_t *>("@r"), 2);
}

// Queues the state query of the next entity that has a relay. One per call, so that the replies come
// between polls and a large configuration cannot fill the queue.
void KNXGate::read_next_state_() {
  while (this->read_index_ < this->listeners_.size()) {
    const KNXGateListener *listener = this->listeners_[this->read_index_++];
    if (listener->get_state_device() != 0) {
      this->send_state_read(listener->get_state_device(), listener->get_state_index());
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
    if (listener->matches(telegram)) {
      known = true;
      listener->on_telegram(telegram);
    }
  }
  if (telegram.kind == Telegram::RELAY_STATE) {
    ESP_LOGI(TAG, "Relay %04X index %03X is %s%s", telegram.address, telegram.index, ONOFF(telegram.on),
             known ? "" : " (no switch has this state_device and state_index)");
  } else if (!known && telegram.group) {
    // Replaces the runtime discovery of the Arduino firmware: copy these addresses into the YAML.
    ESP_LOGI(TAG, "Unconfigured group address %04X: %s", telegram.address, value_text(telegram));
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

bool KNXGate::send_switch(uint16_t address, bool on) {
  uint8_t frame[SWITCH_TELEGRAM_SIZE];
  build_switch_telegram(address, on, frame);
  return this->queue_frame_(frame, sizeof(frame));
}

bool KNXGate::send_group_read(uint16_t address) {
  uint8_t frame[SWITCH_TELEGRAM_SIZE];
  build_group_telegram(address, APCI_READ, frame);
  return this->queue_frame_(frame, sizeof(frame));
}

bool KNXGate::send_state_read(uint16_t device, uint16_t index) {
  uint8_t frame[STATE_READ_SIZE];
  build_state_read(SOURCE_ADDRESS, device, index, frame);
  return this->queue_frame_(frame, sizeof(frame));
}

bool KNXGate::queue_frame_(const uint8_t *frame, size_t len) {
  if (this->queue_.size() >= MAX_QUEUE) {
    this->dropped_++;
    ESP_LOGW(TAG, "Command queue full, dropping a telegram to %02X%02X", frame[3], frame[4]);
    return false;
  }
  Command command{uint8_t(len), {}};
  memcpy(command.frame, frame, len);
  this->queue_.push_back(command);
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

// <prefix>/cmd/bus_trace ON|OFF, <prefix>/cmd/send/<group> ON|OFF, <prefix>/cmd/read/<group>,
// <prefix>/cmd/state/<device> <index in hex>, <prefix>/cmd/diag (any payload)
void KNXGate::on_mqtt_command_(const std::string &topic, const std::string &payload) {
  const std::string base = mqtt::global_mqtt_client->get_topic_prefix() + "/cmd/";
  if (topic.compare(0, base.size(), base) != 0)
    return;
  const std::string command = topic.substr(base.size());
  const ParseOnOffState state = parse_on_off(payload.c_str());
  const bool on_off = state == PARSE_ON || state == PARSE_OFF;
  const size_t slash = command.find('/');
  const std::string action = command.substr(0, slash);
  uint16_t address = 0;
  const bool has_address = slash != std::string::npos && parse_address(command.c_str() + slash + 1, &address);
  char *end = nullptr;
  const unsigned long index = strtoul(payload.c_str(), &end, 16);
  const bool has_index = !payload.empty() && *end == '\0' && index <= 0xFFF;

  if (command == "diag") {
    this->publish_diagnostics_();
  } else if (command == "bus_trace" && on_off) {
    this->bus_trace_ = state == PARSE_ON;
    ESP_LOGI(TAG, "Bus trace %s", ONOFF(this->bus_trace_));
  } else if (action == "send" && has_address && on_off) {
    ESP_LOGI(TAG, "MQTT command: send %04X %s", address, ONOFF(state == PARSE_ON));
    this->send_switch(address, state == PARSE_ON);
  } else if (action == "read" && has_address) {
    ESP_LOGI(TAG, "MQTT command: group read %04X", address);
    this->send_group_read(address);
  } else if (action == "state" && has_address && has_index) {
    ESP_LOGI(TAG, "MQTT command: state of relay %04X index %03X", address, (unsigned) index);
    this->send_state_read(address, index);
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
