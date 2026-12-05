#!/usr/bin/env python3
"""Bench test for the knxgate component. This computer does the work of the KNXgate.

Refer to README.md, section "Bench test", for the connections and the commands.
The test sends telegrams to the ESP as replies to "@r". It reads the telegrams that the ESP sends with "@W".
It reads the MQTT topics of tests/bench.yaml to see the results.
"""

import argparse
import collections
import json
import statistics
import subprocess
import sys
import threading
import time

import serial  # pyserial

ADDRESS = 0x0B25  # the group address in tests/bench.yaml
UNKNOWN_ADDRESS = 0x0C01  # a group address that is not in tests/bench.yaml

PREFIX = "knxbench"  # mqtt topic_prefix in tests/bench.yaml
STATE = "knxbench/switch/state/0B25"
SET = "knxbench/switch/set/0B25"
DOUBLE_ON = "knxbench/double/D_0B25_ON"
DOUBLE_OFF = "knxbench/double/D_0B25_OFF"
SCENE = "knxbench/switch/state/0F01"
STATUS = "knxbench/status"
LOG = "knxbench/debug"
DIAG = "knxbench/diag"
BUS = "knxbench/bus"


def telegram(address, on, apci=0x80):
    """Make a 1-bit group telegram. apci: 0x80 write (command), 0x40 response, 0x00 read (on is ignored).
    The last byte is the checksum."""
    value = apci if apci == 0x00 else apci | (1 if on else 0)
    frame = bytearray([0xB4, 0x10, 0x0B, address >> 8, address & 0xFF, 0xE1, 0x00, value])
    return with_checksum(frame)


def with_checksum(frame):
    checksum = 0xFF
    for byte in frame:
        checksum ^= byte
    return bytes(frame) + bytes([checksum])


# Relay of the bench switch (tests/bench.yaml: state_device, state_index)
RELAY, RELAY_INDEX = 0x1006, 0x009


def state_read(device, index):
    """Vimar relay state query from the gateway."""
    return with_checksum([0xB0, 0x10, 0x0B, device >> 8, device & 0xFF, 0x05, 0x03, 0xD5, 0x00, 0xCA,
                          0x10 | (index >> 8), index & 0xFF])


def relay_state(device, index, on):
    """Reply of the relay to state_read."""
    return with_checksum([0xB0, device >> 8, device & 0xFF, 0x10, 0x0B, 0x66, 0x03, 0xD6, 0x00, 0xCA,
                          0x10 | (index >> 8), index & 0xFF, 1 if on else 0])


class Gate:
    """The serial side of a KNXgate. It gives a reply to "@r" and records all other commands."""

    ARGUMENT_BYTES = {"M": 1, "A": 1, "B": 1, "F": 1}

    def __init__(self, port):
        self.serial = serial.Serial(port, 115200, timeout=0.02)
        self.to_esp = collections.deque()  # telegrams to give as replies to "@r"
        self.from_esp = []  # [telegram, bytes after the telegram] for each "@W"
        self.commands = []  # all other commands, as hexadecimal text
        self.poll_times = []
        self._after_write = False
        threading.Thread(target=self._run, daemon=True).start()

    def send(self, address, on):
        self.to_esp.append(telegram(address, on))

    def send_raw(self, frame):
        self.to_esp.append(frame)

    def _run(self):
        data = bytearray()
        while True:
            data += self.serial.read(64)
            while self._parse(data):
                pass

    def _parse(self, data):
        """Remove one command from the start of data. Return False if more bytes are necessary."""
        if not data:
            return False
        if data[0] != ord("@"):
            end = data.find(b"@")
            end = len(data) if end < 0 else end
            if self._after_write:
                self.from_esp[-1][1] += bytes(data[:end])
            else:
                self.commands.append("no command: " + data[:end].hex(" "))
            del data[:end]
            return True
        if len(data) < 2:
            return False
        code = chr(data[1])
        if code == "W":
            if len(data) < 3 or len(data) < 3 + data[2]:
                return False
            size = 3 + data[2]
            self.from_esp.append([bytes(data[3:size]), b""])
            self._after_write = True
        else:
            size = 2 + self.ARGUMENT_BYTES.get(code, 0)
            if len(data) < size:
                return False
            self._after_write = False
            if code == "r":
                self.poll_times.append(time.monotonic())
                if self.to_esp:
                    frame = self.to_esp.popleft()
                    self.serial.write(bytes([len(frame)]) + frame)
            else:
                self.commands.append(data[:size].hex(" "))
        del data[:size]
        return True


