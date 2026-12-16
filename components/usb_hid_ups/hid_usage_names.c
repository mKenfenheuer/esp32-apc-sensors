#include "hid_usage_names.h"

#include <stdio.h>

#include "hid_parser.h"

typedef struct {
    uint16_t id;
    const char *name;
} usage_name_t;

/* USB HID Usage Tables for Power Devices 1.0, page 0x84 */
static const usage_name_t power_device_usages[] = {
    { 0x01, "iName" },
    { 0x02, "PresentStatus" },
    { 0x03, "ChangedStatus" },
    { 0x04, "UPS" },
    { 0x05, "PowerSupply" },
    { 0x10, "BatterySystem" },
    { 0x11, "BatterySystemID" },
    { 0x12, "Battery" },
    { 0x13, "BatteryID" },
    { 0x14, "Charger" },
    { 0x15, "ChargerID" },
    { 0x16, "PowerConverter" },
    { 0x17, "PowerConverterID" },
    { 0x18, "OutletSystem" },
    { 0x19, "OutletSystemID" },
    { 0x1A, "Input" },
    { 0x1B, "InputID" },
    { 0x1C, "Output" },
    { 0x1D, "OutputID" },
    { 0x1E, "Flow" },
    { 0x1F, "FlowID" },
    { 0x20, "Outlet" },
    { 0x21, "OutletID" },
    { 0x22, "Gang" },
    { 0x23, "GangID" },
    { 0x24, "PowerSummary" },
    { 0x25, "PowerSummaryID" },
    { 0x30, "Voltage" },
    { 0x31, "Current" },
    { 0x32, "Frequency" },
    { 0x33, "ApparentPower" },
    { 0x34, "ActivePower" },
    { 0x35, "PercentLoad" },
    { 0x36, "Temperature" },
    { 0x37, "Humidity" },
    { 0x38, "BadCount" },
    { 0x40, "ConfigVoltage" },
    { 0x41, "ConfigCurrent" },
    { 0x42, "ConfigFrequency" },
    { 0x43, "ConfigApparentPower" },
    { 0x44, "ConfigActivePower" },
    { 0x45, "ConfigPercentLoad" },
    { 0x46, "ConfigTemperature" },
    { 0x47, "ConfigHumidity" },
    { 0x50, "SwitchOnControl" },
    { 0x51, "SwitchOffControl" },
    { 0x52, "ToggleControl" },
    { 0x53, "LowVoltageTransfer" },
    { 0x54, "HighVoltageTransfer" },
    { 0x55, "DelayBeforeReboot" },
    { 0x56, "DelayBeforeStartup" },
    { 0x57, "DelayBeforeShutdown" },
    { 0x58, "Test" },
    { 0x59, "ModuleReset" },
    { 0x5A, "AudibleAlarmControl" },
    { 0x60, "Present" },
    { 0x61, "Good" },
    { 0x62, "InternalFailure" },
    { 0x63, "VoltageOutOfRange" },
    { 0x64, "FrequencyOutOfRange" },
    { 0x65, "Overload" },
    { 0x66, "OverCharged" },
    { 0x67, "OverTemperature" },
    { 0x68, "ShutdownRequested" },
    { 0x69, "ShutdownImminent" },
    { 0x6B, "SwitchOnOff" },
    { 0x6C, "Switchable" },
    { 0x6D, "Used" },
    { 0x6E, "Boost" },
    { 0x6F, "Buck" },
    { 0x70, "Initialized" },
    { 0x71, "Tested" },
    { 0x72, "AwaitingPower" },
    { 0x73, "CommunicationLost" },
    { 0xFD, "iManufacturer" },
    { 0xFE, "iProduct" },
    { 0xFF, "iSerialNumber" },
};

