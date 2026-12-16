/*
 * ESP32-P4 APC UPS sensor
 *
 * Reads an APC Back-UPS (or any USB HID Power Device) on the USB 2.0 OTG
 * high-speed port and prints its status on the console.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "ups_hid.h"
#include "ups_status.h"

static const char *TAG = "main";

#define POLL_INTERVAL_MS   10000   /* read all feature reports */
#define REPORT_INTERVAL_MS 30000   /* print the status even without changes */

static SemaphoreHandle_t s_update;
static volatile bool s_new_device;
static volatile bool s_dump_due;

static void ups_event(ups_hid_event_t event, void *arg)
{
    switch (event) {
    case UPS_HID_EVENT_CONNECTED:
        s_new_device = true;
        break;
    case UPS_HID_EVENT_POLLED:
        if (s_new_device) {
            s_new_device = false;
            s_dump_due = true;
        }
        break;
    case UPS_HID_EVENT_INPUT_REPORT:
    case UPS_HID_EVENT_DISCONNECTED:
        break;
    }
    xSemaphoreGive(s_update);
}

static void print_status(const ups_status_t *st)
{
    char flags[48];
    ups_status_format_flags(st, flags, sizeof(flags));
    if (!st->connected) {
        ESP_LOGI(TAG, "status %s", flags);
        return;
    }
    ESP_LOGI(TAG, "status %-12s charge %3.0f %%  runtime %5.0f s  battery %5.2f V  input %5.1f V  load %3.0f %%",
             flags, st->battery_charge, st->battery_runtime, st->battery_voltage, st->input_voltage, st->load);

    static char json[1024];
    ups_status_to_json(st, json, sizeof(json));
    printf("UPS %s\n", json);
}

/* Compare the values that matter for change detection. */
static bool status_changed(const ups_status_t *a, const ups_status_t *b)
{
    return a->connected != b->connected || a->online != b->online || a->on_battery != b->on_battery ||
           a->charging != b->charging || a->discharging != b->discharging || a->low_battery != b->low_battery ||
           a->replace_battery != b->replace_battery || a->overload != b->overload ||
           a->shutdown_imminent != b->shutdown_imminent ||
           (fabsf(a->battery_charge - b->battery_charge) >= 1.0f);
}

void app_main(void)
{
    s_update = xSemaphoreCreateBinary();

    const ups_hid_config_t config = {
        .poll_interval_ms = POLL_INTERVAL_MS,
        .callback = ups_event,
        .callback_arg = NULL,
    };
    ESP_ERROR_CHECK(ups_hid_start(&config));

    ups_status_t last = { 0 };
    int64_t last_print_us = 0;

    for (;;) {
        xSemaphoreTake(s_update, pdMS_TO_TICKS(REPORT_INTERVAL_MS));

        ups_status_t now;
        ups_status_read(&now);

        if (s_dump_due) {
            /* Full field dump once after the first poll of a new UPS. */
            s_dump_due = false;
            ups_hid_dump();
        }

        if (now.connected && !now.status_valid) {
            continue;                  /* attached, first poll still running */
        }

        const int64_t t = esp_timer_get_time();
        if (status_changed(&now, &last) || t - last_print_us >= (int64_t)REPORT_INTERVAL_MS * 1000) {
            print_status(&now);
            last = now;
            last_print_us = t;
        }
    }
}
