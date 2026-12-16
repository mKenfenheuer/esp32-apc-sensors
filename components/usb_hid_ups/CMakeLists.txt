# ESP-IDF component for the standalone PlatformIO build (src/main.c).
# ESPHome ignores this file and compiles the sources itself.
idf_component_register(
    SRCS
        "hid_parser.c"
        "hid_usage_names.c"
        "ups_hid.c"
        "ups_status.c"
    INCLUDE_DIRS "."
    REQUIRES usb esp_timer
)
