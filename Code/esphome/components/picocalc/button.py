import esphome.codegen as cg
from esphome.components import button
import esphome.config_validation as cv
from esphome.const import DEVICE_CLASS_RESTART, ENTITY_CATEGORY_CONFIG

from . import CONF_PICOCALC_ID, PicoCalcSouthBridge, picocalc_ns

DEPENDENCIES = ["picocalc"]

CONF_SHUTDOWN_DELAY = "shutdown_delay"

PicoCalcPowerOffButton = picocalc_ns.class_(
    "PicoCalcPowerOffButton", button.Button, cg.Parented.template(PicoCalcSouthBridge)
)

CONFIG_SCHEMA = button.button_schema(
    PicoCalcPowerOffButton,
    device_class=DEVICE_CLASS_RESTART,
    entity_category=ENTITY_CATEGORY_CONFIG,
    icon="mdi:power",
).extend(
    {
        cv.GenerateID(CONF_PICOCALC_ID): cv.use_id(PicoCalcSouthBridge),
        # The south bridge clamps anything shorter than six seconds.
        cv.Optional(CONF_SHUTDOWN_DELAY, default="6s"): cv.All(
            cv.positive_time_period_seconds,
            cv.Range(min=cv.TimePeriod(seconds=6), max=cv.TimePeriod(seconds=255)),
        ),
    }
)


async def to_code(config):
    var = await button.new_button(config)
    await cg.register_parented(var, config[CONF_PICOCALC_ID])

    cg.add(var.set_shutdown_delay(config[CONF_SHUTDOWN_DELAY].total_seconds))
