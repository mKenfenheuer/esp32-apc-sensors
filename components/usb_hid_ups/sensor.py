import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import (
    DEVICE_CLASS_APPARENT_POWER,
    DEVICE_CLASS_BATTERY,
    DEVICE_CLASS_DURATION,
    DEVICE_CLASS_POWER,
    DEVICE_CLASS_VOLTAGE,
    ENTITY_CATEGORY_DIAGNOSTIC,
    ICON_GAUGE,
    STATE_CLASS_MEASUREMENT,
    UNIT_PERCENT,
    UNIT_SECOND,
    UNIT_VOLT,
    UNIT_VOLT_AMPS,
    UNIT_WATT,
)

from . import CONF_USB_HID_UPS_ID, UsbHidUps

DEPENDENCIES = ["usb_hid_ups"]


def _percent(**kwargs):
    return sensor.sensor_schema(unit_of_measurement=UNIT_PERCENT, accuracy_decimals=0, **kwargs)


def _seconds(**kwargs):
    return sensor.sensor_schema(
        unit_of_measurement=UNIT_SECOND, accuracy_decimals=0, device_class=DEVICE_CLASS_DURATION, **kwargs
    )


def _volts(decimals, **kwargs):
    return sensor.sensor_schema(
        unit_of_measurement=UNIT_VOLT, accuracy_decimals=decimals, device_class=DEVICE_CLASS_VOLTAGE, **kwargs
    )


# key -> (schema, setter)
SENSORS = {
    "battery_charge": (
        _percent(device_class=DEVICE_CLASS_BATTERY, state_class=STATE_CLASS_MEASUREMENT),
        "set_battery_charge_sensor",
    ),
    "battery_charge_low": (
        _percent(device_class=DEVICE_CLASS_BATTERY, entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
        "set_battery_charge_low_sensor",
    ),
    "battery_runtime": (_seconds(state_class=STATE_CLASS_MEASUREMENT), "set_battery_runtime_sensor"),
    "battery_runtime_low": (_seconds(entity_category=ENTITY_CATEGORY_DIAGNOSTIC), "set_battery_runtime_low_sensor"),
    "battery_voltage": (_volts(2, state_class=STATE_CLASS_MEASUREMENT), "set_battery_voltage_sensor"),
    "battery_voltage_nominal": (
        _volts(1, entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
        "set_battery_voltage_nominal_sensor",
    ),
    "input_voltage": (_volts(1, state_class=STATE_CLASS_MEASUREMENT), "set_input_voltage_sensor"),
    "input_voltage_nominal": (
        _volts(0, entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
        "set_input_voltage_nominal_sensor",
    ),
    "input_transfer_low": (_volts(0, entity_category=ENTITY_CATEGORY_DIAGNOSTIC), "set_input_transfer_low_sensor"),
    "input_transfer_high": (_volts(0, entity_category=ENTITY_CATEGORY_DIAGNOSTIC), "set_input_transfer_high_sensor"),
    "load": (_percent(icon=ICON_GAUGE, state_class=STATE_CLASS_MEASUREMENT), "set_load_sensor"),
    # Measured power if the UPS reports it, otherwise load * nominal power.
    "realpower": (
        sensor.sensor_schema(
            unit_of_measurement=UNIT_WATT,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_POWER,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
        "set_realpower_sensor",
    ),
    "apparent_power": (
        sensor.sensor_schema(
            unit_of_measurement=UNIT_VOLT_AMPS,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_APPARENT_POWER,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
        "set_apparent_power_sensor",
    ),
    "apparent_power_nominal": (
        sensor.sensor_schema(
            unit_of_measurement=UNIT_VOLT_AMPS,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_APPARENT_POWER,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        "set_apparent_power_nominal_sensor",
    ),
    "realpower_nominal": (
        sensor.sensor_schema(
            unit_of_measurement=UNIT_WATT,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_POWER,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        "set_realpower_nominal_sensor",
    ),
}

CONFIG_SCHEMA = cv.Schema(
    {cv.GenerateID(CONF_USB_HID_UPS_ID): cv.use_id(UsbHidUps)}
    | {cv.Optional(key): schema for key, (schema, _) in SENSORS.items()}
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_USB_HID_UPS_ID])
    for key, (_, setter) in SENSORS.items():
        if key in config:
            sens = await sensor.new_sensor(config[key])
            cg.add(getattr(hub, setter)(sens))
