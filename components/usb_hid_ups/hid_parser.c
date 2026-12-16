#include "hid_parser.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "ups_hid_log.h"

static const char *TAG = "hid_parser";

/* Item types (HID 1.11, 6.2.2.2) */
#define ITEM_TYPE_MAIN   0
#define ITEM_TYPE_GLOBAL 1
#define ITEM_TYPE_LOCAL  2

/* Main item tags */
#define MAIN_INPUT          0x8
#define MAIN_OUTPUT         0x9
#define MAIN_FEATURE        0xB
#define MAIN_COLLECTION     0xA
#define MAIN_END_COLLECTION 0xC

/* Global item tags */
#define GLOBAL_USAGE_PAGE    0x0
#define GLOBAL_LOGICAL_MIN   0x1
#define GLOBAL_LOGICAL_MAX   0x2
#define GLOBAL_PHYSICAL_MIN  0x3
#define GLOBAL_PHYSICAL_MAX  0x4
#define GLOBAL_UNIT_EXPONENT 0x5
#define GLOBAL_UNIT          0x6
#define GLOBAL_REPORT_SIZE   0x7
#define GLOBAL_REPORT_ID     0x8
#define GLOBAL_REPORT_COUNT  0x9
#define GLOBAL_PUSH          0xA
#define GLOBAL_POP           0xB

/* Local item tags */
#define LOCAL_USAGE     0x0
#define LOCAL_USAGE_MIN 0x1
#define LOCAL_USAGE_MAX 0x2

#define MAX_LOCAL_USAGES 64
#define MAX_GLOBAL_STACK 4

typedef struct {
    uint16_t usage_page;
    int32_t logical_min;
    int32_t logical_max;
    int32_t physical_min;
    int32_t physical_max;
    int8_t unit_exponent;
    uint32_t unit;
    uint32_t report_size;
    uint32_t report_count;
    uint8_t report_id;
    /* Raw (unsigned) logical maximum and its item size, to repair a
     * sign-extended maximum such as 0xFF read as -1. */
    uint32_t logical_max_raw;
    uint8_t logical_max_size;
} global_state_t;

typedef struct {
    uint32_t usages[MAX_LOCAL_USAGES];
    size_t num_usages;
    uint32_t usage_min;
    uint32_t usage_max;
    bool has_min;
    bool has_max;
} local_state_t;

typedef struct {
    hid_report_desc_t *out;
    size_t fields_cap;
    size_t reports_cap;
} builder_t;

static int32_t sign_extend(uint32_t v, uint8_t size)
{
    switch (size) {
    case 1: return (int8_t)v;
    case 2: return (int16_t)v;
    default: return (int32_t)v;
    }
}

static hid_report_info_t *find_or_add_report(builder_t *b, uint8_t id, uint8_t type)
{
    hid_report_desc_t *d = b->out;
    for (size_t i = 0; i < d->num_reports; i++) {
        if (d->reports[i].report_id == id && d->reports[i].report_type == type) {
            return &d->reports[i];
        }
    }
    if (d->num_reports == b->reports_cap) {
        size_t cap = b->reports_cap ? b->reports_cap * 2 : 16;
        hid_report_info_t *n = realloc(d->reports, cap * sizeof(*n));
        if (!n) {
            return NULL;
        }
        d->reports = n;
        b->reports_cap = cap;
    }
    hid_report_info_t *r = &d->reports[d->num_reports++];
    r->report_id = id;
    r->report_type = type;
    r->bits = 0;
    return r;
}

static hid_field_t *add_field(builder_t *b)
{
    hid_report_desc_t *d = b->out;
    if (d->num_fields == b->fields_cap) {
        size_t cap = b->fields_cap ? b->fields_cap * 2 : 64;
        hid_field_t *n = realloc(d->fields, cap * sizeof(*n));
        if (!n) {
            return NULL;
        }
        d->fields = n;
        b->fields_cap = cap;
    }
    hid_field_t *f = &d->fields[d->num_fields++];
    memset(f, 0, sizeof(*f));
    return f;
}

/* Usage for the i-th value of a main item. */
static uint32_t local_usage_at(const local_state_t *l, size_t i)
{
    if (l->num_usages > 0) {
        return l->usages[i < l->num_usages ? i : l->num_usages - 1];
    }
    if (l->has_min && l->has_max) {
        uint32_t u = l->usage_min + (uint32_t)i;
        return u <= l->usage_max ? u : l->usage_max;
    }
    return 0;
}

