#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* HID report types, as used in the wValue high byte of GET_REPORT. */
typedef enum {
    HID_REPORT_INPUT = 1,
    HID_REPORT_OUTPUT = 2,
    HID_REPORT_FEATURE = 3,
} hid_report_type_t;

#define HID_MAX_COLLECTION_DEPTH 8

/* Main item data flags (HID 1.11, 6.2.2.5) */
#define HID_FLAG_CONSTANT (1u << 0)
#define HID_FLAG_VARIABLE (1u << 1)
#define HID_FLAG_RELATIVE (1u << 2)

/* Extended usage: usage page in the upper 16 bits, usage ID in the lower 16 bits. */
#define HID_USAGE(page, id) (((uint32_t)(page) << 16) | (uint16_t)(id))
#define HID_USAGE_PAGE(u)   ((uint16_t)((u) >> 16))
#define HID_USAGE_ID(u)     ((uint16_t)((u) & 0xFFFF))

/* One data field (one value) inside a report. */
typedef struct {
    uint32_t usage;                              /* extended usage of the value */
    uint32_t path[HID_MAX_COLLECTION_DEPTH];     /* extended usages of the enclosing collections */
    int32_t logical_min;
    int32_t logical_max;
    int32_t physical_min;
    int32_t physical_max;
    uint32_t unit;
    int8_t unit_exponent;
    uint8_t path_len;
    uint8_t report_id;
    uint8_t report_type;                         /* hid_report_type_t */
    uint16_t bit_offset;                         /* offset in the payload, after the report ID byte */
    uint8_t bit_size;
    uint8_t flags;                               /* HID_FLAG_* */
} hid_field_t;

/* Size of one report (one ID, one type). */
typedef struct {
    uint8_t report_id;
    uint8_t report_type;
    uint16_t bits;                               /* payload size in bits, without the report ID byte */
} hid_report_info_t;

typedef struct {
    hid_field_t *fields;
    size_t num_fields;
    hid_report_info_t *reports;
    size_t num_reports;
    bool uses_report_ids;                        /* every report starts with a report ID byte */
} hid_report_desc_t;

/**
 * Parse a HID report descriptor into a flat list of fields.
 * Constant (padding) items produce no fields but still advance the bit offset.
 * The caller frees the result with hid_report_desc_free().
 */
bool hid_parse_report_descriptor(const uint8_t *desc, size_t len, hid_report_desc_t *out);

void hid_report_desc_free(hid_report_desc_t *desc);

/* Report payload size in bytes (without the report ID byte); 0 if the report does not exist. */
size_t hid_report_size_bytes(const hid_report_desc_t *desc, uint8_t report_id, uint8_t report_type);

/* Extract the raw value of a field from a report payload (payload excludes the report ID byte).
 * Sign-extends when the field's logical minimum is negative. */
int32_t hid_field_extract_raw(const hid_field_t *field, const uint8_t *payload, size_t payload_len);

/* Convert a raw value into a physical value in SI units (V, A, W, s, K, Hz),
 * applying physical scaling, the unit exponent and the cgs-to-SI factor. */
double hid_field_to_physical(const hid_field_t *field, int32_t raw);

/* Signed exponent of one unit nibble: 1 length, 2 mass, 3 time, 4 temperature, 5 current. */
int hid_unit_nibble(uint32_t unit, int index);

#ifdef __cplusplus
}
#endif