class Mqtt:
    """The MQTT side. It uses the mosquitto_sub and mosquitto_pub commands."""

    def __init__(self, host, port):
        self.connection = ["-h", host, "-p", str(port)]
        self.messages = []  # (time, topic, payload)
        # -R: do not show old retained messages
        command = ["mosquitto_sub", *self.connection, "-R", "-v", "-t", "knxbench/#"]
        self.process = subprocess.Popen(command, stdout=subprocess.PIPE, text=True, errors="replace")
        threading.Thread(target=self._run, daemon=True).start()

    def _run(self):
        for line in self.process.stdout:
            topic, _, payload = line.rstrip("\n").partition(" ")
            self.messages.append((time.monotonic(), topic, payload))

    def publish(self, topic, payload):
        subprocess.run(["mosquitto_pub", *self.connection, "-t", topic, "-m", payload], check=True)

    def status(self):
        command = ["mosquitto_sub", *self.connection, "-t", STATUS, "-C", "1", "-W", "2"]
        return subprocess.run(command, capture_output=True, text=True).stdout.strip()

    def mark(self):
        return len(self.messages)

    def payloads(self, mark, topic):
        return [payload for _, name, payload in self.messages[mark:] if name == topic]

    def times(self, mark, topic):
        return [stamp for stamp, name, _ in self.messages[mark:] if name == topic]


failures = 0


def wait(condition, timeout=3.0):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if condition():
            return True
        time.sleep(0.02)
    return False


