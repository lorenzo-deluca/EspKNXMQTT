// Unit test for components/knxgate/telegram.h. It runs on the computer, not on the ESP.
//   g++ -std=c++17 -Wall -Wextra -o /tmp/test_telegram tests/test_telegram.cpp && /tmp/test_telegram

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>

#include "../components/knxgate/telegram.h"

using namespace esphome::knxgate;

int main() {
  // Frames below are the bus captures quoted in the Arduino firmware (KNX.ino).
  const uint8_t on_reply[] = {0x09, 0xB4, 0x10, 0x0B, 0x0B, 0x25, 0xE1, 0x00, 0x81, 0x1E};
  const uint8_t scene_reply[] = {0x0A, 0xB4, 0x10, 0x07, 0x0F, 0x05, 0xE2, 0x00, 0x80, 0x05, 0x31};

  uint8_t out[SWITCH_TELEGRAM_SIZE];
  build_switch_telegram(0x0B25, true, out);
  assert(memcmp(out, on_reply + 1, SWITCH_TELEGRAM_SIZE) == 0);

  Telegram t;
  assert(parse_reply(on_reply, sizeof(on_reply), &t));
  assert(t.address == 0x0B25 && t.on && t.group_switch);

  uint8_t off_reply[1 + SWITCH_TELEGRAM_SIZE] = {0x09};
  build_switch_telegram(0x0B25, false, off_reply + 1);
  assert(parse_reply(off_reply, sizeof(off_reply), &t));
  assert(t.address == 0x0B25 && !t.on && t.group_switch);

  // Read request and replies (KNX GroupValueRead / GroupValueResponse)
  build_group_telegram(0x0B25, APCI_READ, out);
  const uint8_t read_frame[] = {0xB4, 0x10, 0x0B, 0x0B, 0x25, 0xE1, 0x00, 0x00, 0x9F};
  assert(memcmp(out, read_frame, SWITCH_TELEGRAM_SIZE) == 0);
  uint8_t reply[1 + SWITCH_TELEGRAM_SIZE] = {0x09};
  build_group_telegram(0x0B25, APCI_RESPONSE | 1, reply + 1);
  assert(parse_reply(reply, sizeof(reply), &t));
  assert(t.apci == APCI_RESPONSE && t.on && t.has_state());  // the Arduino firmware read this as OFF
  build_group_telegram(0x0B25, APCI_READ, reply + 1);
  assert(parse_reply(reply, sizeof(reply), &t));
  assert(t.apci == APCI_READ && !t.has_state());  // a read request is not a state
  assert(parse_reply(on_reply, sizeof(on_reply), &t) && t.apci == APCI_WRITE && t.has_state());

  // A scene is a valid telegram but not a switch state; client.py counted it as an OFF tap.
  assert(parse_reply(scene_reply, sizeof(scene_reply), &t));
  assert(t.address == 0x0F05 && !t.on && !t.group_switch && !t.has_state());

  // Rejected: wrong length, corrupted byte.
  assert(!parse_reply(on_reply, sizeof(on_reply) - 1, &t));
  uint8_t corrupted[sizeof(on_reply)];
  memcpy(corrupted, on_reply, sizeof(on_reply));
  corrupted[8] = 0x80;
  assert(!parse_reply(corrupted, sizeof(corrupted), &t));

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
