"""KNXgate hub: serial gateway to a KNX / Vimar By-me bus."""

import re

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import uart
from esphome.const import CONF_ADDRESS, CONF_ID, CONF_TOPIC_PREFIX
from esphome.core import CORE

DEPENDENCIES = ["uart"]
# switch.h and binary_sensor.h are always compiled in, so their base components must be too
AUTO_LOAD = ["binary_sensor", "switch"]

CONF_KNXGATE_ID = "knxgate_id"
CONF_READ_ON_START = "read_on_start"

knxgate_ns = cg.esphome_ns.namespace("knxgate")
KNXGate = knxgate_ns.class_("KNXGate", cg.PollingComponent, uart.UARTDevice)

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(KNXGate),
            cv.Optional(CONF_READ_ON_START, default=True): cv.boolean,
        }
    )
    .extend(cv.polling_component_schema("120ms"))
    .extend(uart.UART_DEVICE_SCHEMA)
)

FINAL_VALIDATE_SCHEMA = uart.final_validate_device_schema(
    "knxgate", baud_rate=115200, require_tx=True, require_rx=True
)


def group_address(value):
    # string_strict: without quotes YAML turns an address like 0125 into a number
    value = cv.string_strict(value).upper()
    if not re.fullmatch(r"[0-9A-F]{4}", value):
        raise cv.Invalid('Group address must be 4 hex digits in quotes, e.g. "0B25"')
    return value


LISTENER_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_KNXGATE_ID): cv.use_id(KNXGate),
        cv.Required(CONF_ADDRESS): group_address,
    }
)


def set_default_topic(config, key, suffix):
    """Put the entity on <mqtt topic_prefix>/<suffix>, the layout of the Arduino firmware,
    unless the YAML sets its own topic. Runs in to_code, where the mqtt config is known."""
    if "mqtt" in CORE.config and key not in config:
        config[key] = f"{CORE.config['mqtt'][CONF_TOPIC_PREFIX]}/{suffix}"


async def register_listener(var, config):
    parent = await cg.get_variable(config[CONF_KNXGATE_ID])
    cg.add(var.set_address(int(config[CONF_ADDRESS], 16)))
    cg.add(parent.register_listener(var))
    return parent


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    cg.add(var.set_read_on_start(config[CONF_READ_ON_START]))
