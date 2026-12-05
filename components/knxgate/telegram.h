#pragma once

// KNXgate telegram logic with no ESPHome dependencies, so tests/test_telegram.cpp can build it on the host.
//
// Frame layout (KNXgate manual and Vimar bus captures):
//   [0] control  [1-2] source device  [3-4] destination  [5] NPDU  [6] TPCI  [7] APCI/data ... [last] checksum
//   NPDU bit 7 = destination is a group address, bits 0-3 = data length. Frame size = 8 + data length.

#include <cstddef>
#include <cstdint>

namespace esphome {
namespace knxgate {

static const size_t MAX_FRAME = 15;  // "@r" and "@W" give the length in one hex digit
static const size_t SWITCH_TELEGRAM_SIZE = 9;
static const size_t STATE_READ_SIZE = 13;

// Physical address the gateway sends from. The Arduino firmware used it, so it is known to work on the bus.
static const uint16_t SOURCE_ADDRESS = 0x100B;

// KNX application service of a group telegram, high bits of byte 7
static const uint8_t APCI_READ = 0x00;      // GroupValueRead
static const uint8_t APCI_RESPONSE = 0x40;  // GroupValueResponse
static const uint8_t APCI_WRITE = 0x80;     // GroupValueWrite: a command (wall switch, Home Assistant)
static const uint8_t APCI_MASK = 0xC0;

inline uint8_t knx_checksum(const uint8_t *data, size_t len) {
  uint8_t crc = 0xFF;
  for (size_t i = 0; i < len; i++)
    crc ^= data[i];
  return crc;
}

// 1-bit group telegram, e.g. B4 10 0B 0B 25 E1 00 81 1E.
// apci_value: APCI_WRITE | 1 for ON, APCI_WRITE for OFF, APCI_READ to ask the group.
inline void build_group_telegram(uint16_t address, uint8_t apci_value, uint8_t out[SWITCH_TELEGRAM_SIZE]) {
  const uint8_t frame[] = {0xB4, SOURCE_ADDRESS >> 8, SOURCE_ADDRESS & 0xFF, uint8_t(address >> 8),
                           uint8_t(address & 0xFF), 0xE1, 0x00, apci_value};
  for (size_t i = 0; i < sizeof(frame); i++)
    out[i] = frame[i];
  out[8] = knx_checksum(out, 8);
}

inline void build_switch_telegram(uint16_t address, bool on, uint8_t out[SWITCH_TELEGRAM_SIZE]) {
  build_group_telegram(address, APCI_WRITE | (on ? 1 : 0), out);
}

// Relay state query of Vimar actuators: property read to the physical address
// of the actuator, object 0x00, property 0xCA, 1 element at <index>.
// e.g. relay 6: B0 10 0E 10 06 05 03 D5 00 CA 10 09 47 (sent there from 100E)
inline void build_state_read(uint16_t source, uint16_t device, uint16_t index, uint8_t out[STATE_READ_SIZE]) {
  const uint8_t frame[] = {0xB0, uint8_t(source >> 8), uint8_t(source & 0xFF), uint8_t(device >> 8),
                           uint8_t(device & 0xFF), 0x05, 0x03, 0xD5, 0x00, 0xCA,
                           uint8_t(0x10 | ((index >> 8) & 0x0F)), uint8_t(index & 0xFF)};
  for (size_t i = 0; i < sizeof(frame); i++)
    out[i] = frame[i];
  out[12] = knx_checksum(out, 12);
}

struct Telegram {
  enum Kind : uint8_t {
    OTHER,        // valid frame of no interest (dimming step, scene learn, configuration, ...)
    SWITCH,       // 1-bit value on a group address: address, apci, on
    SCENE,        // scene activation on a group address, e.g. B4 10 0C 0F 01 E2 00 80 01 3A
    RELAY_STATE,  // reply to build_state_read: address = actuator, index, on
  };
  Kind kind;
  bool group;        // destination is a group address
  uint16_t address;  // destination group (SWITCH, OTHER) or source actuator (RELAY_STATE)
  uint16_t index;    // RELAY_STATE only
  uint8_t apci;      // SWITCH only
  bool on;

  // A value that tells the state: a command, a group response or a relay state
  bool has_state() const { return this->kind == RELAY_STATE || (this->kind == SWITCH && this->apci != APCI_READ); }
};

// Reply to "@r": one byte with the frame length, then the frame. False for a wrong length or checksum.
inline bool parse_reply(const uint8_t *reply, size_t len, Telegram *out) {
  if (len < 9 || reply[0] != len - 1 || len - 1 > MAX_FRAME)
    return false;
  const uint8_t *frame = reply + 1;
  const size_t frame_len = len - 1;
  if (knx_checksum(frame, frame_len - 1) != frame[frame_len - 1])
    return false;
  // Standard frame: B4 normal priority, B0 system, BC low; 9x is the same frame repeated on the bus
  if ((frame[0] & 0xD3) != 0x90 || frame_len != 8u + (frame[5] & 0x0F))
    return false;

  out->group = frame[5] & 0x80;
  out->address = (frame[3] << 8) | frame[4];
  out->index = 0;
  out->apci = frame[7] & APCI_MASK;
  out->on = frame[7] & 0x01;
  out->kind = Telegram::OTHER;

  // 1-bit value only: on a dimming-control address 0x89/0x88 are step commands, not ON/OFF
  if (out->group && frame_len == SWITCH_TELEGRAM_SIZE && frame[6] == 0x00 && (frame[7] & 0x3E) == 0) {
    out->kind = Telegram::SWITCH;
  } else if (out->group && frame_len == 10 && frame[6] == 0x00 && frame[7] == APCI_WRITE &&
             (frame[8] & 0x80) == 0) {
    // Scene control: bit 7 of the data byte set is "learn" (store the scene), not an activation
    out->kind = Telegram::SCENE;
  } else if (!out->group && frame_len == 14 && (frame[6] & 0x03) == 0x03 && frame[7] == 0xD6 && frame[8] == 0x00 &&
             frame[9] == 0xCA) {
    out->kind = Telegram::RELAY_STATE;
    out->address = (frame[1] << 8) | frame[2];
    out->index = ((frame[10] & 0x0F) << 8) | frame[11];
    out->on = frame[12] & 0x01;
  }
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
