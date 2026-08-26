from esphome import automation
import esphome.codegen as cg
from esphome.components import i2c
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_TRIGGER_ID

CODEOWNERS = ["@clockworkpi"]
DEPENDENCIES = ["i2c"]
MULTI_CONF = True

CONF_PICOCALC_ID = "picocalc_id"
CONF_KEY_POLL_INTERVAL = "key_poll_interval"
CONF_BATTERY_UPDATE_INTERVAL = "battery_update_interval"
CONF_TRANSACTION_DELAY = "transaction_delay"
CONF_ON_KEY = "on_key"

picocalc_ns = cg.esphome_ns.namespace("picocalc")
PicoCalcSouthBridge = picocalc_ns.class_(
    "PicoCalcSouthBridge", cg.Component, i2c.I2CDevice
)
KeyTrigger = picocalc_ns.class_(
    "KeyTrigger", automation.Trigger.template(cg.uint8, cg.uint8, cg.std_string)
)

BacklightChannel = picocalc_ns.enum("BacklightChannel")
BACKLIGHT_CHANNELS = {
    "lcd": BacklightChannel.BACKLIGHT_LCD,
    "keyboard": BacklightChannel.BACKLIGHT_KEYBOARD,
}

# The south bridge scans the matrix every 16 ms, so polling much faster only adds I2C traffic.
CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(PicoCalcSouthBridge),
            cv.Optional(
                CONF_KEY_POLL_INTERVAL, default="20ms"
            ): cv.positive_time_period_milliseconds,
            cv.Optional(
                CONF_BATTERY_UPDATE_INTERVAL, default="60s"
            ): cv.positive_time_period_milliseconds,
            cv.Optional(
                CONF_TRANSACTION_DELAY, default="5ms"
            ): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_ON_KEY): automation.validate_automation(
                {
                    cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(KeyTrigger),
                }
            ),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(i2c.i2c_device_schema(0x1F))
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await i2c.register_i2c_device(var, config)

    cg.add(var.set_key_poll_interval(config[CONF_KEY_POLL_INTERVAL]))
    cg.add(var.set_battery_update_interval(config[CONF_BATTERY_UPDATE_INTERVAL]))
    cg.add(var.set_transaction_delay(config[CONF_TRANSACTION_DELAY]))

    for conf in config.get(CONF_ON_KEY, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID])
        cg.add(var.register_key_trigger(trigger))
        await automation.build_automation(
            trigger,
            [(cg.uint8, "key"), (cg.uint8, "state"), (cg.std_string, "name")],
            conf,
        )
