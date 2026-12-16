/*
 * USB HID Power Device driver for the ESP32-P4 USB host.
 *
 * Flow:
 *   usb_lib_task   runs the USB Host Library event loop.
 *   client_task    runs the client event loop; all transfer callbacks run here.
 *   worker_task    opens the UPS, reads and parses the HID report descriptor,
 *                  polls all feature reports and handles disconnects. Every
 *                  blocking USB call happens in this task.
 *
 * Values come from feature reports, which the worker polls periodically. The
 * UPS also pushes input reports on its interrupt IN endpoint, but the APC
 * Back-UPS BX500MI sends inconsistent ones: truncated reports, reports with
 * another report's payload, and a Charging bit that toggles after every poll.
 * Input reports therefore only serve as a trigger: when one contradicts a
 * polled alarm or power bit (e.g. ACPresent), the worker polls right away.
 */
#include "ups_hid.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_check.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "ups_hid_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "usb/usb_helpers.h"
#include "usb/usb_host.h"

#include "hid_parser.h"
#include "hid_usage_names.h"

static const char *TAG = "ups_hid";

#define HID_DESC_TYPE_HID        0x21
#define HID_DESC_TYPE_REPORT     0x22
#define HID_REQ_GET_REPORT       0x01

#define CTRL_BUFFER_SIZE         4096
#define CTRL_TIMEOUT_MS          1000
#define REPORT_DESC_FALLBACK_LEN 1024
#define PATH_MAX_LEN             160
#define MIN_POLL_SPACING_US      (1000 * 1000)
#define POLL_WATCHDOG_US         (60LL * 1000 * 1000)  /* restart after a minute without a successful poll */
#define STUCK_POLLS_TO_RECOVER   2                     /* polls with a hung control transfer before a port power cycle */
#define PORT_OFF_US              (500LL * 1000)
#define RECOVERY_TIMEOUT_US      (60LL * 1000 * 1000)  /* restart if the UPS is not back by then */

/* Input report usages that trigger an immediate poll when they contradict the polled value. */
static const uint32_t s_trigger_usages[] = {
    HID_USAGE(HID_PAGE_BATTERY_SYSTEM, 0xD0),  /* ACPresent */
    HID_USAGE(HID_PAGE_BATTERY_SYSTEM, 0x45),  /* Discharging */
    HID_USAGE(HID_PAGE_BATTERY_SYSTEM, 0x42),  /* BelowRemainingCapacityLimit */
    HID_USAGE(HID_PAGE_BATTERY_SYSTEM, 0x43),  /* RemainingTimeLimitExpired */
    HID_USAGE(HID_PAGE_POWER_DEVICE, 0x69),    /* ShutdownImminent */
    HID_USAGE(HID_PAGE_POWER_DEVICE, 0x65),    /* Overload */
};

typedef enum {
    MSG_NEW_DEV,
    MSG_DEV_GONE,
    MSG_POLL,
} worker_msg_type_t;

typedef struct {
    worker_msg_type_t type;
    uint8_t addr;
    usb_device_handle_t dev;
} worker_msg_t;

static struct {
    ups_hid_config_t cfg;

    usb_host_client_handle_t client;
    QueueHandle_t queue;
    SemaphoreHandle_t lock;            /* protects everything below that the callbacks read */
    SemaphoreHandle_t ctrl_done;
    SemaphoreHandle_t in_done;
    usb_transfer_t *ctrl;
    usb_transfer_t *in_xfer;
    bool ctrl_pending;
    volatile bool in_active;
    volatile bool closing;

    usb_device_handle_t dev;
    uint8_t iface;
    uint8_t in_ep;
    bool connected;
    ups_hid_device_info_t info;

    hid_report_desc_t desc;
    char **paths;                      /* per field: "UPS.PowerSummary.RemainingCapacity" */
    int32_t *raw;                      /* per field: last raw value */
    int64_t *updated_us;               /* per field: time of last update, 0 = never */
    uint8_t *feature_ids;
    size_t num_feature_ids;
} s;

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */

void ups_log_hex(int level, const char *tag, const uint8_t *buf, size_t len)
{
    char line[16 * 3 + 1];
    for (size_t off = 0; off < len; off += 16) {
        size_t n = 0;
        for (size_t i = off; i < len && i < off + 16; i++) {
            n += snprintf(line + n, sizeof(line) - n, "%02x ", buf[i]);
        }
        if (n > 0) {
            line[n - 1] = '\0';
        }
        UPS_LOG(level, tag, "%s", line);
    }
}

static void notify(ups_hid_event_t event)
{
    if (s.cfg.callback) {
        s.cfg.callback(event, s.cfg.callback_arg);
    }
}