def report(name, passed):
    global failures
    failures += not passed
    print(("PASS  " if passed else "FAIL  ") + name, flush=True)
    return passed


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port", required=True, help="serial port of the adapter that is connected to the ESP")
    parser.add_argument("--broker", required=True, help="address of the MQTT broker that tests/bench.yaml uses")
    parser.add_argument("--mqtt-port", type=int, default=1883)
    args = parser.parse_args()

    gate = Gate(args.port)
    mqtt = Mqtt(args.broker, args.mqtt_port)

    # The firmware waits 10 s after the start, then it sends the initial commands and "@r".
    if not report('The ESP sends "@r"', wait(lambda: gate.poll_times, 60)):
        sys.exit("Stop: there is no serial data from the ESP.")
    print("      Commands before the first poll:", gate.commands or "none (the test started too late to see them)")
    if not report("The ESP is connected to the broker", wait(lambda: mqtt.status() == "online", 90)):
        sys.exit("Stop: the ESP is not connected to the broker.")

    # At start the ESP asks the relay of 0B25 for its state (3 entities, only the switch has a relay)
    report("At start the ESP sends one state query to relay 1006 index 009",
           wait(lambda: [t for t, _ in gate.from_esp] == [state_read(RELAY, RELAY_INDEX)], 15))
    mark = mqtt.mark()
    gate.send_raw(relay_state(RELAY, RELAY_INDEX, True))
    report("Relay state ON: the switch state is ON", wait(lambda: mqtt.payloads(mark, STATE) == ["ON"]))
    mark = mqtt.mark()
    gate.send_raw(relay_state(RELAY, 0x001, False))
    time.sleep(1)
    report("State of a different relay index: the switch does not change", mqtt.payloads(mark, STATE) == [])
    gate.send_raw(relay_state(RELAY, RELAY_INDEX, False))
    report("Relay state OFF: the switch state is OFF", wait(lambda: mqtt.payloads(mark, STATE) == ["OFF"]))
    mark = mqtt.mark()
    gate.send_raw(telegram(ADDRESS, True, apci=0x40))
    gate.send_raw(telegram(ADDRESS, True, apci=0x40))
    time.sleep(0.7)
    gate.send_raw(telegram(ADDRESS, True, apci=0x40))
    report("Reply ON: the switch state is ON", wait(lambda: mqtt.payloads(mark, STATE) == ["ON"]))
    time.sleep(2)
    report("Replies are not a double tap", mqtt.payloads(mark, DOUBLE_ON) == [])
    time.sleep(1)
    gate.send(ADDRESS, False)
    wait(lambda: mqtt.payloads(mark, STATE)[-1:] == ["OFF"])

    mark = mqtt.mark()
    gate.send(ADDRESS, True)
    report("ON telegram from the bus: the switch state is ON", wait(lambda: mqtt.payloads(mark, STATE) == ["ON"]))
    time.sleep(3)
    report("One ON telegram is not a double tap", mqtt.payloads(mark, DOUBLE_ON) == [])

    mark = mqtt.mark()
    gate.send(ADDRESS, False)
    report("OFF telegram from the bus: the switch state is OFF", wait(lambda: mqtt.payloads(mark, STATE) == ["OFF"]))

    for name, on, topic in (("ON", True, DOUBLE_ON), ("OFF", False, DOUBLE_OFF)):
        time.sleep(3)
        mark = mqtt.mark()
        gate.send(ADDRESS, on)
        time.sleep(0.6)
        gate.send(ADDRESS, on)
        passed = wait(lambda: mqtt.payloads(mark, topic) == ["ON", "OFF"])
        report(f"Two {name} telegrams with an interval of 0.6 s: the double tap sensor goes ON, then OFF", passed)
        if passed:
            start, end = mqtt.times(mark, topic)
            print(f"      Pulse length: {(end - start) * 1000:.0f} ms")

    time.sleep(3)
    mark = mqtt.mark()
    gate.send(ADDRESS, True)
    time.sleep(0.2)
    gate.send(ADDRESS, True)
    time.sleep(1.5)
    report("Two ON telegrams with an interval of 0.2 s are not a double tap", mqtt.payloads(mark, DOUBLE_ON) == [])

    for name, on in (("ON", True), ("OFF", False)):
        # ESPHome publishes the state only when it changes. Thus first set the opposite state from the bus.
        time.sleep(3)
        mark = mqtt.mark()
        gate.send(ADDRESS, not on)
        wait(lambda: mqtt.payloads(mark, STATE)[-1:] == ["OFF" if on else "ON"])
        mark = mqtt.mark()
        count = len(gate.from_esp)
        mqtt.publish(SET, name)
        sent = wait(lambda: len(gate.from_esp) > count)
        report(f"MQTT {name} command: the ESP sends the {name} telegram", sent and gate.from_esp[count][0] == telegram(ADDRESS, on))
        report(f"MQTT {name} command: the switch state is {name}", wait(lambda: mqtt.payloads(mark, STATE)[-1:] == [name]))
        if sent:
            time.sleep(0.3)
            print(f"      Sent: {gate.from_esp[count][0].hex(' ')} | bytes after the telegram: {gate.from_esp[count][1].hex(' ') or 'none'}")

    mark = mqtt.mark()
    gate.send_raw(with_checksum([0xB4, 0x10, 0x0C, 0x0F, 0x01, 0xE2, 0x00, 0x80, 0x01]))
    report("Scene 0F01 activation: the scene sensor goes ON, then OFF", wait(lambda: mqtt.payloads(mark, SCENE) == ["ON", "OFF"]))
    time.sleep(1)
    mark = mqtt.mark()
    gate.send_raw(with_checksum([0xB0, 0x10, 0x01, 0x0F, 0x01, 0xE2, 0x00, 0x80, 0xC1]))
    time.sleep(1.5)
    report("Scene 0F01 learn telegram: the scene sensor does not change", mqtt.payloads(mark, SCENE) == [])

    mark = mqtt.mark()
    gate.send(UNKNOWN_ADDRESS, True)
    text = f"Unconfigured group address {UNKNOWN_ADDRESS:04X}"
    report(f'Telegram for an unknown address: the log shows "{text}"', wait(lambda: any(text in line for line in mqtt.payloads(mark, LOG))))

    # Diagnostic commands
    mark = mqtt.mark()
    mqtt.publish(f"{PREFIX}/cmd/bus_trace", "ON")
    time.sleep(0.5)
    gate.send(ADDRESS, True)
    line = f"RX << [09{telegram(ADDRESS, True).hex().upper()}] len = 20"
    report("Bus trace ON: the telegram is on the bus topic, in the Arduino format", wait(lambda: line in mqtt.payloads(mark, BUS)))
    mqtt.publish(f"{PREFIX}/cmd/bus_trace", "OFF")
    time.sleep(0.5)
    mark = mqtt.mark()
    gate.send(ADDRESS, False)
    time.sleep(1)
    report("Bus trace OFF: the bus topic stops", mqtt.payloads(mark, BUS) == [])

    count = len(gate.from_esp)
    mqtt.publish(f"{PREFIX}/cmd/send/0C02", "ON")
    sent = wait(lambda: len(gate.from_esp) > count)
    report("Command send/0C02 ON: the ESP sends the telegram for an address that is not configured",
           sent and gate.from_esp[count][0] == telegram(0x0C02, True))

    count = len(gate.from_esp)
    mqtt.publish(f"{PREFIX}/cmd/read/0C03", "")
    sent = wait(lambda: len(gate.from_esp) > count)
    report("Command read/0C03: the ESP sends a read request", sent and gate.from_esp[count][0] == telegram(0x0C03, False, apci=0x00))

    count = len(gate.from_esp)
    mqtt.publish(f"{PREFIX}/cmd/state/1008", "001")
    sent = wait(lambda: len(gate.from_esp) > count)
    report("Command state/1008 001: the ESP sends a state query", sent and gate.from_esp[count][0] == state_read(0x1008, 0x001))

    bad = bytearray(telegram(ADDRESS, True))
    bad[-1] ^= 0xFF
    gate.send_raw(bytes(bad))
    time.sleep(0.5)

    mark = mqtt.mark()
    mqtt.publish(f"{PREFIX}/cmd/diag", "")
    passed = wait(lambda: mqtt.payloads(mark, DIAG))
    try:
        diag = json.loads(mqtt.payloads(mark, DIAG)[0]) if passed else {}
    except ValueError:
        print(f"      Not valid JSON: {mqtt.payloads(mark, DIAG)[0]}")
        passed, diag = False, {}
    print(f"      Diagnostics: {diag}")
    report("Command diag: the ESP publishes the diagnostics", passed)
    report("Diagnostics: gate ready, 4 entities, polls and telegrams counted",
           diag.get("gate_ready") is True and diag.get("entities") == 4 and diag.get("polls", 0) > 0
           and diag.get("telegrams", 0) >= 10 and diag.get("sent", 0) >= 6)
    report("Diagnostics: the telegram with an incorrect checksum is counted", diag.get("invalid", 0) >= 1)
    report("Diagnostics: the unknown address 0C01 is in the list", "0C01" in diag.get("unknown", []))

    intervals = [b - a for a, b in zip(gate.poll_times, gate.poll_times[1:])]
    print(f"      Polls: {len(gate.poll_times)}, median interval: {statistics.median(intervals) * 1000:.0f} ms")
    print("All tests passed." if not failures else f"{failures} test(s) failed.")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
