// Unit test for components/knxgate/telegram.h. It runs on the computer, not on the ESP.
//   g++ -std=c++17 -Wall -Wextra -o /tmp/test_telegram tests/test_telegram.cpp && /tmp/test_telegram
// The frames are captures from a Vimar By-me bus and from the Arduino firmware.

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>

#include "../components/knxgate/telegram.h"

using namespace esphome::knxgate;

// "@r" reply for a captured frame: length byte, then the frame
static std::vector<uint8_t> reply(std::initializer_list<uint8_t> frame) {
  std::vector<uint8_t> out{uint8_t(frame.size())};
  out.insert(out.end(), frame);
  return out;
}

static bool parse(const std::vector<uint8_t> &r, Telegram *t) { return parse_reply(r.data(), r.size(), t); }

int main() {
  Telegram t;

  // Group ON/OFF, as the Arduino firmware sent and read it
  uint8_t out[STATE_READ_SIZE];
  build_switch_telegram(0x0B25, true, out);
  const uint8_t on_0b25[] = {0xB4, 0x10, 0x0B, 0x0B, 0x25, 0xE1, 0x00, 0x81, 0x1E};
  assert(memcmp(out, on_0b25, SWITCH_TELEGRAM_SIZE) == 0);
  assert(parse(reply({0xB4, 0x10, 0x0E, 0x0B, 0x21, 0xE1, 0x00, 0x81, 0x1F}), &t));
  assert(t.kind == Telegram::SWITCH && t.group && t.address == 0x0B21 && t.on && t.apci == APCI_WRITE && t.has_state());
  assert(parse(reply({0xB4, 0x10, 0x0E, 0x0B, 0x41, 0xE1, 0x00, 0x80, 0x7E}), &t));
  assert(t.kind == Telegram::SWITCH && t.address == 0x0B41 && !t.on);

  // Repetition on the bus (control byte 94): same value
  assert(parse(reply({0x94, 0x10, 0x16, 0x0B, 0x51, 0xE1, 0x00, 0x81, 0x57}), &t));
  assert(t.kind == Telegram::SWITCH && t.address == 0x0B51 && t.on);

  // Dimming step on the second address of a dimmer: not an ON/OFF value
  assert(parse(reply({0xB4, 0x10, 0x16, 0x0B, 0x52, 0xE1, 0x00, 0x89, 0x7C}), &t));
  assert(t.kind == Telegram::OTHER && !t.has_state());

  // Scene activation (2 data bytes), and the learn telegram of a scene configuration
  assert(parse(reply({0xB4, 0x10, 0x0C, 0x0F, 0x01, 0xE2, 0x00, 0x80, 0x01, 0x3A}), &t));
  assert(t.kind == Telegram::SCENE && t.group && t.address == 0x0F01 && !t.has_state());
  assert(parse(reply({0xB0, 0x10, 0x01, 0x0F, 0x05, 0xE2, 0x00, 0x80, 0xC5, 0xF3}), &t));
  assert(t.kind == Telegram::OTHER && t.address == 0x0F05);

  // LED configuration to device 1003: 9 bytes like a switch, but to a physical address
  assert(parse(reply({0xB4, 0x10, 0x01, 0x10, 0x03, 0x61, 0x03, 0x80, 0xAB}), &t));
  assert(t.kind == Telegram::OTHER && !t.group);

  // Group read and response
  build_group_telegram(0x0B25, APCI_READ, out);
  assert(out[7] == 0x00 && out[8] == knx_checksum(out, 8));
  std::vector<uint8_t> r{9};
  r.insert(r.end(), out, out + SWITCH_TELEGRAM_SIZE);
  assert(parse(r, &t) && t.kind == Telegram::SWITCH && t.apci == APCI_READ && !t.has_state());
  build_group_telegram(0x0B25, APCI_RESPONSE | 1, r.data() + 1);
  assert(parse(r, &t) && t.apci == APCI_RESPONSE && t.on && t.has_state());

  // Relay state query: request and replies of relay 6 and relay 8
  build_state_read(0x100E, 0x1006, 0x009, out);
  const uint8_t read_relay6[] = {0xB0, 0x10, 0x0E, 0x10, 0x06, 0x05, 0x03, 0xD5, 0x00, 0xCA, 0x10, 0x09, 0x47};
  assert(memcmp(out, read_relay6, STATE_READ_SIZE) == 0);
  build_state_read(0x100E, 0x1008, 0x001, out);
  assert(out[12] == 0x41);
  assert(parse(reply({0xB0, 0x10, 0x06, 0x10, 0x0E, 0x66, 0x03, 0xD6, 0x00, 0xCA, 0x10, 0x09, 0x01, 0x26}), &t));
  assert(t.kind == Telegram::RELAY_STATE && t.address == 0x1006 && t.index == 0x009 && t.on && t.has_state());
  assert(parse(reply({0xB0, 0x10, 0x08, 0x10, 0x0E, 0x66, 0x03, 0xD6, 0x00, 0xCA, 0x10, 0x01, 0x00, 0x21}), &t));
  assert(t.kind == Telegram::RELAY_STATE && t.address == 0x1008 && t.index == 0x001 && !t.on);
  // The request itself is not a state
  assert(parse(reply({0xB0, 0x10, 0x0E, 0x10, 0x06, 0x05, 0x03, 0xD5, 0x00, 0xCA, 0x10, 0x09, 0x47}), &t));
  assert(t.kind == Telegram::OTHER);

  // Rejected: corrupted byte, length byte that does not agree, too short, empty reply
  assert(!parse(reply({0xB4, 0x10, 0x0E, 0x0B, 0x21, 0xE1, 0x00, 0x80, 0x1F}), &t));
  std::vector<uint8_t> bad = reply({0xB4, 0x10, 0x0E, 0x0B, 0x21, 0xE1, 0x00, 0x81, 0x1F});
  bad[0] = 0x0A;
  assert(!parse(bad, &t));
  assert(!parse({0x00}, &t));
  assert(!parse(reply({0xB4, 0x10, 0x0E, 0x0B, 0x21, 0xE1, 0x00, 0x81}), &t));

  // Double tap, same thresholds as client.py.
  DoubleTapDetector d;
  assert(!d.tap(1000));  // first tap
  assert(!d.tap(1200));  // 200 ms: bounce, ignored, the window still starts at 1000
  assert(d.tap(1500));   // 500 ms after the first tap: double
  assert(!d.tap(2000));  // starts over after a double
  assert(!d.tap(2350));  // 350 ms: too fast, restarts the window
  assert(!d.tap(4850));  // exactly 2500 ms: too slow, restarts the window
  assert(d.tap(5251));   // 401 ms: double

  // millis() rollover between the two taps
  DoubleTapDetector w;
  assert(!w.tap(0xFFFFFF00u));
  assert(w.tap(0xFFFFFF00u + 600));

  puts("OK");
  return 0;
}
