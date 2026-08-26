import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import DEVICE_CLASS_BATTERY_CHARGING, ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_PICOCALC_ID, PicoCalcSouthBridge

DEPENDENCIES = ["picocalc"]

CONFIG_SCHEMA = binary_sensor.binary_sensor_schema(
    device_class=DEVICE_CLASS_BATTERY_CHARGING,
    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
).extend(
    {
        cv.GenerateID(CONF_PICOCALC_ID): cv.use_id(PicoCalcSouthBridge),
    }
)


async def to_code(config):
    var = await binary_sensor.new_binary_sensor(config)
    parent = await cg.get_variable(config[CONF_PICOCALC_ID])
    cg.add(parent.set_charging_binary_sensor(var))