static void str_desc_to_ascii(const usb_str_desc_t *desc, char *out, size_t out_len)
{
    out[0] = '\0';
    if (!desc || out_len == 0) {
        return;
    }
    const size_t chars = desc->bLength > 2 ? (desc->bLength - 2) / 2 : 0;
    size_t n = 0;
    for (size_t i = 0; i < chars && n + 1 < out_len; i++) {
        const uint16_t c = desc->wData[i];
        /* Printable ASCII without quote and backslash, so the strings are safe in JSON. */
        out[n++] = (c >= 0x20 && c < 0x7F && c != '"' && c != '\\') ? (char)c : '?';
    }
    while (n > 0 && out[n - 1] == ' ') {
        n--;                           /* APC pads strings with spaces */
    }
    out[n] = '\0';
}

static bool suffix_match(const char *path, const char *suffix)
{
    const size_t lp = strlen(path);
    const size_t ls = strlen(suffix);
    if (ls > lp || strcmp(path + lp - ls, suffix) != 0) {
        return false;
    }
    return lp == ls || path[lp - ls - 1] == '.';
}

static char *build_path(const hid_field_t *f)
{
    char buf[PATH_MAX_LEN];
    char name[32];
    size_t n = 0;
    buf[0] = '\0';
    for (uint8_t i = 0; i < f->path_len; i++) {
        if (f->path[i] == 0) {
            continue;
        }
        hid_usage_format(f->path[i], name, sizeof(name));
        n += snprintf(buf + n, sizeof(buf) - n, "%s.", name);
        if (n >= sizeof(buf)) {
            n = sizeof(buf) - 1;
            break;
        }
    }
    hid_usage_format(f->usage, name, sizeof(name));
    snprintf(buf + n, sizeof(buf) - n, "%s", name);
    return strdup(buf);
}

static bool is_power_device(const hid_report_desc_t *desc)
{
    for (size_t i = 0; i < desc->num_fields; i++) {
        const hid_field_t *f = &desc->fields[i];
        const uint16_t page = HID_USAGE_PAGE(f->usage);
        if (page == HID_PAGE_POWER_DEVICE || page == HID_PAGE_BATTERY_SYSTEM) {
            return true;
        }
        for (uint8_t p = 0; p < f->path_len; p++) {
            const uint16_t pp = HID_USAGE_PAGE(f->path[p]);
            if (pp == HID_PAGE_POWER_DEVICE || pp == HID_PAGE_BATTERY_SYSTEM) {
                return true;
            }
        }
    }
    return false;
}

/* Decode one report into the value table. Caller holds s.lock. Returns the number of fields
 * updated, 0 when the report has no fields of this type, SIZE_MAX when the report was too
 * short. *changed is set when a value differs from before or was unknown. */
static size_t decode_report_locked(uint8_t report_id, uint8_t report_type, const uint8_t *payload, size_t len,
                                   bool *changed)
{
    /* Reject reports that do not cover every data field. The Back-UPS BX500MI
     * sometimes sends report 0x16 with one byte instead of two ("16 64"), which
     * would otherwise decode as low battery and battery replacement. Trailing
     * padding may be missing, so only data fields count. */
    size_t needed_bits = 0;
    size_t matching = 0;
    for (size_t i = 0; i < s.desc.num_fields; i++) {
        const hid_field_t *f = &s.desc.fields[i];
        if (f->report_id == report_id && f->report_type == report_type) {
            const size_t end = (size_t)f->bit_offset + f->bit_size;
            needed_bits = end > needed_bits ? end : needed_bits;
            matching++;
        }
    }
    if (matching == 0) {
        return 0;
    }
    if ((needed_bits + 7) / 8 > len) {
        UPS_LOGV(TAG, "report 0x%02X too short (%u of %u bytes), ignored", report_id, (unsigned)len,
                 (unsigned)((needed_bits + 7) / 8));
        return SIZE_MAX;
    }

    const int64_t now = esp_timer_get_time();
    size_t updated = 0;
    for (size_t i = 0; i < s.desc.num_fields; i++) {
        const hid_field_t *f = &s.desc.fields[i];
        if (f->report_id != report_id || f->report_type != report_type) {
            continue;
        }
        const int32_t raw = hid_field_extract_raw(f, payload, len);
        if (s.updated_us[i] == 0 || s.raw[i] != raw) {
            *changed = true;
        }
        s.raw[i] = raw;
        s.updated_us[i] = now;
        updated++;
    }
    return updated;
}

/* True when a trigger usage in the given input report differs from the polled
 * feature value with the same path. Caller holds s.lock. */
static bool input_contradicts_poll_locked(uint8_t report_id)
{
    for (size_t i = 0; i < s.desc.num_fields; i++) {
        const hid_field_t *in = &s.desc.fields[i];
        if (in->report_id != report_id || in->report_type != HID_REPORT_INPUT || s.updated_us[i] == 0) {
            continue;
        }
        bool trigger = false;
        for (size_t k = 0; k < sizeof(s_trigger_usages) / sizeof(s_trigger_usages[0]); k++) {
            trigger |= in->usage == s_trigger_usages[k];
        }
        if (!trigger) {
            continue;
        }
        for (size_t j = 0; j < s.desc.num_fields; j++) {
            if (s.desc.fields[j].report_type == HID_REPORT_FEATURE && s.updated_us[j] != 0 &&
                strcmp(s.paths[j], s.paths[i]) == 0 && s.raw[j] != s.raw[i]) {
                return true;
            }
        }
    }
    return false;
}

