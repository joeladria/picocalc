import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import (
    DEVICE_CLASS_BATTERY,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    UNIT_PERCENT,
)

from . import CONF_PICOCALC_ID, PicoCalcSouthBridge

DEPENDENCIES = ["picocalc"]

# The AXP2101 charge level, read from the south bridge.
CONFIG_SCHEMA = sensor.sensor_schema(
    unit_of_measurement=UNIT_PERCENT,
    accuracy_decimals=0,
    device_class=DEVICE_CLASS_BATTERY,
    state_class=STATE_CLASS_MEASUREMENT,
    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
).extend(
    {
        cv.GenerateID(CONF_PICOCALC_ID): cv.use_id(PicoCalcSouthBridge),
    }
)


async def to_code(config):
    var = await sensor.new_sensor(config)
    parent = await cg.get_variable(config[CONF_PICOCALC_ID])
    cg.add(parent.set_battery_level_sensor(var))
