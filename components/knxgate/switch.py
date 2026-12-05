"""KNXgate switch platform: one ON/OFF group address."""

import esphome.codegen as cg
from esphome.components import switch
from esphome.const import CONF_ADDRESS, CONF_COMMAND_TOPIC, CONF_STATE_TOPIC

from . import LISTENER_SCHEMA, knxgate_ns, register_listener, set_default_topic

KNXGateSwitch = knxgate_ns.class_("KNXGateSwitch", switch.Switch)

CONFIG_SCHEMA = switch.switch_schema(KNXGateSwitch).extend(LISTENER_SCHEMA)


async def to_code(config):
    address = config[CONF_ADDRESS]
    set_default_topic(config, CONF_STATE_TOPIC, f"switch/state/{address}")
    set_default_topic(config, CONF_COMMAND_TOPIC, f"switch/set/{address}")
    var = await switch.new_switch(config)
    parent = await register_listener(var, config)
    cg.add(var.set_parent(parent))