/* ------------------------------------------------------------------------- */
/* Transfers                                                                  */
/* ------------------------------------------------------------------------- */

static void ctrl_cb(usb_transfer_t *transfer)
{
    xSemaphoreGive(s.ctrl_done);
}

/* Synchronous control transfer without OUT data stage. For IN requests, *data points
 * into the shared transfer buffer on success. */
static esp_err_t ctrl_xfer(uint8_t bm_request_type, uint8_t b_request, uint16_t w_value, uint16_t w_index,
                         uint16_t w_length, const uint8_t **data, size_t *len)
{
    if (s.ctrl_pending) {
        if (xSemaphoreTake(s.ctrl_done, pdMS_TO_TICKS(CTRL_TIMEOUT_MS)) != pdTRUE) {
            return ESP_ERR_TIMEOUT;
        }
        s.ctrl_pending = false;
    }
    if (w_length > CTRL_BUFFER_SIZE) {
        w_length = CTRL_BUFFER_SIZE;
    }

    usb_transfer_t *t = s.ctrl;
    usb_setup_packet_t *setup = (usb_setup_packet_t *)t->data_buffer;
    setup->bmRequestType = bm_request_type;
    setup->bRequest = b_request;
    setup->wValue = w_value;
    setup->wIndex = w_index;
    setup->wLength = w_length;
    t->num_bytes = USB_SETUP_PACKET_SIZE + w_length;
    t->device_handle = s.dev;
    t->bEndpointAddress = 0;
    t->callback = ctrl_cb;
    t->context = NULL;
    t->timeout_ms = CTRL_TIMEOUT_MS;

    xSemaphoreTake(s.ctrl_done, 0);
    ESP_RETURN_ON_ERROR(usb_host_transfer_submit_control(s.client, t), TAG, "submit control transfer");
    if (xSemaphoreTake(s.ctrl_done, pdMS_TO_TICKS(CTRL_TIMEOUT_MS)) != pdTRUE) {
        s.ctrl_pending = true;
        return ESP_ERR_TIMEOUT;
    }
    if (t->status != USB_TRANSFER_STATUS_COMPLETED) {
        return t->status == USB_TRANSFER_STATUS_STALL ? ESP_ERR_NOT_SUPPORTED : ESP_FAIL;
    }
    if (!data) {
        return ESP_OK;
    }
    *data = t->data_buffer + USB_SETUP_PACKET_SIZE;
    *len = t->actual_num_bytes > USB_SETUP_PACKET_SIZE ? t->actual_num_bytes - USB_SETUP_PACKET_SIZE : 0;
    return ESP_OK;
}

static esp_err_t get_report(uint8_t report_type, uint8_t report_id, size_t payload_len,
                            const uint8_t **payload, size_t *len)
{
    const uint8_t prefix = s.desc.uses_report_ids ? 1 : 0;
    const uint8_t *data;
    size_t n;
    esp_err_t err = ctrl_xfer(USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
                            HID_REQ_GET_REPORT, (uint16_t)((report_type << 8) | report_id), s.iface,
                            (uint16_t)(payload_len + prefix), &data, &n);
    if (err != ESP_OK) {
        return err;
    }
    if (n < prefix) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (prefix && data[0] != report_id) {
        UPS_LOGD(TAG, "report 0x%02X answered with ID 0x%02X", report_id, data[0]);
    }
    *payload = data + prefix;
    *len = n - prefix;
    return ESP_OK;
}

static void in_cb(usb_transfer_t *t)
{
    if (t->status == USB_TRANSFER_STATUS_COMPLETED) {
        if (t->actual_num_bytes > 0) {
            const uint8_t prefix = s.desc.uses_report_ids ? 1 : 0;
            const uint8_t id = prefix ? t->data_buffer[0] : 0;
            const uint8_t *payload = t->data_buffer + prefix;
            const size_t len = t->actual_num_bytes - prefix;

            bool changed = false;
            bool contradicts = false;
            xSemaphoreTake(s.lock, portMAX_DELAY);
            decode_report_locked(id, HID_REPORT_INPUT, payload, len, &changed);
            if (changed) {
                contradicts = input_contradicts_poll_locked(id);
            }
            xSemaphoreGive(s.lock);

            if (changed) {
                UPS_LOGV(TAG, "input report 0x%02X changed%s:", id, contradicts ? ", polling" : "");
                ups_log_hex(UPS_LOG_VERBOSE, TAG, t->data_buffer, t->actual_num_bytes);
                if (contradicts) {
                    ups_hid_request_poll();
                }
                notify(UPS_HID_EVENT_INPUT_REPORT);
            }
        }
        if (!s.closing && usb_host_transfer_submit(t) == ESP_OK) {
            return;
        }
    } else if (!s.closing && t->status != USB_TRANSFER_STATUS_NO_DEVICE && t->status != USB_TRANSFER_STATUS_CANCELED) {
        UPS_LOGW(TAG, "interrupt IN transfer failed (status %d); relying on polling", t->status);
    }
    s.in_active = false;
    xSemaphoreGive(s.in_done);
}