static bool handle_data_item(builder_t *b, uint8_t type, uint32_t flags, const global_state_t *g,
                             const local_state_t *l, const uint32_t *path, uint8_t path_len)
{
    hid_report_info_t *r = find_or_add_report(b, g->report_id, type);
    if (!r) {
        return false;
    }
    const uint32_t size = g->report_size;
    const uint32_t count = g->report_count;
    if (size == 0 || size > 32) {
        /* Values wider than 32 bits are skipped; the offset still advances. */
        r->bits += (uint16_t)(size * count);
        return true;
    }

    if (flags & HID_FLAG_CONSTANT) {
        r->bits += (uint16_t)(size * count);
        return true;
    }

    int32_t lmin = g->logical_min;
    int32_t lmax = g->logical_max;
    if (lmax < lmin && lmin >= 0) {
        /* Descriptor encodes e.g. 255 as a 1-byte 0xFF, which sign-extends to -1. */
        lmax = (int32_t)g->logical_max_raw;
    }

    for (uint32_t i = 0; i < count; i++) {
        hid_field_t *f = add_field(b);
        if (!f) {
            return false;
        }
        f->usage = local_usage_at(l, (flags & HID_FLAG_VARIABLE) ? i : 0);
        memcpy(f->path, path, sizeof(f->path));
        f->path_len = path_len;
        f->logical_min = lmin;
        f->logical_max = lmax;
        f->physical_min = g->physical_min;
        f->physical_max = g->physical_max;
        f->unit = g->unit;
        f->unit_exponent = g->unit_exponent;
        f->report_id = g->report_id;
        f->report_type = type;
        f->bit_offset = r->bits;
        f->bit_size = (uint8_t)size;
        f->flags = (uint8_t)flags;
        r->bits += (uint16_t)size;
    }
    return true;
}

bool hid_parse_report_descriptor(const uint8_t *desc, size_t len, hid_report_desc_t *out)
{
    memset(out, 0, sizeof(*out));
    builder_t b = { .out = out };

    global_state_t g = { 0 };
    global_state_t g_stack[MAX_GLOBAL_STACK];
    size_t g_sp = 0;
    local_state_t l = { 0 };

    uint32_t path[HID_MAX_COLLECTION_DEPTH] = { 0 };
    uint8_t depth = 0;      /* real nesting depth, may exceed HID_MAX_COLLECTION_DEPTH */

    size_t pos = 0;
    while (pos < len) {
        const uint8_t prefix = desc[pos++];

        if (prefix == 0xFE) {
            /* Long item: bDataSize, bLongItemTag, data */
            if (pos + 2 > len) {
                break;
            }
            pos += 2 + desc[pos];
            continue;
        }

        uint8_t size = prefix & 0x03;
        if (size == 3) {
            size = 4;
        }
        const uint8_t type = (prefix >> 2) & 0x03;
        const uint8_t tag = (prefix >> 4) & 0x0F;

        if (pos + size > len) {
            UPS_LOGW(TAG, "truncated item at offset %u", (unsigned)(pos - 1));
            break;
        }
        uint32_t data = 0;
        for (uint8_t i = 0; i < size; i++) {
            data |= (uint32_t)desc[pos + i] << (8 * i);
        }
        pos += size;

        switch (type) {
        case ITEM_TYPE_MAIN:
            switch (tag) {
            case MAIN_INPUT:
            case MAIN_OUTPUT:
            case MAIN_FEATURE: {
                const uint8_t rtype = tag == MAIN_INPUT ? HID_REPORT_INPUT
                                    : tag == MAIN_OUTPUT ? HID_REPORT_OUTPUT
                                    : HID_REPORT_FEATURE;
                const uint8_t plen = depth < HID_MAX_COLLECTION_DEPTH ? depth : HID_MAX_COLLECTION_DEPTH;
                if (!handle_data_item(&b, rtype, data, &g, &l, path, plen)) {
                    UPS_LOGE(TAG, "out of memory");
                    hid_report_desc_free(out);
                    return false;
                }
                break;
            }
            case MAIN_COLLECTION:
                if (depth < HID_MAX_COLLECTION_DEPTH) {
                    path[depth] = local_usage_at(&l, 0);
                }
                depth++;
                break;
            case MAIN_END_COLLECTION:
                if (depth > 0) {
                    depth--;
                    if (depth < HID_MAX_COLLECTION_DEPTH) {
                        path[depth] = 0;
                    }
                }
                break;
            default:
                break;
            }
            memset(&l, 0, sizeof(l));
            break;

        case ITEM_TYPE_GLOBAL:
            switch (tag) {
            case GLOBAL_USAGE_PAGE:    g.usage_page = (uint16_t)data; break;
            case GLOBAL_LOGICAL_MIN:   g.logical_min = sign_extend(data, size); break;
            case GLOBAL_LOGICAL_MAX:
                g.logical_max = sign_extend(data, size);
                g.logical_max_raw = data;
                g.logical_max_size = size;
                break;
            case GLOBAL_PHYSICAL_MIN:  g.physical_min = sign_extend(data, size); break;
            case GLOBAL_PHYSICAL_MAX:  g.physical_max = sign_extend(data, size); break;
            case GLOBAL_UNIT_EXPONENT:
                /* Spec: 4-bit two's complement nibble. Some devices send a full signed byte. */
                if (size == 1 && data <= 0x0F) {
                    g.unit_exponent = (int8_t)(data >= 8 ? (int)data - 16 : (int)data);
                } else {
                    g.unit_exponent = (int8_t)sign_extend(data, size);
                }
                break;
            case GLOBAL_UNIT:          g.unit = data; break;
            case GLOBAL_REPORT_SIZE:   g.report_size = data; break;
            case GLOBAL_REPORT_ID:
                g.report_id = (uint8_t)data;
                out->uses_report_ids = true;
                break;
            case GLOBAL_REPORT_COUNT:  g.report_count = data; break;
            case GLOBAL_PUSH:
                if (g_sp < MAX_GLOBAL_STACK) {
                    g_stack[g_sp++] = g;
                }
                break;
            case GLOBAL_POP:
                if (g_sp > 0) {
                    g = g_stack[--g_sp];
                }
                break;
            default:
                break;
            }
            break;

        case ITEM_TYPE_LOCAL: {
            /* A 4-byte usage carries its own page; shorter ones use the current page. */
            const uint32_t usage = size == 4 ? data : HID_USAGE(g.usage_page, data);
            switch (tag) {
            case LOCAL_USAGE:
                if (l.num_usages < MAX_LOCAL_USAGES) {
                    l.usages[l.num_usages++] = usage;
                }
                break;
            case LOCAL_USAGE_MIN:
                l.usage_min = usage;
                l.has_min = true;
                break;
            case LOCAL_USAGE_MAX:
                l.usage_max = usage;
                l.has_max = true;
                break;
            default:
                break;
            }
            break;
        }

        default:
            break;
        }
    }

    if (depth != 0) {
        UPS_LOGW(TAG, "unbalanced collections (depth %u at end)", depth);
    }
    return true;
}

