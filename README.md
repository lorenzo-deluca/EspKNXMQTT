# EspKNXMQTT

ESPHome component for the KNXgate serial gateway.
It connects a Vimar By-me (KNX) bus to Home Assistant and to MQTT.

- Each ON/OFF group address is a switch in Home Assistant.
- At the start, the component reads the state of the relays from the bus.
- Scene activations and double taps are binary sensors.
- MQTT is optional. The topics are the same as the topics of the old Arduino firmware.
- MQTT diagnostic commands: bus trace, test telegrams, counters, unknown addresses.

## Contents

- [Installation](#installation)
- [Configuration](#configuration)
- [MQTT](#mqtt)
- [Diagnostics](#diagnostics)
- [Troubleshooting](#troubleshooting)
- [How it works](#how-it-works)
- [Differences from the Arduino firmware](#differences-from-the-arduino-firmware)
- [Development](#development)

## Installation

### What you need

- A KNXgate with an ESP-01 or ESP-01S module (ESP8266, 1 MB flash memory).
- Home Assistant with the ESPHome Device Builder add-on, version 2026.10.0 or later.
- For the first installation: a USB serial adapter (3.3 V).

### Steps in Home Assistant

1. In the ESPHome Device Builder, click **New device**, then **Empty configuration**.
2. Copy the content of [`knxgate_configuration.yaml`](knxgate_configuration.yaml) into the new configuration.
3. Add these keys to the secrets (**Secrets**, top right corner):

   | Key | Content |
   | --- | --- |
   | `wifi_ssid` | Name of the WiFi network |
   | `wifi_password` | Password of the WiFi network |
   | `ap_password` | Password of the fallback access point (minimum 8 characters) |
   | `api_encryption_key` | Key for the Home Assistant API. Make it with `openssl rand -base64 32`. |
   | `mqtt_broker` | Address of the MQTT broker |

4. Change `name` in `esphome` and `topic_prefix` in `mqtt`, if necessary.
5. Write your switches and scenes in the `knxgate` block. Refer to [Configuration](#configuration).
6. Click **Install**:
   - First installation: refer to [First installation](#first-installation).
   - Subsequent installations: click **Wirelessly**.

### First installation

The module does not have ESPHome yet. Thus the first installation is through a USB serial adapter.

1. In the ESPHome Device Builder, click **Install**, then **Manual download**. Keep the `.bin` file.
2. Remove the ESP module from the KNXgate.
3. Connect the module to the USB serial adapter.
4. Connect GPIO0 to GND. Then apply power to the module. The module is now in flash mode.
5. Write the firmware:

   ```sh
   python3 -m esptool --port <serial port> write-flash --erase-all 0x0 <downloaded file>.bin
   ```

6. Disconnect GPIO0 from GND.
7. Install the module on the KNXgate.

NOTE: After a serial installation, the first update through WiFi needs a power cycle of the module (GPIO0 not connected to GND).

### Installation without Home Assistant

1. Install ESPHome 2026.10.0 or later.
2. Copy `knxgate_configuration.yaml`. Put `secrets.yaml` in the same directory.
3. Compile and install: `esphome run knxgate_configuration.yaml`

## Configuration

### Example

All the entities are lists in the `knxgate` block. You do not write `platform:` for each entity.

```yaml
logger:
  baud_rate: 0          # necessary: the UART goes to the KNXgate

uart:
  tx_pin: GPIO1
  rx_pin: GPIO3
  baud_rate: 115200

knxgate:
  switches:
    - name: "Kitchen light"
      address: "0B25"           # group address
      state_device: "1006"      # relay module, to read the state at start
      state_index: 0x009
      double_tap_on:
        name: "Kitchen light double tap ON"
      double_tap_off:
        name: "Kitchen light double tap OFF"
  scenes:
    - name: "Coming out"
      address: "0F01"
      double_tap:
        name: "Coming out double"
```

Always put the addresses in quotation marks. Without quotation marks, YAML changes some addresses into numbers.

CAUTION: Always set `baud_rate: 0` in `logger`.
If you do not, the log goes to the KNXgate and causes incorrect commands.

### Gateway options

| Option | Necessary | Default | Description |
| --- | --- | --- | --- |
| `read_on_start` | No | `true` | At the start, ask the relay of each switch with `state_device` for its state. |
| `update_interval` | No | `120ms` | Time between two read commands to the KNXgate. |
| `switches` | No | | List of switches. |
| `scenes` | No | | List of scene sensors. |

### Switch

| Option | Necessary | Description |
| --- | --- | --- |
| `name` | Yes | Name in Home Assistant. |
| `address` | Yes | Group address, four hexadecimal digits, for example `"0B25"`. |
| `state_device` | No | Physical address of the relay module, for example `"1006"` for module 1.0.6. Refer to [Find the addresses](#find-the-addresses). |
| `state_index` | With `state_device` | Position of the relay state in the module, for example `0x009`. |
| `double_tap_on` | No | Binary sensor for two ON commands. Give the options of an ESPHome binary sensor, for example `name`. |
| `double_tap_off` | No | Binary sensor for two OFF commands. |

You can also use all the options of an ESPHome switch, for example `state_topic`, `command_topic` and `restore_mode`.

- The switch sends an ON or OFF telegram to the group address. It does not wait for a confirmation from the bus.
- A telegram from the bus (a wall switch, a scene, another gateway) updates the state.
- After a restart, the switch shows its last state (`restore_mode`, default `RESTORE_DEFAULT_OFF`). It does not send a telegram for this state. The relay state query or a telegram from the bus then gives the real state.

On an ESP8266, ESPHome keeps the last state in the RTC memory. A power failure clears it.
To keep the last state after a power failure, set `restore_from_flash: true` in `esp8266`.
ESPHome writes to the flash memory at intervals of one minute. Thus a change in the last minute before a restart can be lost.

### Scene

| Option | Necessary | Description |
| --- | --- | --- |
| `name` | Yes | Name in Home Assistant. |
| `address` | Yes | Group address of the scene, for example `"0F01"`. |
| `double_tap` | No | Binary sensor for two activations of the scene. |

You can also use all the options of an ESPHome binary sensor.

When the scene starts, the sensor is ON for 250 ms. Then it goes back to OFF.
The component cannot send scenes.

### Double tap rules

A double tap is two equal ON or OFF commands for the group address of a switch, or two activations of a scene.

- The time between the two must be more than 400 ms and less than 2500 ms.
- The component ignores a second telegram that comes less than 300 ms after the first.
- Only commands count. Read requests, replies and dimming steps do not count.
- When the component detects a double tap, the sensor is ON for 250 ms. Then it goes back to OFF.

### MQTT prefix

All the MQTT topics start with the `topic_prefix` of the `mqtt` component.
If you do not set `topic_prefix`, ESPHome uses the device name.

```yaml
mqtt:
  broker: !secret mqtt_broker
  topic_prefix: knxgate
  discovery: false
```

To operate a new gateway together with the Arduino gateway, use a different prefix. The Arduino gateway uses `knxhome`.

WARNING: Do not connect two gateways with the same prefix to the same broker. The two gateways get the same commands.

### Find the addresses

**Group addresses**

1. Install the firmware.
2. Operate the wall switches and the scenes.
3. Send the `diag` command. Refer to [Diagnostics](#diagnostics).
4. The `unknown` list shows the group addresses that are not in the configuration. The log also shows `Unconfigured group address` for each of them.
5. Add the addresses to the configuration.

**Relay state (`state_device`, `state_index`)**

1. `state_device`: relay module 1.0.N has the physical address `0x1000 + N`. For example module 6 is `"1006"`, module 23 is `"1017"`.
2. `state_index`: the module has a table of bytes. One byte is the relay state. On a Vimar bus, the light modules had it at `0x009`, two other modules at `0x001`.
3. To find the position, read the positions `000` to `00F` with the `state` command. Then switch the group ON and read again. Then switch it OFF and read again.
4. The position that is `01` for ON and `00` for OFF is `state_index`.

If two positions change, one of them can be the state of a local button. Use the position that also changes on a module with no local button.

## MQTT

`<prefix>` is the `topic_prefix` of the `mqtt` component.

| Topic | Direction | Payload |
| --- | --- | --- |
| `<prefix>/switch/set/<address>` | To the gateway | `ON` or `OFF` |
| `<prefix>/switch/state/<address>` | From the gateway | `ON` or `OFF` |
| `<prefix>/switch/state/<scene address>` | From the gateway | `ON`, then `OFF` after 250 ms |
| `<prefix>/double/D_<address>_ON` | From the gateway | `ON`, then `OFF` after 250 ms |
| `<prefix>/double/D_<address>_OFF` | From the gateway | `ON`, then `OFF` after 250 ms. Also the double tap of a scene. |
| `<prefix>/status` | From the gateway | `online` or `offline` |
| `<prefix>/debug` | From the gateway | ESPHome log |
| `<prefix>/diag` | From the gateway | Diagnostics. Refer to [Diagnostics](#diagnostics). |
| `<prefix>/bus` | From the gateway | Bus trace. Refer to [Bus trace](#bus-trace). |

ESPHome sends the state messages with the retain flag.
The other sensors of the example configuration (uptime, WiFi signal, version, IP address) use the usual ESPHome topics, for example `<prefix>/sensor/uptime/state`.

## Diagnostics

### Commands

Send the commands to `<prefix>/cmd/<command>`.

| Command topic | Payload | Result |
| --- | --- | --- |
| `<prefix>/cmd/diag` | Any | Publishes the diagnostics on `<prefix>/diag`. |
| `<prefix>/cmd/bus_trace` | `ON` or `OFF` | Starts or stops the bus trace on `<prefix>/bus`. |
| `<prefix>/cmd/state/<device>` | Position in hexadecimal, for example `009` | Sends a state query to a relay module. The log shows `Relay <device> index <index> is ON` or `OFF`. |
| `<prefix>/cmd/send/<address>` | `ON` or `OFF` | Sends an ON or OFF telegram to a group address, also one that is not in the configuration. |
| `<prefix>/cmd/read/<address>` | Any | Sends a KNX read request (GroupValueRead) to a group address. Not tested on a Vimar bus. An Arduino gateway on the same bus shows OFF for it. |
| `<prefix>/button/restart/command` | `PRESS` | Restarts the gateway. This needs the `restart` button of the example configuration. |

CAUTION: The `send` command operates the devices on the bus. Make sure that it is safe before you use it.

NOTE: The `send` command does not change the state of a switch. To operate a configured switch, use `<prefix>/switch/set/<address>`.

### Diagnostics data

Example of `<prefix>/diag`:

```json
{"uptime_s":3600,"gate_ready":true,"entities":33,"polls":29500,"rx_bytes":1800,"telegrams":42,
 "invalid":0,"sent":21,"dropped":0,"last_telegram_s":42,"bus_trace":false,"unknown":["0C01"]}
```

| Field | Meaning |
| --- | --- |
| `uptime_s` | Time since the start, in seconds |
| `gate_ready` | `true` when the initialization of the KNXgate is complete (10 s after the start) |
| `entities` | Number of switches and binary sensors |
| `polls` | Number of read commands (`@r`) sent to the KNXgate |
| `rx_bytes` | Number of bytes received from the KNXgate. If this stays at 0, the KNXgate does not reply. |
| `telegrams` | Number of correct telegrams received |
| `invalid` | Number of replies with an incorrect length or checksum |
| `sent` | Number of telegrams sent to the bus, including the state queries |
| `dropped` | Number of commands lost because the queue was full |
| `last_telegram_s` | Time since the last correct telegram, in seconds. `null` if there is no telegram. |
| `bus_trace` | `true` when the bus trace is on |
| `unknown` | Group addresses on the bus that are not in the configuration (maximum 16) |

The counters start from 0 at each restart.

### Bus trace

The bus trace uses the text format of the Arduino firmware. It is off after each restart.

```text
RX << [09B4100B0B25E100811E] len = 20
TX >> [B4100B0B25E100811E] len = 18
```

- `RX` is a reply from the KNXgate. The first byte is the length of the telegram.
- `TX` is a telegram that the gateway sends to the bus.
- In a 9-byte group telegram, the byte before the checksum gives the type: `8x` is a command, `4x` is a reply to a read, `00` is a read request. The last bit is the value (1 = ON).
- A relay state reply has 14 bytes: `B0 <device> <source> 66 03 D6 00 CA 1i ii <state> <checksum>`. `<state>` is `01` for ON.

### Log

The ESPHome log shows the telegrams:

```text
[D][knxgate]: RX << [09 B4 10 0B 0B 25 E1 00 81 1E]
[D][knxgate]: TX >> [B4 10 0B 0B 25 E1 00 81 1E]
[I][knxgate]: Unconfigured group address 0C01: ON
[I][knxgate]: Relay 1006 index 009 is ON
```

## Troubleshooting

| Problem | Cause and solution |
| --- | --- |
| ESPHome shows `[switches] is an invalid option` or a similar error for a new option | ESPHome uses an old copy of the component. It gets a new copy once a day. Set `refresh: 0s` in `external_components`, then install again. |
| The module is not on the network after a power cycle | GPIO0 is low at the start, thus the module is in flash mode. Disconnect GPIO0 from GND. On a USB serial adapter that keeps GPIO0 low, start the firmware with `python3 -m esptool --port <serial port> --before no-reset --after soft-reset flash-id`. |
| The first update through WiFi fails after a serial installation | Do a power cycle of the module with GPIO0 not connected to GND. |
| `rx_bytes` stays at 0 | The KNXgate does not reply. Make sure that the module is on the KNXgate and that `baud_rate: 0` is set in `logger`. |
| A switch is OFF after a restart, but the light is ON | The switch has no `state_device`, or the reply to the state query was lost. Add `state_device` and `state_index`. Refer to [Find the addresses](#find-the-addresses). |
| Serial installation fails at high speed | Some adapters do not operate correctly at a high speed. Use 115200 baud, the default of the command in [First installation](#first-installation). |

## How it works

- The component sends `@r` to the KNXgate at each `update_interval`. The reply is one telegram from the buffer of the KNXgate.
- The component sends a telegram with `@W`.
- The component accepts a telegram only if its length and its checksum are correct.
- The state query is a Vimar property read to the physical address of the relay module (object 0, property 0xCA, one element). A property read to a group address does not give a reply.
- The component sends one state query for each switch with a relay. There are three read commands to the KNXgate between two queries.
- The gateway sends its telegrams from the physical address 1.0.11 (`100B`), the same as the Arduino firmware. On a bus where a device has this address, the state query of that device still operates.
- The component ignores the dimming steps (`89`, `88`) and the telegrams that store a scene (bit 7 of the scene number set). It does not support shutters.

## Differences from the Arduino firmware

The first version of this project was an Arduino firmware. It is in the Git history (commit `ffda55d`).

- There is no automatic discovery. You write the addresses in the configuration. The `unknown` list helps you to find them.
- At the start, the component reads the state of the relays. The Arduino firmware got the state only from the telegrams on the bus.
- The component detects the double tap. An external MQTT client is not necessary.
- The double tap counts only commands. The external client also counted read requests, replies and dimming steps as OFF.
- The diagnostic commands are different. Refer to [Diagnostics](#diagnostics).
- The `<prefix>/log` topic does not exist. Use `<prefix>/debug` or the ESPHome log.
- The component ignores a command payload that is not `ON` or `OFF`. The Arduino firmware used `OFF`.
- The component ignores a telegram with an incorrect checksum.
- The component publishes the switch state only when the state changes, with the retain flag. The Arduino firmware published it for each telegram, without the retain flag.

## Development

### Status

| Test | Result |
| --- | --- |
| Unit test of the telegram logic | Passed |
| Compilation with ESPHome 2026.10.2 and 2026.11.2 | Passed |
| Bench test with a simulated KNXgate (ESP-01, MQTT and Home Assistant API) | Passed |
| Vimar By-me bus with a KNXgate: switches, relay state query, restore after a restart | Passed |
| Scene and double tap on a real bus | Not yet seen |

### Unit test

The unit test examines the telegram logic and the double tap rules. It runs on the computer.

```sh
g++ -std=c++17 -Wall -Wextra -Werror -o /tmp/test_telegram tests/test_telegram.cpp && /tmp/test_telegram
```

### Compile test

GitHub Actions compiles the example configuration and the bench configuration for each push.
Refer to [`.github/workflows/test.yml`](.github/workflows/test.yml).

### Bench test

The bench test does not use a bus or a KNXgate.
A computer does the work of the KNXgate through a USB serial adapter.
The MQTT prefix of the bench test is `knxbench`. A gateway that is in operation does not use it.

Necessary software: `pyserial` and the `mosquitto` programs.

NOTE: The ESP must be able to connect to the broker. If the ESP is on a different network (for example an IoT network), use a broker that the ESP can reach.

1. Connect the adapter to the ESP module: adapter TX to GPIO3, adapter RX to GPIO1, GND to GND.
2. Make a link to your secrets file: `ln -s ../secrets.yaml tests/secrets.yaml`
3. Compile the bench configuration:

   ```sh
   esphome -s mqtt_broker <broker address> compile tests/bench.yaml
   ```

4. Write the firmware to the module. Refer to [First installation](#first-installation).
5. Start the module.
6. Start the test in less than 10 seconds:

   ```sh
   python3 tests/bench_test.py --port <serial port> --broker <broker address>
   ```

The test takes approximately two minutes. It shows `PASS` or `FAIL` for each step.

## License

GNU General Public License v3. Refer to [`LICENSE`](LICENSE).
