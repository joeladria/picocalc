import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import (
    CONF_KEY,
    CONF_TYPE,
    DEVICE_CLASS_BATTERY_CHARGING,
    ENTITY_CATEGORY_DIAGNOSTIC,
)

from . import CONF_PICOCALC_ID, PicoCalcSouthBridge

DEPENDENCIES = ["picocalc"]

TYPE_CHARGING = "charging"
TYPE_KEY = "key"

# Key codes reported by the keyboard firmware (Code/picocalc_keyboard/keyboard.h).
# The names match the ones the component logs and publishes.
KEY_CODES = {
    "joy_up": 0x01,
    "joy_down": 0x02,
    "joy_left": 0x03,
    "joy_right": 0x04,
    "joy_center": 0x05,
    "button_left1": 0x06,
    "button_right1": 0x07,
    "backspace": 0x08,
    "tab": 0x09,
    "enter": 0x0A,
    "button_left2": 0x11,
    "button_right2": 0x12,
    "f1": 0x81,
    "f2": 0x82,
    "f3": 0x83,
    "f4": 0x84,
    "f5": 0x85,
    "f6": 0x86,
    "f7": 0x87,
    "f8": 0x88,
    "f9": 0x89,
    "f10": 0x90,
    "power": 0x91,
    "alt": 0xA1,
    "shift_left": 0xA2,
    "shift_right": 0xA3,
    "sym": 0xA4,
    "control": 0xA5,
    "escape": 0xB1,
    "left": 0xB4,
    "up": 0xB5,
    "down": 0xB6,
    "right": 0xB7,
    "caps_lock": 0xC1,
    "break": 0xD0,
    "insert": 0xD1,
    "home": 0xD2,
    "delete": 0xD4,
    "end": 0xD5,
    "page_up": 0xD6,
    "page_down": 0xD7,
}


def validate_key(value):
    """A key name, a single quoted character, or a raw code such as 0x91."""
    if isinstance(value, int):
        return cv.int_range(min=1, max=255)(value)
    text = str(value)
    if text.lower() in KEY_CODES:
        return KEY_CODES[text.lower()]
    if len(text) == 1 and 0x20 <= ord(text) <= 0x7E:
        return ord(text)
    raise cv.Invalid(
        f"'{text}' is not a key. Use one of {', '.join(sorted(KEY_CODES))}, "
        "a single quoted character, or a raw code like 0x91"
    )


BASE_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_PICOCALC_ID): cv.use_id(PicoCalcSouthBridge),
    }
)

CONFIG_SCHEMA = cv.typed_schema(
    {
        TYPE_CHARGING: binary_sensor.binary_sensor_schema(
            device_class=DEVICE_CLASS_BATTERY_CHARGING,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ).extend(BASE_SCHEMA),
        # On while the key is down, off when it is released. Give these an id and
        # no name to feed LVGL's keypad without cluttering Home Assistant.
        TYPE_KEY: binary_sensor.binary_sensor_schema()
        .extend(BASE_SCHEMA)
        .extend({cv.Required(CONF_KEY): validate_key}),
    },
    lower=True,
)


async def to_code(config):
    var = await binary_sensor.new_binary_sensor(config)
    parent = await cg.get_variable(config[CONF_PICOCALC_ID])

    if config[CONF_TYPE] == TYPE_CHARGING:
        cg.add(parent.set_charging_binary_sensor(var))
    else:
        cg.add(parent.add_key_binary_sensor(config[CONF_KEY], var))
