#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HID_PAGE_POWER_DEVICE  0x84
#define HID_PAGE_BATTERY_SYSTEM 0x85

/* Name of an extended usage on the Power Device (0x84) or Battery System (0x85)
 * page, e.g. "RemainingCapacity". Returns NULL for unknown usages. */
const char *hid_usage_name(uint32_t usage);

/* Write a usage name into buf: the known name, or "PPPP:UUUU" in hex. */
void hid_usage_format(uint32_t usage, char *buf, size_t buf_len);

#ifdef __cplusplus
}
#endif