/* ------------------------------------------------------------------------- */
/* Device handling (worker task)                                              */
/* ------------------------------------------------------------------------- */

static void free_tables(void)
{
    if (s.paths) {
        for (size_t i = 0; i < s.desc.num_fields; i++) {
            free(s.paths[i]);
        }
    }
    free(s.paths);
    free(s.raw);
    free(s.updated_us);
    free(s.feature_ids);
    hid_report_desc_free(&s.desc);
    s.paths = NULL;
    s.raw = NULL;
    s.updated_us = NULL;
    s.feature_ids = NULL;
    s.num_feature_ids = 0;
}

static bool build_tables(void)
{
    const size_t n = s.desc.num_fields;
    s.paths = calloc(n, sizeof(char *));
    s.raw = calloc(n, sizeof(int32_t));
    s.updated_us = calloc(n, sizeof(int64_t));
    s.feature_ids = calloc(s.desc.num_reports ? s.desc.num_reports : 1, 1);
    if (!s.paths || !s.raw || !s.updated_us || !s.feature_ids) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        s.paths[i] = build_path(&s.desc.fields[i]);
        if (!s.paths[i]) {
            return false;
        }
    }
    for (size_t i = 0; i < s.desc.num_reports; i++) {
        if (s.desc.reports[i].report_type == HID_REPORT_FEATURE && s.desc.reports[i].bits > 0) {
            s.feature_ids[s.num_feature_ids++] = s.desc.reports[i].report_id;
        }
    }
    return true;
}

/* Returns the number of feature reports read successfully. */
static size_t poll_features(void)
{
    size_t ok = 0;
    size_t failed = 0;
    for (size_t i = 0; i < s.num_feature_ids && !s.closing; i++) {
        const uint8_t id = s.feature_ids[i];
        const size_t size = hid_report_size_bytes(&s.desc, id, HID_REPORT_FEATURE);
        const uint8_t *payload;
        size_t len;
        esp_err_t err = get_report(HID_REPORT_FEATURE, id, size, &payload, &len);
        if (err != ESP_OK) {
            UPS_LOGD(TAG, "feature report 0x%02X: %s", id, esp_err_to_name(err));
            failed++;
            if (err == ESP_ERR_TIMEOUT) {
                break;
            }
            continue;
        }
        bool changed = false;
        xSemaphoreTake(s.lock, portMAX_DELAY);
        decode_report_locked(id, HID_REPORT_FEATURE, payload, len, &changed);
        xSemaphoreGive(s.lock);
        if (changed) {
            UPS_LOGV(TAG, "feature report 0x%02X changed:", id);
            ups_log_hex(UPS_LOG_VERBOSE, TAG, payload, len);
        }
        ok++;
    }
    UPS_LOGV(TAG, "polled %u feature reports (%u failed)", (unsigned)ok, (unsigned)failed);
    if (ok > 0) {
        notify(UPS_HID_EVENT_POLLED);
    }
    return ok;
}

static esp_err_t start_interrupt_in(uint16_t mps)
{
    /* Largest input report (or feature report, see in_cb), plus the ID byte, rounded up to MPS. */
    size_t max_len = 0;
    for (size_t i = 0; i < s.desc.num_reports; i++) {
        const size_t bytes = (s.desc.reports[i].bits + 7) / 8;
        if (bytes > max_len) {
            max_len = bytes;
        }
    }
    max_len += s.desc.uses_report_ids ? 1 : 0;
    size_t size = ((max_len + mps - 1) / mps) * mps;
    if (size == 0) {
        size = mps;
    }

    ESP_RETURN_ON_ERROR(usb_host_transfer_alloc(size, 0, &s.in_xfer), TAG, "alloc IN transfer");
    s.in_xfer->num_bytes = (int)size;
    s.in_xfer->device_handle = s.dev;
    s.in_xfer->bEndpointAddress = s.in_ep;
    s.in_xfer->callback = in_cb;
    s.in_xfer->context = NULL;
    s.in_xfer->timeout_ms = 0;

    xSemaphoreTake(s.in_done, 0);
    s.in_active = true;
    esp_err_t err = usb_host_transfer_submit(s.in_xfer);
    if (err != ESP_OK) {
        s.in_active = false;
    }
    return err;
}

