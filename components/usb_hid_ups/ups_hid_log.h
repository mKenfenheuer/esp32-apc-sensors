#pragma once

/*
 * Logging for the driver files. The standalone firmware logs through ESP-IDF.
 * Under ESPHome the component defines UPS_HID_EXTERNAL_LOG and implements
 * ups_hid_log(), so the messages reach the ESPHome logger and the Home Assistant
 * log view. ESPHome compiles ESP-IDF's own logging down to errors only.
 */

#include <stddef.h>
#include <stdint.h>

#include "esp_log.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Levels use ESPHome's numbering. */
#define UPS_LOG_ERROR   1
#define UPS_LOG_WARN    2
#define UPS_LOG_INFO    3
#define UPS_LOG_DEBUG   5
#define UPS_LOG_VERBOSE 6

#ifdef UPS_HID_EXTERNAL_LOG
void ups_hid_log(int level, const char *tag, int line, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
#define UPS_LOG(level, tag, fmt, ...) ups_hid_log((level), (tag), __LINE__, fmt, ##__VA_ARGS__)
#else
static inline esp_log_level_t ups_log_to_idf(int level)
{
    return level <= UPS_LOG_INFO ? (esp_log_level_t)level : level == UPS_LOG_DEBUG ? ESP_LOG_DEBUG : ESP_LOG_VERBOSE;
}
#define UPS_LOG(level, tag, fmt, ...) ESP_LOG_LEVEL_LOCAL(ups_log_to_idf(level), (tag), fmt, ##__VA_ARGS__)
#endif

#define UPS_LOGE(tag, fmt, ...) UPS_LOG(UPS_LOG_ERROR, tag, fmt, ##__VA_ARGS__)
#define UPS_LOGW(tag, fmt, ...) UPS_LOG(UPS_LOG_WARN, tag, fmt, ##__VA_ARGS__)
#define UPS_LOGI(tag, fmt, ...) UPS_LOG(UPS_LOG_INFO, tag, fmt, ##__VA_ARGS__)
#define UPS_LOGD(tag, fmt, ...) UPS_LOG(UPS_LOG_DEBUG, tag, fmt, ##__VA_ARGS__)
#define UPS_LOGV(tag, fmt, ...) UPS_LOG(UPS_LOG_VERBOSE, tag, fmt, ##__VA_ARGS__)

/* Log a buffer as hex, 16 bytes per line. */
void ups_log_hex(int level, const char *tag, const uint8_t *buf, size_t len);

#ifdef __cplusplus
}
#endif
