#include "ups_status.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Read the first usage path (in order of preference) the UPS reports. */
static float read_value(const char *const *paths)
{
    double v;
    for (; *paths; paths++) {
        if (ups_hid_get_value(*paths, &v)) {
            return (float)v;
        }
    }
    return UPS_NAN;
}

static bool read_flag(const char *path, bool *flag)
{
    double v;
    if (!ups_hid_get_value(path, &v)) {
        return false;
    }
    *flag = v != 0.0;
    return true;
}

/* Smart Battery date encoding: (year - 1980) * 512 + month * 32 + day */
static void format_date(float value, char *buf, size_t len)
{
    buf[0] = '\0';
    if (isnan(value) || value <= 0) {
        return;
    }
    const unsigned d = (unsigned)value;
    snprintf(buf, len, "%04u-%02u-%02u", 1980 + ((d >> 9) & 0x7F), (d >> 5) & 0x0F, d & 0x1F);
}

#define PATHS(...) ((const char *const[]){ __VA_ARGS__, NULL })

void ups_status_read(ups_status_t *st)
{
    memset(st, 0, sizeof(*st));
    st->connected = ups_hid_get_device_info(&st->device);

    st->battery_charge = read_value(PATHS("PowerSummary.RemainingCapacity", "Battery.RemainingCapacity"));
    st->battery_charge_low = read_value(PATHS("PowerSummary.RemainingCapacityLimit", "Battery.RemainingCapacityLimit"));
    st->battery_charge_warning = read_value(PATHS("PowerSummary.WarningCapacityLimit", "Battery.WarningCapacityLimit"));
    st->battery_runtime = read_value(PATHS("PowerSummary.RunTimeToEmpty", "Battery.RunTimeToEmpty"));
    st->battery_runtime_low = read_value(PATHS("PowerSummary.RemainingTimeLimit", "Battery.RemainingTimeLimit"));
    st->battery_voltage = read_value(PATHS("PowerSummary.Voltage", "Battery.Voltage"));
    st->battery_voltage_nominal = read_value(PATHS("Battery.ConfigVoltage", "PowerSummary.ConfigVoltage"));
    st->input_voltage = read_value(PATHS("Input.Voltage"));
    st->input_voltage_nominal = read_value(PATHS("Input.ConfigVoltage"));
    st->input_transfer_low = read_value(PATHS("Input.LowVoltageTransfer"));
    st->input_transfer_high = read_value(PATHS("Input.HighVoltageTransfer"));
    st->output_voltage = read_value(PATHS("Output.Voltage"));
    st->load = read_value(PATHS("Output.PercentLoad", "PowerConverter.PercentLoad", "PowerSummary.PercentLoad"));
    st->realpower_nominal = read_value(PATHS("ConfigActivePower"));
    st->power_nominal = read_value(PATHS("ConfigApparentPower"));

    /* Measured power if the UPS reports it; otherwise derived from the load, as NUT
     * does. The APC BX500MI reports no power and measures the load only on battery. */
    st->realpower = read_value(PATHS("Output.ActivePower", "PowerConverter.ActivePower", "PowerSummary.ActivePower"));
    if (isnan(st->realpower) && !isnan(st->load) && !isnan(st->realpower_nominal)) {
        st->realpower = st->load * st->realpower_nominal / 100.0f;
    }
    st->power = read_value(PATHS("Output.ApparentPower", "PowerConverter.ApparentPower", "PowerSummary.ApparentPower"));
    if (isnan(st->power) && !isnan(st->load) && !isnan(st->power_nominal)) {
        st->power = st->load * st->power_nominal / 100.0f;
    }
    st->delay_shutdown = read_value(PATHS("PowerSummary.DelayBeforeShutdown", "DelayBeforeShutdown"));

    format_date(read_value(PATHS("Battery.ManufacturerDate", "PowerSummary.ManufacturerDate")),
                st->battery_mfr_date, sizeof(st->battery_mfr_date));
    format_date(read_value(PATHS("UPS.ManufacturerDate")), st->ups_mfr_date, sizeof(st->ups_mfr_date));

    bool ac_present = false;
    bool below_capacity = false;
    bool time_expired = false;
    st->status_valid = read_flag("PresentStatus.ACPresent", &ac_present);
    read_flag("PresentStatus.Charging", &st->charging);
    read_flag("PresentStatus.Discharging", &st->discharging);
    read_flag("PresentStatus.FullyCharged", &st->fully_charged);
    read_flag("PresentStatus.BelowRemainingCapacityLimit", &below_capacity);
    read_flag("PresentStatus.RemainingTimeLimitExpired", &time_expired);
    read_flag("PresentStatus.NeedReplacement", &st->replace_battery);
    read_flag("PresentStatus.Overload", &st->overload);
    read_flag("PresentStatus.ShutdownImminent", &st->shutdown_imminent);

    if (!st->status_valid && read_flag("PresentStatus.Discharging", &st->discharging)) {
        /* No ACPresent bit: derive the mains state from the discharge flag. */
        ac_present = !st->discharging;
        st->status_valid = true;
    }
    st->online = st->status_valid && ac_present;
    st->on_battery = st->status_valid && !ac_present;
    st->low_battery = below_capacity || time_expired || st->shutdown_imminent;
}