static void close_device(void)
{
    if (!s.dev) {
        return;
    }
    s.closing = true;

    if (s.in_active) {
        usb_host_endpoint_halt(s.dev, s.in_ep);
        usb_host_endpoint_flush(s.dev, s.in_ep);
        if (xSemaphoreTake(s.in_done, pdMS_TO_TICKS(1000)) != pdTRUE) {
            UPS_LOGW(TAG, "IN transfer did not finish");
        }
        usb_host_endpoint_clear(s.dev, s.in_ep);
    }
    if (s.ctrl_pending && xSemaphoreTake(s.ctrl_done, pdMS_TO_TICKS(CTRL_TIMEOUT_MS)) == pdTRUE) {
        s.ctrl_pending = false;
    }

    usb_host_interface_release(s.client, s.dev, s.iface);
    usb_host_device_close(s.client, s.dev);

    xSemaphoreTake(s.lock, portMAX_DELAY);
    const bool was_connected = s.connected;
    s.connected = false;
    s.dev = NULL;
    free_tables();
    memset(&s.info, 0, sizeof(s.info));
    xSemaphoreGive(s.lock);

    if (!s.in_active) {
        usb_host_transfer_free(s.in_xfer);
        s.in_xfer = NULL;
    }
    s.closing = false;

    if (was_connected) {
        UPS_LOGI(TAG, "UPS disconnected");
        notify(UPS_HID_EVENT_DISCONNECTED);
    }
}

static esp_err_t open_device(uint8_t addr)
{
    ESP_RETURN_ON_ERROR(usb_host_device_open(s.client, addr, &s.dev), TAG, "open device %u", addr);

    const usb_device_desc_t *dev_desc;
    const usb_config_desc_t *cfg_desc;
    usb_device_info_t dev_info;
    ESP_ERROR_CHECK(usb_host_get_device_descriptor(s.dev, &dev_desc));
    ESP_ERROR_CHECK(usb_host_get_active_config_descriptor(s.dev, &cfg_desc));
    ESP_ERROR_CHECK(usb_host_device_info(s.dev, &dev_info));

    ups_hid_device_info_t info = { .vid = dev_desc->idVendor, .pid = dev_desc->idProduct };
    str_desc_to_ascii(dev_info.str_desc_manufacturer, info.manufacturer, sizeof(info.manufacturer));
    str_desc_to_ascii(dev_info.str_desc_product, info.product, sizeof(info.product));
    str_desc_to_ascii(dev_info.str_desc_serial_num, info.serial, sizeof(info.serial));
    UPS_LOGI(TAG, "device %04X:%04X \"%s\" \"%s\" serial \"%s\" (%s speed)", info.vid, info.pid,
             info.manufacturer, info.product, info.serial,
             dev_info.speed == USB_SPEED_LOW ? "low" : dev_info.speed == USB_SPEED_FULL ? "full" : "high");

    /* Find the HID interface, its report descriptor length and its interrupt IN endpoint. */
    const usb_intf_desc_t *intf = NULL;
    uint16_t report_len = 0;
    uint16_t in_mps = 0;
    s.in_ep = 0;
    int offset = 0;
    const usb_standard_desc_t *d = (const usb_standard_desc_t *)cfg_desc;
    while ((d = usb_parse_next_descriptor(d, cfg_desc->wTotalLength, &offset)) != NULL) {
        if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_INTERFACE) {
            if (intf) {
                break;
            }
            const usb_intf_desc_t *i = (const usb_intf_desc_t *)d;
            if (i->bInterfaceClass == USB_CLASS_HID && i->bAlternateSetting == 0) {
                intf = i;
            }
        } else if (intf && d->bDescriptorType == HID_DESC_TYPE_HID && d->bLength >= 9) {
            const uint8_t *raw = (const uint8_t *)d;
            const uint8_t num = raw[5];
            for (uint8_t k = 0; k < num && 6 + 3 * k + 2 < d->bLength; k++) {
                if (raw[6 + 3 * k] == HID_DESC_TYPE_REPORT) {
                    report_len = raw[7 + 3 * k] | (raw[8 + 3 * k] << 8);
                }
            }
        } else if (intf && d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_ENDPOINT) {
            const usb_ep_desc_t *ep = (const usb_ep_desc_t *)d;
            if (USB_EP_DESC_GET_XFERTYPE(ep) == USB_TRANSFER_TYPE_INTR && USB_EP_DESC_GET_EP_DIR(ep)) {
                s.in_ep = ep->bEndpointAddress;
                in_mps = USB_EP_DESC_GET_MPS(ep);
            }
        }
    }
    if (!intf) {
        UPS_LOGI(TAG, "device %04X:%04X has no HID interface, ignoring", info.vid, info.pid);
        usb_host_device_close(s.client, s.dev);
        s.dev = NULL;
        return ESP_ERR_NOT_SUPPORTED;
    }
    s.iface = intf->bInterfaceNumber;

    esp_err_t err = usb_host_interface_claim(s.client, s.dev, s.iface, 0);
    if (err != ESP_OK) {
        UPS_LOGE(TAG, "claim interface %u: %s", s.iface, esp_err_to_name(err));
        usb_host_device_close(s.client, s.dev);
        s.dev = NULL;
        return err;
    }

    /* Read and parse the report descriptor. */
    if (report_len == 0) {
        report_len = REPORT_DESC_FALLBACK_LEN;
    }
    const uint8_t *rd;
    size_t rd_len = 0;
    err = ctrl_xfer(USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_STANDARD | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
                  USB_B_REQUEST_GET_DESCRIPTOR, HID_DESC_TYPE_REPORT << 8, s.iface, report_len, &rd, &rd_len);
    if (err != ESP_OK || rd_len == 0) {
        UPS_LOGE(TAG, "read report descriptor: %s", esp_err_to_name(err));
        goto fail;
    }
    UPS_LOGI(TAG, "report descriptor: %u bytes", (unsigned)rd_len);
    ups_log_hex(UPS_LOG_VERBOSE, TAG, rd, rd_len);

    xSemaphoreTake(s.lock, portMAX_DELAY);
    bool parsed = hid_parse_report_descriptor(rd, rd_len, &s.desc);
    bool ok = parsed && is_power_device(&s.desc) && build_tables();
    if (ok) {
        s.info = info;
    } else {
        free_tables();
    }
    xSemaphoreGive(s.lock);
    if (!ok) {
        UPS_LOGW(TAG, "device %04X:%04X is not a HID power device, ignoring", info.vid, info.pid);
        err = ESP_ERR_NOT_SUPPORTED;
        goto fail;
    }
    UPS_LOGI(TAG, "parsed %u fields in %u reports (%u feature reports, report IDs %s)",
             (unsigned)s.desc.num_fields, (unsigned)s.desc.num_reports, (unsigned)s.num_feature_ids,
             s.desc.uses_report_ids ? "yes" : "no");

    /* No SET_IDLE here: the Back-UPS BX500MI never completes it, and the stuck
     * request blocks all later control transfers. The UPS therefore repeats its
     * input reports every ~24 ms; in_cb only notifies on changes. */
    if (s.in_ep && in_mps) {
        err = start_interrupt_in(in_mps);
        if (err != ESP_OK) {
            UPS_LOGW(TAG, "interrupt IN endpoint 0x%02X unusable: %s", s.in_ep, esp_err_to_name(err));
        }
    } else {
        UPS_LOGW(TAG, "no interrupt IN endpoint; using polling only");
    }

    xSemaphoreTake(s.lock, portMAX_DELAY);
    s.connected = true;
    xSemaphoreGive(s.lock);
    notify(UPS_HID_EVENT_CONNECTED);
    return ESP_OK;

