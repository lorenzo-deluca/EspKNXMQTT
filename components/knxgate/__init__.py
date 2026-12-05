"""KNXgate hub: serial gateway to a KNX / Vimar By-me bus. The entities are lists in this block,
so that the YAML does not repeat "platform: knxgate" for each address."""

import re

import esphome.codegen as cg
from esphome.components import binary_sensor, switch, uart
import esphome.config_validation as cv
from esphome.const import (
    CONF_ADDRESS,
    CONF_COMMAND_TOPIC,
    CONF_ID,
    CONF_STATE_TOPIC,
    CONF_TOPIC_PREFIX,
)
from esphome.core import CORE

DEPENDENCIES = ["uart"]
AUTO_LOAD = ["binary_sensor", "switch"]

CONF_READ_ON_START = "read_on_start"
CONF_SWITCHES = "switches"
CONF_SCENES = "scenes"
CONF_STATE_DEVICE = "state_device"
CONF_STATE_INDEX = "state_index"
CONF_DOUBLE_TAP_ON = "double_tap_on"
CONF_DOUBLE_TAP_OFF = "double_tap_off"
CONF_DOUBLE_TAP = "double_tap"

knxgate_ns = cg.esphome_ns.namespace("knxgate")
KNXGate = knxgate_ns.class_("KNXGate", cg.PollingComponent, uart.UARTDevice)
KNXGateSwitch = knxgate_ns.class_("KNXGateSwitch", switch.Switch, cg.Component)
KNXGatePulse = knxgate_ns.class_("KNXGatePulse", binary_sensor.BinarySensor, cg.Component)


def knx_address(value):
    # string_strict: without quotes YAML turns an address like 0125 into a number
    value = cv.string_strict(value).upper()
    if not re.fullmatch(r"[0-9A-F]{4}", value):
        raise cv.Invalid('Address must be 4 hex digits in quotes, e.g. "0B25"')
    return value


PULSE_SCHEMA = binary_sensor.binary_sensor_schema(KNXGatePulse).extend(cv.COMPONENT_SCHEMA)

# RESTORE_DEFAULT_OFF: after a restart the switch shows its last state until the relay query
# or a telegram gives the real one. Nothing is sent to the bus.
SWITCH_SCHEMA = switch.switch_schema(KNXGateSwitch, default_restore_mode="RESTORE_DEFAULT_OFF").extend(
    {
        cv.Required(CONF_ADDRESS): knx_address,
        # The relay that drives the group, for the state query at start (Vimar property read)
        cv.Inclusive(CONF_STATE_DEVICE, "state_relay"): knx_address,
        cv.Inclusive(CONF_STATE_INDEX, "state_relay"): cv.int_range(0, 0xFFF),
        cv.Optional(CONF_DOUBLE_TAP_ON): PULSE_SCHEMA,
        cv.Optional(CONF_DOUBLE_TAP_OFF): PULSE_SCHEMA,
    }
).extend(cv.COMPONENT_SCHEMA)

SCENE_SCHEMA = PULSE_SCHEMA.extend(
    {
        cv.Required(CONF_ADDRESS): knx_address,
        # Two activations of the scene, 400..2500 ms apart
        cv.Optional(CONF_DOUBLE_TAP): PULSE_SCHEMA,
    }
)

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(KNXGate),
            cv.Optional(CONF_READ_ON_START, default=True): cv.boolean,
            cv.Optional(CONF_SWITCHES, default=[]): cv.ensure_list(SWITCH_SCHEMA),
            cv.Optional(CONF_SCENES, default=[]): cv.ensure_list(SCENE_SCHEMA),
        }
    )
    .extend(cv.polling_component_schema("120ms"))
    .extend(uart.UART_DEVICE_SCHEMA)
)

FINAL_VALIDATE_SCHEMA = uart.final_validate_device_schema(
    "knxgate", baud_rate=115200, require_tx=True, require_rx=True
)


def set_default_topic(config, key, suffix):
    """Put the entity on <mqtt topic_prefix>/<suffix>, the layout of the Arduino firmware,
    unless the YAML sets its own topic. Runs in to_code, where the mqtt config is known."""
    if "mqtt" in CORE.config and key not in config:
        config[key] = f"{CORE.config['mqtt'][CONF_TOPIC_PREFIX]}/{suffix}"


async def new_pulse(hub, config, address, topic, on=True, scene=False, double=False):
    set_default_topic(config, CONF_STATE_TOPIC, topic)
    var = await binary_sensor.new_binary_sensor(config)
    await cg.register_component(var, config)
    cg.add(var.set_address(int(address, 16)))
    cg.add(var.set_on(on))
    cg.add(var.set_scene(scene))
    cg.add(var.set_double(double))
    cg.add(hub.register_listener(var))


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    cg.add(var.set_read_on_start(config[CONF_READ_ON_START]))

    for conf in config[CONF_SWITCHES]:
        address = conf[CONF_ADDRESS]
        set_default_topic(conf, CONF_STATE_TOPIC, f"switch/state/{address}")
        set_default_topic(conf, CONF_COMMAND_TOPIC, f"switch/set/{address}")
        sw = await switch.new_switch(conf)
        await cg.register_component(sw, conf)
        cg.add(sw.set_parent(var))
        cg.add(sw.set_address(int(address, 16)))
        if CONF_STATE_DEVICE in conf:
            cg.add(sw.set_state_relay(int(conf[CONF_STATE_DEVICE], 16), conf[CONF_STATE_INDEX]))
        cg.add(var.register_listener(sw))
        # Same topics the external double tap client (client.py) published
        if CONF_DOUBLE_TAP_ON in conf:
            await new_pulse(var, conf[CONF_DOUBLE_TAP_ON], address, f"double/D_{address}_ON", on=True, double=True)
        if CONF_DOUBLE_TAP_OFF in conf:
            await new_pulse(var, conf[CONF_DOUBLE_TAP_OFF], address, f"double/D_{address}_OFF", on=False, double=True)

    # The Arduino firmware published a scene as ON on the switch state topic
    for conf in config[CONF_SCENES]:
        address = conf[CONF_ADDRESS]
        await new_pulse(var, conf, address, f"switch/state/{address}", scene=True)
        # client.py counted a scene telegram (data 80, not 81) as OFF: same topic
        if CONF_DOUBLE_TAP in conf:
            await new_pulse(var, conf[CONF_DOUBLE_TAP], address, f"double/D_{address}_OFF", scene=True, double=True)
