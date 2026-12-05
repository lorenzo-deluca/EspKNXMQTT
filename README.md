# EspKNXMQTT

ESPHome component for the KNXgate serial gateway.
It connects a Vimar By-me (KNX) bus to Home Assistant and to MQTT.

The first version of this project was an Arduino firmware.
You can find it in the Git history (commit `ffda55d`).

## Status

| Test | Result |
| --- | --- |
| Unit test of the telegram logic | Passed |
| Compilation with ESPHome 2026.10.2 and 2026.11.2 | Passed |
| Bench test with a simulated KNXgate (ESP-01, MQTT and Home Assistant API) | Passed |
| Operation on a Vimar By-me bus with a KNXgate: switches, relay state query, restore after a restart | Passed |
| Scene and double tap on a real bus | Not yet seen |

## Functions

- Each ON/OFF group address is a switch in Home Assistant.
- The component reads the telegrams on the bus and updates the state of the switches.
- At the start, the component asks the relays for their state (Vimar relay state query). Only for the switches that have `state_device` and `state_index`.
- After a restart, a switch shows its last state until the real state is known.
- A binary sensor detects the activation of a scene.
- A binary sensor detects a double tap: two equal ON or OFF commands, or two activations of a scene.
- MQTT is optional. The topic layout is the same as the layout of the Arduino firmware. You set the start of the topics (the prefix).
- MQTT diagnostic commands: bus trace, test telegrams, counters and a list of the unknown group addresses.
- The ESPHome log shows the telegrams and the group addresses that are not in the configuration.

The component cannot send scenes.
The component does not support the dimming address of a dimmer and shutters. It ignores their telegrams.

## Hardware

- A KNXgate with an ESP-01 or ESP-01S module (ESP8266 with 1 MB of flash memory).
- The UART of the module connects to the KNXgate. GPIO1 is TX. GPIO3 is RX. The speed is 115200 baud.
- The Arduino firmware kept GPIO0 low. The example configuration does the same.

## Installation from Home Assistant

You need the ESPHome Device Builder add-on, version 2026.10.0 or later.