fail:
    usb_host_interface_release(s.client, s.dev, s.iface);
    usb_host_device_close(s.client, s.dev);
    s.dev = NULL;
    return err;
}

/* The APC Back-UPS sometimes stops answering control requests: a GET_REPORT never
 * completes. The USB Host Library cannot time out or cancel a control transfer
 * (usb_transfer_t.timeout_ms is not implemented, EP0 cannot be halted), so the
 * worker switches the root port off. That ends the transfer with NO_DEVICE and
 * produces a regular disconnect; after close_device() the port is switched on
 * again, the UPS gets a bus reset and enumerates afresh. A board restart remains
 * the fallback if the UPS does not come back. */
static bool start_port_power_cycle(void)
{
    esp_err_t err = usb_host_lib_set_root_port_power(false);
    if (err != ESP_OK) {
        UPS_LOGE(TAG, "switching the USB port off: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

static void worker_task(void *arg)
{
    int64_t next_poll_us = 0;
    int64_t last_poll_us = 0;
    int64_t last_ok_poll_us = 0;
    int64_t recovery_started_us = 0;   /* 0: no port power cycle in progress */
    bool port_off = false;
    int stuck_polls = 0;
    for (;;) {
        TickType_t wait = portMAX_DELAY;
        if (recovery_started_us) {
            wait = pdMS_TO_TICKS(100);
        } else if (s.connected) {
            const int64_t remaining_us = next_poll_us - esp_timer_get_time();
            wait = remaining_us > 0 ? pdMS_TO_TICKS(remaining_us / 1000) : 0;
        }

        worker_msg_t msg;
        if (xQueueReceive(s.queue, &msg, wait) == pdTRUE) {
            switch (msg.type) {
            case MSG_NEW_DEV:
                if (s.dev) {
                    UPS_LOGW(TAG, "ignoring device %u, a UPS is already attached", msg.addr);
                } else if (open_device(msg.addr) == ESP_OK) {
                    next_poll_us = 0;  /* poll right away */
                    last_ok_poll_us = esp_timer_get_time();
                    stuck_polls = 0;
                }
                break;
            case MSG_DEV_GONE:
                if (s.dev && msg.dev == s.dev) {
                    close_device();
                } else {
                    s.closing = false;
                }
                break;
            case MSG_POLL: {
                const int64_t earliest = last_poll_us + MIN_POLL_SPACING_US;
                if (earliest < next_poll_us) {
                    next_poll_us = earliest;
                }
                break;
            }
            }
            continue;
        }

        if (recovery_started_us) {
            const int64_t now = esp_timer_get_time();
            /* Power the port on again once the old device is closed. The hub driver
             * refuses while it still recycles the port, so retry until it accepts. */
            if (port_off && !s.dev && now - recovery_started_us >= PORT_OFF_US &&
                usb_host_lib_set_root_port_power(true) == ESP_OK) {
                port_off = false;
                UPS_LOGI(TAG, "USB port switched on again, waiting for the UPS");
            }
            if (now - recovery_started_us > RECOVERY_TIMEOUT_US) {
                UPS_LOGE(TAG, "UPS did not come back after the USB port power cycle, restarting");
                esp_restart();
            }
        }

        if (s.connected && esp_timer_get_time() >= next_poll_us) {
            last_poll_us = esp_timer_get_time();
            if (poll_features() > 0) {
                last_ok_poll_us = esp_timer_get_time();
                stuck_polls = 0;
                if (recovery_started_us) {
                    UPS_LOGI(TAG, "UPS answers again after %lld ms",
                             (last_ok_poll_us - recovery_started_us) / 1000);
                    recovery_started_us = 0;
                }
            } else if (s.ctrl_pending && !recovery_started_us && ++stuck_polls >= STUCK_POLLS_TO_RECOVER) {
                UPS_LOGW(TAG, "UPS stopped answering control requests, power-cycling the USB port");
                if (start_port_power_cycle()) {
                    recovery_started_us = esp_timer_get_time();
                    port_off = true;
                }
            } else if (esp_timer_get_time() - last_ok_poll_us > POLL_WATCHDOG_US) {
                UPS_LOGE(TAG, "no successful poll for %lld s, restarting", POLL_WATCHDOG_US / 1000000);
                esp_restart();
            }
            next_poll_us = esp_timer_get_time() + (int64_t)s.cfg.poll_interval_ms * 1000;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* USB host tasks                                                             */
/* ------------------------------------------------------------------------- */

static void client_event_cb(const usb_host_client_event_msg_t *event, void *arg)
{
    worker_msg_t msg = { 0 };
    switch (event->event) {
    case USB_HOST_CLIENT_EVENT_NEW_DEV:
        msg.type = MSG_NEW_DEV;
        msg.addr = event->new_dev.address;
        break;
    case USB_HOST_CLIENT_EVENT_DEV_GONE:
        msg.type = MSG_DEV_GONE;
        msg.dev = event->dev_gone.dev_hdl;
        s.closing = true;              /* stop resubmitting the IN transfer right away */
        break;
    default:
        return;
    }
    if (xQueueSend(s.queue, &msg, 0) != pdTRUE) {
        UPS_LOGE(TAG, "worker queue full, dropped event %d", event->event);
    }
}

static void client_task(void *arg)
{
    for (;;) {
        usb_host_client_handle_events(s.client, portMAX_DELAY);
    }
}

static void usb_lib_task(void *arg)
{
    TaskHandle_t parent = (TaskHandle_t)arg;
    const usb_host_config_t host_config = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LOWMED,
        .peripheral_map = 0,           /* default: high-speed OTG port */
    };
    ESP_ERROR_CHECK(usb_host_install(&host_config));
    xTaskNotifyGive(parent);

    for (;;) {
        uint32_t flags = 0;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
        if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            usb_host_device_free_all();
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Public API                                                                 */
/* ------------------------------------------------------------------------- */

esp_err_t ups_hid_start(const ups_hid_config_t *config)
{
    memset(&s, 0, sizeof(s));
    s.cfg = *config;
    if (s.cfg.poll_interval_ms == 0) {
        s.cfg.poll_interval_ms = 10000;
    }

    s.queue = xQueueCreate(8, sizeof(worker_msg_t));
    s.lock = xSemaphoreCreateMutex();
    s.ctrl_done = xSemaphoreCreateBinary();
    s.in_done = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(s.queue && s.lock && s.ctrl_done && s.in_done, ESP_ERR_NO_MEM, TAG, "sync objects");

    BaseType_t ok = xTaskCreatePinnedToCore(usb_lib_task, "usb_lib", 4096, xTaskGetCurrentTaskHandle(), 10, NULL, 0);
    ESP_RETURN_ON_FALSE(ok == pdPASS, ESP_ERR_NO_MEM, TAG, "usb_lib task");
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    const usb_host_client_config_t client_config = {
        .is_synchronous = false,
        .max_num_event_msg = 5,
        .async = {
            .client_event_callback = client_event_cb,
            .callback_arg = NULL,
        },
    };
    ESP_RETURN_ON_ERROR(usb_host_client_register(&client_config, &s.client), TAG, "register client");
    ESP_RETURN_ON_ERROR(usb_host_transfer_alloc(USB_SETUP_PACKET_SIZE + CTRL_BUFFER_SIZE, 0, &s.ctrl), TAG,
                        "alloc control transfer");

    ok = xTaskCreatePinnedToCore(client_task, "usb_client", 4096, NULL, 9, NULL, 0);
    ESP_RETURN_ON_FALSE(ok == pdPASS, ESP_ERR_NO_MEM, TAG, "client task");
    ok = xTaskCreatePinnedToCore(worker_task, "ups_worker", 6144, NULL, 5, NULL, 1);
    ESP_RETURN_ON_FALSE(ok == pdPASS, ESP_ERR_NO_MEM, TAG, "worker task");

    UPS_LOGI(TAG, "USB host running, waiting for UPS");
    return ESP_OK;
}

bool ups_hid_is_connected(void)
{
    return s.connected;
}

bool ups_hid_get_device_info(ups_hid_device_info_t *info)
{
    xSemaphoreTake(s.lock, portMAX_DELAY);
    const bool connected = s.connected;
    if (connected) {
        *info = s.info;
    }
    xSemaphoreGive(s.lock);
    return connected;
}

bool ups_hid_get_value(const char *path_suffix, double *value)
{
    bool found = false;
    xSemaphoreTake(s.lock, portMAX_DELAY);
    if (s.connected) {
        /* Feature reports win over input reports (see the comment at the top of the
         * file). Among fields of the same type, the most recently updated one wins. */
        int best_rank = 0;
        int64_t best_us = 0;
        size_t best = 0;
        for (size_t i = 0; i < s.desc.num_fields; i++) {
            const uint8_t type = s.desc.fields[i].report_type;
            if (type == HID_REPORT_OUTPUT || s.updated_us[i] == 0) {
                continue;
            }
            const int rank = type == HID_REPORT_FEATURE ? 2 : 1;
            if (rank < best_rank || (rank == best_rank && s.updated_us[i] <= best_us)) {
                continue;
            }
            if (suffix_match(s.paths[i], path_suffix)) {
                best_rank = rank;
                best_us = s.updated_us[i];
                best = i;
                found = true;
            }
        }
        if (found) {
            *value = hid_field_to_physical(&s.desc.fields[best], s.raw[best]);
        }
    }
    xSemaphoreGive(s.lock);
    return found;
}

void ups_hid_request_poll(void)
{
    const worker_msg_t msg = { .type = MSG_POLL };
    xQueueSend(s.queue, &msg, 0);
}

void ups_hid_dump(void)
{
    /* Format each line under the lock, but log it without holding the lock: logging
     * all fields takes ~0.8 s at 115200 baud, and the USB client task needs the lock
     * for every input report (every ~24 ms) before it can deliver other callbacks. */
    static const char type_char[] = { '?', 'I', 'O', 'F' };
    char line[200];
    size_t count = 0;

    xSemaphoreTake(s.lock, portMAX_DELAY);
    if (s.connected) {
        count = s.desc.num_fields;
    }
    xSemaphoreGive(s.lock);
    if (count == 0) {
        UPS_LOGI(TAG, "no UPS attached");
        return;
    }
    UPS_LOGI(TAG, "---- %u fields (type, report ID, path = value [raw, logical range, unit, exponent]) ----",
             (unsigned)count);

    for (size_t i = 0; i < count; i++) {
        bool skip = false;
        xSemaphoreTake(s.lock, portMAX_DELAY);
        if (!s.connected || i >= s.desc.num_fields) {
            xSemaphoreGive(s.lock);
            break;                     /* UPS unplugged during the dump */
        }
        const hid_field_t *f = &s.desc.fields[i];
        if (f->report_type == HID_REPORT_OUTPUT) {
            skip = true;
        } else if (s.updated_us[i] == 0) {
            snprintf(line, sizeof(line), "%c 0x%02X %-58s = n/a", type_char[f->report_type & 3], f->report_id,
                     s.paths[i]);
        } else {
            snprintf(line, sizeof(line), "%c 0x%02X %-58s = %g [%" PRId32 ", %" PRId32 "..%" PRId32 ", 0x%" PRIX32 ", %d]",
                     type_char[f->report_type & 3], f->report_id, s.paths[i], hid_field_to_physical(f, s.raw[i]),
                     s.raw[i], f->logical_min, f->logical_max, f->unit, f->unit_exponent);
        }
        xSemaphoreGive(s.lock);
        if (!skip) {
            UPS_LOGI(TAG, "%s", line);
        }
    }
}
