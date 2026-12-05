#pragma once

// KNXgate telegram logic with no ESPHome dependencies, so tests/test_telegram.cpp can build it on the host.

#include <cstddef>
#include <cstdint>

namespace esphome {
namespace knxgate {

static const size_t SWITCH_TELEGRAM_SIZE = 9;

// KNX application service, high bits of the last data byte
static const uint8_t APCI_READ = 0x00;      // GroupValueRead: asks the actuator for its state
static const uint8_t APCI_RESPONSE = 0x40;  // GroupValueResponse: the reply to a read
static const uint8_t APCI_WRITE = 0x80;     // GroupValueWrite: a command (wall switch, Home Assistant)
static const uint8_t APCI_MASK = 0xC0;

inline uint8_t knx_checksum(const uint8_t *data, size_t len) {
  uint8_t crc = 0xFF;
  for (size_t i = 0; i < len; i++)
    crc ^= data[i];
  return crc;
}

// 1-bit group telegram, e.g. B4 10 0B 0B 25 E1 00 81 1E: the frame the Arduino firmware sent, source 100B included.
// apci_value: APCI_WRITE | 1 for ON, APCI_WRITE for OFF, APCI_READ to ask the state.
inline void build_group_telegram(uint16_t address, uint8_t apci_value, uint8_t out[SWITCH_TELEGRAM_SIZE]) {
  out[0] = 0xB4;
  out[1] = 0x10;
  out[2] = 0x0B;
  out[3] = address >> 8;
  out[4] = address & 0xFF;
  out[5] = 0xE1;
  out[6] = 0x00;
  out[7] = apci_value;
  out[8] = knx_checksum(out, 8);
}

inline void build_switch_telegram(uint16_t address, bool on, uint8_t out[SWITCH_TELEGRAM_SIZE]) {
  build_group_telegram(address, APCI_WRITE | (on ? 1 : 0), out);
}

struct Telegram {
  uint16_t address;
  uint8_t apci;       // APCI_READ, APCI_RESPONSE or APCI_WRITE
  bool on;            // lowest bit of the value
  bool group_switch;  // 9-byte B4 frame: the only kind the Arduino firmware read as a switch state

  // A value that tells the state of the group: a command or the reply to a read
  bool has_state() const { return this->group_switch && this->apci != APCI_READ; }
};

// Reply to "@r": one count byte, then a 9-byte (ON/OFF) or 10-byte (scene) telegram.
inline bool parse_reply(const uint8_t *reply, size_t len, Telegram *out) {
  if (len != 10 && len != 11)
    return false;
  const uint8_t *frame = reply + 1;
  size_t frame_len = len - 1;
  if (knx_checksum(frame, frame_len - 1) != frame[frame_len - 1])
    return false;
  out->address = (frame[3] << 8) | frame[4];
  out->apci = frame[7] & APCI_MASK;
  out->on = frame[7] & 0x01;
  out->group_switch = frame_len == SWITCH_TELEGRAM_SIZE && frame[0] == 0xB4;
  return true;
}

// Timing rules of the MQTT client that used to do this (client.py): a second tap 400..2500 ms after
// the first is a double tap, anything within 300 ms is a bounce or a bus repetition.
struct DoubleTapDetector {
  bool armed{false};
  uint32_t last{0};

  bool tap(uint32_t now) {
    if (!this->armed) {
      this->armed = true;
      this->last = now;
      return false;
    }
    uint32_t elapsed = now - this->last;
    if (elapsed > 400 && elapsed < 2500) {
      this->armed = false;
      return true;
    }
    if (elapsed > 300)
      this->last = now;
    return false;
  }
};

}  // namespace knxgate
}  // namespace esphome
