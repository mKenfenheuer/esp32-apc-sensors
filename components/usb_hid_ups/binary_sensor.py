import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import (
    DEVICE_CLASS_BATTERY,
    DEVICE_CLASS_BATTERY_CHARGING,
    DEVICE_CLASS_CONNECTIVITY,
    DEVICE_CLASS_POWER,
    DEVICE_CLASS_PROBLEM,
    ENTITY_CATEGORY_DIAGNOSTIC,
)

from . import CONF_USB_HID_UPS_ID, UsbHidUps

DEPENDENCIES = ["usb_hid_ups"]

# key -> (schema, setter)
BINARY_SENSORS = {
    "connected": (
        binary_sensor.binary_sensor_schema(
            device_class=DEVICE_CLASS_CONNECTIVITY, entity_category=ENTITY_CATEGORY_DIAGNOSTIC
        ),
        "set_connected_binary_sensor",
    ),
    # "power" is on when mains power is present
    "online": (binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_POWER), "set_online_binary_sensor"),
    "on_battery": (
        binary_sensor.binary_sensor_schema(icon="mdi:battery-arrow-down"),
        "set_on_battery_binary_sensor",
    ),
    "charging": (
        binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_BATTERY_CHARGING),
        "set_charging_binary_sensor",
    ),
    "discharging": (
        binary_sensor.binary_sensor_schema(icon="mdi:battery-minus"),
        "set_discharging_binary_sensor",
    ),
    # "battery" is on when the battery is low
    "low_battery": (
        binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_BATTERY),
        "set_low_battery_binary_sensor",
    ),
    "replace_battery": (
        binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_PROBLEM),
        "set_replace_battery_binary_sensor",
    ),
    "overload": (
        binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_PROBLEM),
        "set_overload_binary_sensor",
    ),
}

CONFIG_SCHEMA = cv.Schema(
    {cv.GenerateID(CONF_USB_HID_UPS_ID): cv.use_id(UsbHidUps)}
    | {cv.Optional(key): schema for key, (schema, _) in BINARY_SENSORS.items()}
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_USB_HID_UPS_ID])
    for key, (_, setter) in BINARY_SENSORS.items():
        if key in config:
            sens = await binary_sensor.new_binary_sensor(config[key])
            cg.add(getattr(hub, setter)(sens))
