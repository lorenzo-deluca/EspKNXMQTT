"""KNXgate binary sensor platform: double tap of the same ON or OFF command on a group address."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor
from esphome.const import CONF_ADDRESS, CONF_STATE_TOPIC

from . import LISTENER_SCHEMA, knxgate_ns, register_listener, set_default_topic

CONF_DOUBLE_TAP = "double_tap"

KNXGateDoubleTap = knxgate_ns.class_(
    "KNXGateDoubleTap", binary_sensor.BinarySensor, cg.Component
)

CONFIG_SCHEMA = (
    binary_sensor.binary_sensor_schema(KNXGateDoubleTap)
    .extend(LISTENER_SCHEMA)
    .extend({cv.Required(CONF_DOUBLE_TAP): cv.boolean})
    .extend(cv.COMPONENT_SCHEMA)
)


async def to_code(config):
    # Same topic the external client (client.py) published
    state = "ON" if config[CONF_DOUBLE_TAP] else "OFF"
    set_default_topic(config, CONF_STATE_TOPIC, f"double/D_{config[CONF_ADDRESS]}_{state}")
    var = await binary_sensor.new_binary_sensor(config)
    await cg.register_component(var, config)
    await register_listener(var, config)
    cg.add(var.set_on(config[CONF_DOUBLE_TAP]))