void hid_report_desc_free(hid_report_desc_t *desc)
{
    free(desc->fields);
    free(desc->reports);
    memset(desc, 0, sizeof(*desc));
}

size_t hid_report_size_bytes(const hid_report_desc_t *desc, uint8_t report_id, uint8_t report_type)
{
    for (size_t i = 0; i < desc->num_reports; i++) {
        if (desc->reports[i].report_id == report_id && desc->reports[i].report_type == report_type) {
            return (desc->reports[i].bits + 7) / 8;
        }
    }
    return 0;
}

int32_t hid_field_extract_raw(const hid_field_t *field, const uint8_t *payload, size_t payload_len)
{
    uint32_t value = 0;
    for (uint8_t i = 0; i < field->bit_size; i++) {
        const uint32_t bit = field->bit_offset + i;
        const size_t byte = bit / 8;
        if (byte >= payload_len) {
            break;
        }
        if (payload[byte] & (1u << (bit % 8))) {
            value |= 1u << i;
        }
    }
    if (field->logical_min < 0 && field->bit_size < 32 && (value & (1u << (field->bit_size - 1)))) {
        value |= ~0u << field->bit_size;
    }
    return (int32_t)value;
}

double hid_field_to_physical(const hid_field_t *field, int32_t raw)
{
    double value = raw;
    /* HID 1.11, 6.2.2.7: physical extent of 0/0 means "same as logical". */
    const bool has_physical = !(field->physical_min == 0 && field->physical_max == 0);
    if (has_physical && field->physical_max > field->physical_min && field->logical_max > field->logical_min) {
        value = (double)(raw - field->logical_min) * (field->physical_max - field->physical_min) /
                (field->logical_max - field->logical_min) + field->physical_min;
    }
    /* An exponent without a unit is a leftover global from an earlier item; ignore it. */
    if (field->unit == 0) {
        return value;
    }
    int exp10 = field->unit_exponent;
    /* HID units are cgs based. For SI linear (system 1) and SI rotation (system 2),
     * convert grams to kilograms; for SI linear also centimetres to metres. A Volt
     * (L2 M1 T-3 I-1) therefore carries 10^-7, which cancels the usual "Unit Exponent 7". */
    const uint8_t system = field->unit & 0x0F;
    if (system == 1 || system == 2) {
        if (system == 1) {
            exp10 -= 2 * hid_unit_nibble(field->unit, 1);
        }
        exp10 -= 3 * hid_unit_nibble(field->unit, 2);
    }
    if (exp10 != 0) {
        value *= pow(10.0, exp10);
    }
    return value;
}

int hid_unit_nibble(uint32_t unit, int index)
{
    const int v = (unit >> (4 * index)) & 0x0F;
    return v >= 8 ? v - 16 : v;
}
