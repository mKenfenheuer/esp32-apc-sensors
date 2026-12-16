"""ESPHome external component: USB HID Power Device (UPS) on the ESP32-P4 USB OTG port."""

import esphome.codegen as cg
from esphome.components.esp32 import (
    VARIANT_ESP32P4,
    VARIANT_ESP32S2,
    VARIANT_ESP32S3,
    only_on_variant,
)
import esphome.config_validation as cv
from esphome.const import CONF_ID

CODEOWNERS = []
DEPENDENCIES = ["esp32"]
MULTI_CONF = False

CONF_USB_HID_UPS_ID = "usb_hid_ups_id"
CONF_POLL_INTERVAL = "poll_interval"
CONF_DUMP_FIELDS = "dump_fields"

usb_hid_ups_ns = cg.esphome_ns.namespace("usb_hid_ups")
UsbHidUps = usb_hid_ups_ns.class_("UsbHidUps", cg.Component)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(UsbHidUps),
            cv.Optional(CONF_POLL_INTERVAL, default="10s"): cv.All(
                cv.positive_time_period_milliseconds,
                cv.Range(min=cv.TimePeriod(seconds=1)),
            ),
            cv.Optional(CONF_DUMP_FIELDS, default=True): cv.boolean,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_with_framework("esp-idf"),
    only_on_variant(
        supported=[VARIANT_ESP32P4, VARIANT_ESP32S2, VARIANT_ESP32S3],
        msg_prefix="USB host",
    ),
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_poll_interval(config[CONF_POLL_INTERVAL]))
    cg.add(var.set_dump_fields(config[CONF_DUMP_FIELDS]))
    # Route the C driver's log output through the ESPHome logger (ups_hid_log.h).
    cg.add_build_flag("-DUPS_HID_EXTERNAL_LOG")