void ups_status_format_flags(const ups_status_t *st, char *buf, size_t buf_len)
{
    size_t n = 0;
    buf[0] = '\0';
#define ADD(cond, txt)                                                                  \
    do {                                                                                \
        if ((cond) && n < buf_len) {                                                    \
            n += snprintf(buf + n, buf_len - n, "%s%s", n ? " " : "", (txt));           \
        }                                                                               \
    } while (0)
    if (!st->connected) {
        ADD(true, "OFFLINE");
        return;
    }
    ADD(st->online, "OL");
    ADD(st->on_battery, "OB");
    ADD(st->charging, "CHRG");
    ADD(st->discharging, "DISCHRG");
    ADD(st->low_battery, "LB");
    ADD(st->replace_battery, "RB");
    ADD(st->overload, "OVER");
    ADD(st->shutdown_imminent, "FSD");
#undef ADD
}

static int json_num(char *buf, size_t len, const char *key, float v, int decimals)
{
    if (isnan(v)) {
        return 0;
    }
    return snprintf(buf, len, ",\"%s\":%.*f", key, decimals, v);
}

int ups_status_to_json(const ups_status_t *st, char *buf, size_t buf_len)
{
    char flags[48];
    ups_status_format_flags(st, flags, sizeof(flags));

    int n = snprintf(buf, buf_len, "{\"ups.status\":\"%s\"", flags);
    if (st->connected) {
        n += snprintf(buf + n, buf_len > (size_t)n ? buf_len - n : 0,
                      ",\"device.mfr\":\"%s\",\"device.model\":\"%s\",\"device.serial\":\"%s\","
                      "\"ups.vendorid\":\"%04x\",\"ups.productid\":\"%04x\"",
                      st->device.manufacturer, st->device.product, st->device.serial, st->device.vid, st->device.pid);
    }
#define NUM(key, v, d) n += json_num(buf + n, buf_len > (size_t)n ? buf_len - n : 0, key, v, d)
    NUM("battery.charge", st->battery_charge, 0);
    NUM("battery.charge.low", st->battery_charge_low, 0);
    NUM("battery.charge.warning", st->battery_charge_warning, 0);
    NUM("battery.runtime", st->battery_runtime, 0);
    NUM("battery.runtime.low", st->battery_runtime_low, 0);
    NUM("battery.voltage", st->battery_voltage, 2);
    NUM("battery.voltage.nominal", st->battery_voltage_nominal, 1);
    NUM("input.voltage", st->input_voltage, 1);
    NUM("input.voltage.nominal", st->input_voltage_nominal, 0);
    NUM("input.transfer.low", st->input_transfer_low, 0);
    NUM("input.transfer.high", st->input_transfer_high, 0);
    NUM("output.voltage", st->output_voltage, 1);
    NUM("ups.load", st->load, 0);
    NUM("ups.realpower", st->realpower, 0);
    NUM("ups.realpower.nominal", st->realpower_nominal, 0);
    NUM("ups.power", st->power, 0);
    NUM("ups.power.nominal", st->power_nominal, 0);
    NUM("ups.delay.shutdown", st->delay_shutdown, 0);
#undef NUM
    if (st->battery_mfr_date[0]) {
        n += snprintf(buf + n, buf_len > (size_t)n ? buf_len - n : 0, ",\"battery.mfr.date\":\"%s\"",
                      st->battery_mfr_date);
    }
    if (st->ups_mfr_date[0]) {
        n += snprintf(buf + n, buf_len > (size_t)n ? buf_len - n : 0, ",\"ups.mfr.date\":\"%s\"",
                      st->ups_mfr_date);
    }
    n += snprintf(buf + n, buf_len > (size_t)n ? buf_len - n : 0, "}");
    return n;
}
