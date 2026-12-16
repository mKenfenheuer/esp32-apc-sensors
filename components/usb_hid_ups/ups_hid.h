#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    UPS_HID_EVENT_CONNECTED,      /* UPS enumerated and report descriptor parsed */
    UPS_HID_EVENT_DISCONNECTED,   /* UPS unplugged */
    UPS_HID_EVENT_POLLED,         /* all feature reports were read */
    UPS_HID_EVENT_INPUT_REPORT,   /* UPS pushed an input report with changed content */
} ups_hid_event_t;

/* Called from the driver's tasks. Keep the work short (give a semaphore, set a flag). */
typedef void (*ups_hid_event_cb_t)(ups_hid_event_t event, void *arg);

typedef struct {
    uint16_t vid;
    uint16_t pid;
    char manufacturer[48];
    char product[64];
    char serial[48];
} ups_hid_device_info_t;

typedef struct {
    uint32_t poll_interval_ms;    /* period for reading all feature reports */
    ups_hid_event_cb_t callback;
    void *callback_arg;
} ups_hid_config_t;

/* Install the USB host stack on the high-speed OTG port and start the UPS driver tasks. */
esp_err_t ups_hid_start(const ups_hid_config_t *config);

bool ups_hid_is_connected(void);

/* USB string descriptors of the attached UPS. Returns false when no UPS is attached. */
bool ups_hid_get_device_info(ups_hid_device_info_t *info);

/**
 * Look up a value by its usage path suffix, e.g. "PowerSummary.RemainingCapacity".
 * The suffix must match whole path elements. When several fields match, feature
 * report values win over input report values, then the most recent update wins.
 * The value is converted to SI units.
 */
bool ups_hid_get_value(const char *path_suffix, double *value);

/* Request an immediate poll of all feature reports. */
void ups_hid_request_poll(void);

/* Log every parsed field with its path, report ID and current value. */
void ups_hid_dump(void);

#ifdef __cplusplus
}
#endif