/* USB HID Usage Tables for Power Devices 1.0, page 0x85 */
static const usage_name_t battery_system_usages[] = {
    { 0x01, "SMBBatteryMode" },
    { 0x02, "SMBBatteryStatus" },
    { 0x03, "SMBAlarmWarning" },
    { 0x04, "SMBChargerMode" },
    { 0x05, "SMBChargerStatus" },
    { 0x06, "SMBChargerSpecInfo" },
    { 0x07, "SMBSelectorState" },
    { 0x08, "SMBSelectorPresets" },
    { 0x09, "SMBSelectorInfo" },
    { 0x16, "OutputConnection" },
    { 0x17, "ChargerConnection" },
    { 0x18, "BatteryInsertion" },
    { 0x19, "Usenext" },
    { 0x1A, "OKToUse" },
    { 0x1B, "BatterySupported" },
    { 0x1C, "SelectorRevision" },
    { 0x1D, "ChargingIndicator" },
    { 0x28, "ManufacturerAccess" },
    { 0x29, "RemainingCapacityLimit" },
    { 0x2A, "RemainingTimeLimit" },
    { 0x2B, "AtRate" },
    { 0x2C, "CapacityMode" },
    { 0x2D, "BroadcastToCharger" },
    { 0x2E, "PrimaryBattery" },
    { 0x2F, "ChargeController" },
    { 0x40, "TerminateCharge" },
    { 0x41, "TerminateDischarge" },
    { 0x42, "BelowRemainingCapacityLimit" },
    { 0x43, "RemainingTimeLimitExpired" },
    { 0x44, "Charging" },
    { 0x45, "Discharging" },
    { 0x46, "FullyCharged" },
    { 0x47, "FullyDischarged" },
    { 0x48, "ConditioningFlag" },
    { 0x49, "AtRateOK" },
    { 0x4A, "SMBErrorCode" },
    { 0x4B, "NeedReplacement" },
    { 0x60, "AtRateTimeToFull" },
    { 0x61, "AtRateTimeToEmpty" },
    { 0x62, "AverageCurrent" },
    { 0x63, "MaxError" },
    { 0x64, "RelativeStateOfCharge" },
    { 0x65, "AbsoluteStateOfCharge" },
    { 0x66, "RemainingCapacity" },
    { 0x67, "FullChargeCapacity" },
    { 0x68, "RunTimeToEmpty" },
    { 0x69, "AverageTimeToEmpty" },
    { 0x6A, "AverageTimeToFull" },
    { 0x6B, "CycleCount" },
    { 0x80, "BattPackModelLevel" },
    { 0x81, "InternalChargeController" },
    { 0x82, "PrimaryBatterySupport" },
    { 0x83, "DesignCapacity" },
    { 0x84, "SpecificationInfo" },
    { 0x85, "ManufacturerDate" },
    { 0x86, "SerialNumber" },
    { 0x87, "iManufacturerName" },
    { 0x88, "iDeviceName" },
    { 0x89, "iDeviceChemistry" },
    { 0x8A, "ManufacturerData" },
    { 0x8B, "Rechargeable" },
    { 0x8C, "WarningCapacityLimit" },
    { 0x8D, "CapacityGranularity1" },
    { 0x8E, "CapacityGranularity2" },
    { 0x8F, "iOEMInformation" },
    { 0xC0, "InhibitCharge" },
    { 0xC1, "EnablePolling" },
    { 0xC2, "ResetToZero" },
    { 0xD0, "ACPresent" },
    { 0xD1, "BatteryPresent" },
    { 0xD2, "PowerFail" },
    { 0xD3, "AlarmInhibited" },
    { 0xD4, "ThermistorUnderRange" },
    { 0xD5, "ThermistorHot" },
    { 0xD6, "ThermistorCold" },
    { 0xD7, "ThermistorOverRange" },
    { 0xD8, "VoltageOutOfRange" },
    { 0xD9, "CurrentOutOfRange" },
    { 0xDA, "CurrentNotRegulated" },
    { 0xDB, "VoltageNotRegulated" },
    { 0xDC, "MasterMode" },
};

static const char *lookup(const usage_name_t *table, size_t n, uint16_t id)
{
    for (size_t i = 0; i < n; i++) {
        if (table[i].id == id) {
            return table[i].name;
        }
    }
    return NULL;
}

const char *hid_usage_name(uint32_t usage)
{
    switch (HID_USAGE_PAGE(usage)) {
    case HID_PAGE_POWER_DEVICE:
        return lookup(power_device_usages, sizeof(power_device_usages) / sizeof(power_device_usages[0]),
                      HID_USAGE_ID(usage));
    case HID_PAGE_BATTERY_SYSTEM:
        return lookup(battery_system_usages, sizeof(battery_system_usages) / sizeof(battery_system_usages[0]),
                      HID_USAGE_ID(usage));
    default:
        return NULL;
    }
}

void hid_usage_format(uint32_t usage, char *buf, size_t buf_len)
{
    const char *name = hid_usage_name(usage);
    if (name) {
        snprintf(buf, buf_len, "%s", name);
    } else {
        snprintf(buf, buf_len, "%04X:%04X", HID_USAGE_PAGE(usage), HID_USAGE_ID(usage));
    }
}