1. In the ESPHome Device Builder, click **New device** and select **Empty configuration**.
2. Copy the content of `knxgate_configuration.yaml` into the new configuration.
3. Change `name` in `esphome` and `topic_prefix` in `mqtt`, if necessary.
4. Add the keys in the table below to the secrets (**Secrets** in the top right corner).
5. Change the lists `switches` and `scenes` in `knxgate`. Refer to [Switches and scenes](#switches-and-scenes).
6. Click **Install**.

The configuration gets the component from GitHub (`github://lorenzo-deluca/EspKNXMQTT`).
ESPHome keeps a copy of the component and gets a new copy once a day (`refresh`).
To use a new version of the component immediately, set `refresh: 0s` in `external_components`.
If you do not, ESPHome can show errors for options that the old copy does not know.

| Key | Content |
| --- | --- |
| `wifi_ssid` | Name of the WiFi network |
| `wifi_password` | Password of the WiFi network |
| `ap_password` | Password of the fallback access point (minimum 8 characters) |
| `api_encryption_key` | Key for the Home Assistant API. Make it with `openssl rand -base64 32`. |
| `mqtt_broker` | Address of the MQTT broker |

### First installation

The module does not have ESPHome yet. Thus the first installation is through a USB serial adapter.
The UART of the module connects to the KNXgate. Thus you must remove the module from the KNXgate.

1. In the ESPHome Device Builder, click **Install**, then **Manual download**. Keep the `.bin` file.
2. Remove the ESP module from the KNXgate.
3. Connect the module to a USB serial adapter.
4. Connect GPIO0 to GND. Then apply power to the module. The module is now in flash mode.
5. Write the firmware:

   ```sh
   python3 -m esptool --port <serial port> write-flash --erase-all 0x0 <downloaded file>.bin
   ```

6. Disconnect GPIO0 from GND.
7. Install the module on the KNXgate.

NOTE: Some adapters cannot reset the module and do not operate correctly at a high speed.
The command above uses 115200 baud.

NOTE: After a serial installation, the first update through WiFi needs a power cycle of the module (GPIO0 not connected to GND).

### Subsequent installations

Click **Install**, then **Wirelessly**.

If the device name changes, Home Assistant cannot find the device with the new name.
For the first installation with the new name, set `use_address` in `wifi` to the IP address of the module.

## Installation without Home Assistant

1. Install ESPHome 2026.10.0 or later.
2. Copy `knxgate_configuration.yaml`. Put `secrets.yaml` in the same directory.
3. Compile and install: `esphome run knxgate_configuration.yaml`

## Configuration

### Gateway

```yaml
logger:
  baud_rate: 0

uart:
  tx_pin: GPIO1
  rx_pin: GPIO3
  baud_rate: 115200

knxgate:
```

CAUTION: Always set `baud_rate: 0` in `logger`.
If you do not, the log goes to the KNXgate and causes incorrect commands.

| Option | Necessary | Description |
| --- | --- | --- |
| `update_interval` | No | Time between two read commands. The default value is `120ms`. |
| `read_on_start` | No | `true` (default): at the start, send a state query to the relay of each switch that has `state_device` and `state_index`. The reply sets the state of the switch. |

The component sends one state query for each switch with a relay. There are three read commands to the KNXgate between two queries.
If the reply does not come, the switch keeps its last state until a telegram for its group address comes from the bus.

The state query is a Vimar property read to the physical address of the actuator (object 0, property 0xCA, one element).
A property read to the group address does not give a reply.

NOTE: The gateway sends its telegrams from the physical address 1.0.11 (`100B`), the same as the Arduino firmware.
On a bus where a device has this address, the state query of that device still operates.

### MQTT prefix

All the MQTT topics start with the `topic_prefix` of the `mqtt` component:

```yaml
mqtt:
  broker: !secret mqtt_broker
  topic_prefix: knxgate
  discovery: false
```

If you do not set `topic_prefix`, ESPHome uses the device name.

To operate a new gateway together with the Arduino gateway, use a different prefix.
The Arduino gateway uses `knxhome`.

WARNING: Do not connect two gateways with the same prefix to the same broker.
The two gateways get the same commands.

### Switches and scenes

All the entities are lists in the `knxgate` block. You do not write `platform:` for each entity.

```yaml
knxgate:
  switches:
    - name: "Kitchen light"
      address: "0B25"
      state_device: "1006"
      state_index: 0x009
      double_tap_on:
        name: "Kitchen light double tap ON"
      double_tap_off:
        name: "Kitchen light double tap OFF"
  scenes:
    - name: "Coming out"
      address: "0F01"
```

### Switch

| Option | Necessary | Description |
| --- | --- | --- |
| `name` | Yes | Name of the switch in Home Assistant. |
| `address` | Yes | Group address: four hexadecimal digits in quotation marks. |
| `state_device` | No | Physical address of the actuator that drives the group, for example `"1006"` for 1.0.6. Four hexadecimal digits in quotation marks. |
| `state_index` | With `state_device` | Position of the relay state in property 0xCA of the actuator, `0x000` to `0xFFF`, for example `0x009`. |
| `double_tap_on` | No | Binary sensor for a double tap of the ON command. Give the options of an ESPHome binary sensor, for example `name`. |
| `double_tap_off` | No | Binary sensor for a double tap of the OFF command. |

To find `state_device` and `state_index`:

1. `state_device` is the physical address of the relay module. Module 1.0.N has the address `0x1000 + N`, for example `"1006"` for module 6 and `"1017"` for module 23.
2. Property 0xCA is a table of bytes. Only one byte is the relay state. On a Vimar bus, the light modules had the state at `0x009`, and two other modules at `0x001`.
3. To find the position, read the positions `000` to `00F` with the `state` command. Refer to [Diagnostics](#diagnostics).
4. Switch the group ON and read again. Switch the group OFF and read again.
5. The position that is `01` for ON and `00` for OFF is `state_index`.

Positions that change together with the relay can also be the state of the local buttons. If two positions change, compare with a module that has no local button.
A configuration tool shows the query in the bus trace: `B0 <source> <device> 05 03 D5 00 CA 1i ii <checksum>`. `i ii` is `state_index`.

You can also use all the options of an ESPHome switch.
To use a different MQTT topic, set `state_topic` or `command_topic`.

After a restart, the switch shows its last state (`restore_mode`, default `RESTORE_DEFAULT_OFF`).
The component does not send a telegram for this state. The relay state query or a telegram from the bus then gives the real state.

On an ESP8266, ESPHome keeps the last state in the RTC memory. A power failure clears it.
To keep the last state after a power failure, set `restore_from_flash: true` in `esp8266`.
ESPHome writes the state to the flash memory at intervals of one minute. Thus a change in the last minute before a restart can be lost.

The switch sends an ON or OFF telegram to the group address.
The component does not wait for a confirmation from the bus.

### Double tap

A double tap is two equal commands for the group address of the switch, or two activations of a scene.
Only commands (KNX GroupValueWrite) count. Read requests, replies and dimming steps do not count.
These are the rules:

- The time between the two commands must be more than 400 ms and less than 2500 ms.
- The component ignores a command that comes less than 300 ms after the first command.
- When the component detects a double tap, the sensor is ON for 250 ms. Then it goes back to OFF.

### Scene

| Option | Necessary | Description |
| --- | --- | --- |
| `name` | Yes | Name of the binary sensor in Home Assistant. |
| `address` | Yes | Group address of the scene, for example `"0F01"`. |
| `double_tap` | No | Binary sensor for two activations of the scene, with the double tap rules. The default MQTT topic is `<prefix>/double/D_<address>_OFF`, the topic of the external client (client.py). |

You can also use all the options of an ESPHome binary sensor.

When a scene on the address starts (telegram `E2 00 80 <scene>`), the sensor is ON for 250 ms. Then it goes back to OFF.
The component ignores the telegram that stores a scene (bit 7 of `<scene>` is 1).
The default MQTT topic is `<prefix>/switch/state/<address>`, the same as the Arduino firmware.

### Group addresses

A group address has four hexadecimal digits, for example `0B25`.
Always put the address in quotation marks.
Without quotation marks, YAML changes some addresses into numbers and ESPHome shows an error.

To find your group addresses:

1. Install the firmware.
2. Operate the wall switches.
3. Send the `diag` command. Refer to [Diagnostics](#diagnostics).
4. The `unknown` list in the reply shows the addresses that are not in the configuration.
5. Add the addresses to the configuration.

The log also shows `Unconfigured group address` and the address for each of these telegrams.

## MQTT topics

`<prefix>` is the `topic_prefix` of the `mqtt` component.

| Topic | Direction | Payload |
| --- | --- | --- |
| `<prefix>/switch/set/<address>` | To the gateway | `ON` or `OFF` |
| `<prefix>/switch/state/<address>` | From the gateway | `ON` or `OFF` |
| `<prefix>/double/D_<address>_ON` | From the gateway | `ON`, then `OFF` after 250 ms |
| `<prefix>/double/D_<address>_OFF` | From the gateway | `ON`, then `OFF` after 250 ms |
| `<prefix>/switch/state/<scene address>` | From the gateway | Scene sensor: `ON`, then `OFF` after 250 ms |
| `<prefix>/status` | From the gateway | `online` or `offline` |
| `<prefix>/debug` | From the gateway | ESPHome log |

The diagnostic sensors in the example configuration (uptime, WiFi signal, version, IP address) use the usual ESPHome topics, for example `<prefix>/sensor/uptime/state`.

## Diagnostics

Send the commands to `<prefix>/cmd/<command>`.

| Command topic | Payload | Result |
| --- | --- | --- |
| `<prefix>/cmd/diag` | Any | The gateway publishes the diagnostics on `<prefix>/diag`. |
| `<prefix>/cmd/bus_trace` | `ON` or `OFF` | Starts or stops the bus trace on `<prefix>/bus`. |
| `<prefix>/cmd/send/<address>` | `ON` or `OFF` | Sends an ON or OFF telegram to a group address. The address does not have to be in the configuration. |
| `<prefix>/cmd/read/<address>` | Any | Sends a KNX read request (GroupValueRead) to a group address. Use the bus trace to see if an actuator replies. Not tested on a Vimar bus. An Arduino gateway on the same bus shows OFF for the request and for the reply. |
| `<prefix>/cmd/state/<device>` | Relay index in hexadecimal, for example `009` | Sends a state query to the relay. The log shows `Relay <device> index <index> is ON` or `OFF`. If a switch has the same `state_device` and `state_index`, its state changes. |
| `<prefix>/button/restart/command` | `PRESS` | Restarts the gateway. This needs the `restart` button of the example configuration. |

CAUTION: The `send` command operates the devices on the bus. Make sure that it is safe before you use it.

NOTE: The `send` command does not change the state of a switch. To operate a configured switch, use `<prefix>/switch/set/<address>`.

### Diagnostics data

Example of `<prefix>/diag`:

```json
{"uptime_s":3600,"gate_ready":true,"entities":3,"polls":29500,"rx_bytes":180,"telegrams":18,
 "invalid":0,"sent":2,"dropped":0,"last_telegram_s":42,"bus_trace":false,"unknown":["0C01"]}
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
| `sent` | Number of telegrams sent to the bus |
| `dropped` | Number of commands lost because the queue was full |
| `last_telegram_s` | Time since the last correct telegram, in seconds. `null` if there is no telegram. |
| `bus_trace` | `true` when the bus trace is on |
| `unknown` | Group addresses on the bus that are not in the configuration (maximum 16) |

The counters start from 0 at each restart.

### Bus trace

The bus trace uses the text format of the Arduino firmware:

```text
RX << [09B4100B0B25E100811E] len = 20
TX >> [B4100B0B25E100811E] len = 18
```

- `RX` is a reply from the KNXgate. The first byte is the length of the telegram.
- `TX` is a telegram that the gateway sends to the bus.
- In a 9-byte group telegram, the last data byte before the checksum gives the type: `8x` is a command, `4x` is a reply to a read, `00` is a read request. The last bit is the value (1 = ON).
- A relay state reply has 14 bytes: `B0 <device> <source> 66 03 D6 00 CA 1i ii <state> <checksum>`. `<state>` is `01` for ON.

The bus trace is off after each restart.

## Log

The ESPHome log shows the telegrams:

```text
[D][knxgate]: RX << [09 B4 10 0B 0B 25 E1 00 81 1E]
[D][knxgate]: TX >> [B4 10 0B 0B 25 E1 00 81 1E]
[I][knxgate]: Unconfigured group address 0C01: ON
[I][knxgate]: Relay 1006 index 009 is ON
```

## Differences from the Arduino firmware

- There is no automatic discovery. You write the group addresses in the configuration. The `unknown` list helps you to find them.
- The commands are different. Refer to [Diagnostics](#diagnostics).
- The `<prefix>/log` topic does not exist. Use `<prefix>/debug` or the ESPHome log.
- The component ignores a command payload that is not `ON` or `OFF`. The Arduino firmware used `OFF`.
- The component ignores a telegram with an incorrect checksum.
- The component detects the double tap. An external MQTT client is not necessary.
- At the start, the component asks the relays for the state of the switches. The Arduino firmware did not: it got the state only from the telegrams on the bus.
- The component ignores the dimming steps (`89`, `88`) and the telegrams to physical addresses.
- The component publishes the switch state only when the state changes. The Arduino firmware published it for each telegram.
- ESPHome sends the MQTT state messages with the retain flag. The Arduino firmware did not.
- The double tap counts only commands. The external client also counted read requests, replies and dimming steps as OFF.

## Tests

### Unit test

The unit test examines the telegram logic and the double tap rules. It runs on the computer.

```sh
g++ -std=c++17 -Wall -Wextra -Werror -o /tmp/test_telegram tests/test_telegram.cpp && /tmp/test_telegram
```

### Compile test

GitHub Actions compiles the example configuration and the bench configuration for each push.
Refer to `.github/workflows/test.yml`.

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

NOTE: Some USB serial adapters keep GPIO0 low. Then the module starts in flash mode after each power cycle.
To start the firmware without a power cycle, use `python3 -m esptool --port <serial port> --before no-reset --after soft-reset flash-id`.

## License

GNU General Public License v3. Refer to `LICENSE`.
