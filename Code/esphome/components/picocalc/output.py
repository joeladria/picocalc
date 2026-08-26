import esphome.codegen as cg
from esphome.components import output
import esphome.config_validation as cv
from esphome.const import CONF_CHANNEL, CONF_ID

from . import BACKLIGHT_CHANNELS, CONF_PICOCALC_ID, PicoCalcSouthBridge, picocalc_ns

DEPENDENCIES = ["picocalc"]

PicoCalcBacklightOutput = picocalc_ns.class_(
    "PicoCalcBacklightOutput",
    output.FloatOutput,
    cg.Parented.template(PicoCalcSouthBridge),
)

CONFIG_SCHEMA = output.FLOAT_OUTPUT_SCHEMA.extend(
    {
        cv.Required(CONF_ID): cv.declare_id(PicoCalcBacklightOutput),
        cv.GenerateID(CONF_PICOCALC_ID): cv.use_id(PicoCalcSouthBridge),
        cv.Required(CONF_CHANNEL): cv.enum(BACKLIGHT_CHANNELS, lower=True),
    }
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await output.register_output(var, config)
    await cg.register_parented(var, config[CONF_PICOCALC_ID])

    cg.add(var.set_channel(config[CONF_CHANNEL]))
