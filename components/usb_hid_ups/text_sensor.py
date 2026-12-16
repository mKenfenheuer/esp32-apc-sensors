import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_USB_HID_UPS_ID, UsbHidUps

DEPENDENCIES = ["usb_hid_ups"]


def _diag(icon):
    return text_sensor.text_sensor_schema(icon=icon, entity_category=ENTITY_CATEGORY_DIAGNOSTIC)


# key -> (schema, setter)
TEXT_SENSORS = {
    # NUT style status, e.g. "OL CHRG" or "OB DISCHRG LB"
    "status": (text_sensor.text_sensor_schema(icon="mdi:power-plug-battery"), "set_status_text_sensor"),
    "manufacturer": (_diag("mdi:factory"), "set_manufacturer_text_sensor"),
    "model": (_diag("mdi:information-outline"), "set_model_text_sensor"),
    "serial_number": (_diag("mdi:barcode"), "set_serial_number_text_sensor"),
    "ups_mfr_date": (_diag("mdi:calendar"), "set_ups_mfr_date_text_sensor"),
    "battery_mfr_date": (_diag("mdi:calendar"), "set_battery_mfr_date_text_sensor"),
}

CONFIG_SCHEMA = cv.Schema(
    {cv.GenerateID(CONF_USB_HID_UPS_ID): cv.use_id(UsbHidUps)}
    | {cv.Optional(key): schema for key, (schema, _) in TEXT_SENSORS.items()}
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_USB_HID_UPS_ID])
    for key, (_, setter) in TEXT_SENSORS.items():
        if key in config:
            sens = await text_sensor.new_text_sensor(config[key])
            cg.add(getattr(hub, setter)(sens))
