"""KNXgate switch platform: one ON/OFF group address."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import switch
from esphome.const import CONF_ADDRESS, CONF_COMMAND_TOPIC, CONF_STATE_TOPIC

from . import (
    LISTENER_SCHEMA,
    group_address,
    knxgate_ns,
    register_listener,
    set_default_topic,
)

CONF_STATE_DEVICE = "state_device"
CONF_STATE_INDEX = "state_index"

KNXGateSwitch = knxgate_ns.class_("KNXGateSwitch", switch.Switch)

# The relay that drives the group, for the state query at start (Vimar property read)
CONFIG_SCHEMA = (
    switch.switch_schema(KNXGateSwitch)
    .extend(LISTENER_SCHEMA)
    .extend(
        {
            cv.Inclusive(CONF_STATE_DEVICE, "state_relay"): group_address,
            cv.Inclusive(CONF_STATE_INDEX, "state_relay"): cv.int_range(0, 0xFFF),
        }
    )
)


async def to_code(config):
    address = config[CONF_ADDRESS]
    set_default_topic(config, CONF_STATE_TOPIC, f"switch/state/{address}")
    set_default_topic(config, CONF_COMMAND_TOPIC, f"switch/set/{address}")
    var = await switch.new_switch(config)
    parent = await register_listener(var, config)
    cg.add(var.set_parent(parent))
    if CONF_STATE_DEVICE in config:
        cg.add(var.set_state_relay(int(config[CONF_STATE_DEVICE], 16), config[CONF_STATE_INDEX]))
