import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv

from . import CONF_PICOCALC_ID, PicoCalcSouthBridge

DEPENDENCIES = ["picocalc"]

# Publishes the name of the last key that was pressed, e.g. "a", "enter" or "f1".
CONFIG_SCHEMA = text_sensor.text_sensor_schema(
    icon="mdi:keyboard",
).extend(
    {
        cv.GenerateID(CONF_PICOCALC_ID): cv.use_id(PicoCalcSouthBridge),
    }
)


async def to_code(config):
    var = await text_sensor.new_text_sensor(config)
    parent = await cg.get_variable(config[CONF_PICOCALC_ID])
    cg.add(parent.set_key_text_sensor(var))
