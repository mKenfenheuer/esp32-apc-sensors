#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ups_hid.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Value not reported by the UPS. */
#define UPS_NAN __builtin_nanf("")

/* UPS snapshot. Variable names follow the Network UPS Tools (NUT) conventions. */
typedef struct {
    bool connected;
    ups_hid_device_info_t device;

    /* ups.status flags */
    bool online;                  /* OL: on mains */
    bool on_battery;              /* OB */
    bool charging;                /* CHRG */
    bool discharging;             /* DISCHRG */
    bool low_battery;             /* LB */
    bool replace_battery;         /* RB */
    bool overload;                /* OVER */
    bool shutdown_imminent;       /* FSD */
    bool fully_charged;
    bool status_valid;

    float battery_charge;         /* battery.charge, % */
    float battery_charge_low;     /* battery.charge.low, % */
    float battery_charge_warning; /* battery.charge.warning, % */
    float battery_runtime;        /* battery.runtime, s */
    float battery_runtime_low;    /* battery.runtime.low, s */
    float battery_voltage;        /* battery.voltage, V */
    float battery_voltage_nominal;/* battery.voltage.nominal, V */
    float input_voltage;          /* input.voltage, V */
    float input_voltage_nominal;  /* input.voltage.nominal, V */
    float input_transfer_low;     /* input.transfer.low, V */
    float input_transfer_high;    /* input.transfer.high, V */
    float output_voltage;         /* output.voltage, V */
    float load;                   /* ups.load, % */
    float realpower;              /* ups.realpower, W: reported, or load * realpower_nominal */
    float realpower_nominal;      /* ups.realpower.nominal, W */
    float power;                  /* ups.power, VA: reported, or load * power_nominal */
    float power_nominal;          /* ups.power.nominal, VA */
    float delay_shutdown;         /* ups.delay.shutdown, s */
    char battery_mfr_date[16];    /* battery.mfr.date, YYYY-MM-DD (APC reports 2001-01-01 until set) */
    char ups_mfr_date[16];        /* ups.mfr.date, YYYY-MM-DD */
} ups_status_t;

/* Read the current values from the HID driver into a snapshot. */
void ups_status_read(ups_status_t *status);

/* NUT style status string, e.g. "OL CHRG" or "OB DISCHRG LB". */
void ups_status_format_flags(const ups_status_t *status, char *buf, size_t buf_len);

/* Single-line JSON object with all known values. Returns the length written. */
int ups_status_to_json(const ups_status_t *status, char *buf, size_t buf_len);

#ifdef __cplusplus
}
#endif
