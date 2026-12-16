#include "usb_hid_ups.h"

#include <cinttypes>
#include <cmath>
#include <cstdarg>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include "ups_hid_log.h"

// Logging hook for the C driver files (see ups_hid_log.h).
extern "C" void ups_hid_log(int level, const char *tag, int line, const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  esphome::esp_log_vprintf_(level, tag, line, fmt, args);
  va_end(args);
}

namespace esphome::usb_hid_ups {

static const char *const TAG = "usb_hid_ups";

void UsbHidUps::setup() {
  const ups_hid_config_t config = {
      .poll_interval_ms = this->poll_interval_ms_,
      .callback = &UsbHidUps::on_driver_event_,
      .callback_arg = this,
  };
  esp_err_t err = ups_hid_start(&config);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Failed to start USB host: %s", esp_err_to_name(err));
    this->mark_failed();
  }
}

// Runs in the driver's USB tasks: only set flags here.
void UsbHidUps::on_driver_event_(ups_hid_event_t event, void *arg) {
  auto *self = static_cast<UsbHidUps *>(arg);
  switch (event) {
    case UPS_HID_EVENT_CONNECTED:
      self->polled_ = false;
      self->new_device_ = true;
      break;
    case UPS_HID_EVENT_POLLED:
      self->polled_ = true;
      if (self->new_device_.exchange(false)) {
        self->dump_pending_ = true;
      }
      break;
    case UPS_HID_EVENT_INPUT_REPORT:
    case UPS_HID_EVENT_DISCONNECTED:
      break;
  }
  self->update_pending_ = true;
}

void UsbHidUps::loop() {
  if (!this->update_pending_.exchange(false)) {
    return;
  }
  ups_status_t st;
  ups_status_read(&st);
  // Dump once per boot: the driver reconnects after a USB port power cycle.
  if (this->dump_pending_.exchange(false) && this->dump_fields_ && !this->dumped_) {
    this->dumped_ = true;
    ups_hid_dump();
  }
  if (st.connected && (!st.status_valid || !this->polled_)) {
    return;  // attached, first poll still running: input reports alone are incomplete
  }

  // Hold back a disconnect for a grace period: the driver power-cycles the USB
  // port when the UPS stops answering, and the UPS is usually back within seconds.
  if (st.connected) {
    this->was_connected_ = true;
    this->disconnected_ms_ = 0;
    this->cancel_timeout("disconnect");
  } else if (this->was_connected_) {
    const uint32_t now = millis();
    if (this->disconnected_ms_ == 0) {
      this->disconnected_ms_ = now != 0 ? now : 1;
      ESP_LOGD(TAG, "UPS disconnected, waiting %" PRIu32 " ms before reporting it", DISCONNECT_GRACE_MS);
      this->set_timeout("disconnect", DISCONNECT_GRACE_MS, [this]() { this->update_pending_ = true; });
      return;
    }
    if (now - this->disconnected_ms_ < DISCONNECT_GRACE_MS) {
      return;
    }
  }
  this->publish_(st);
}

#ifdef USE_SENSOR
static void publish_float(sensor::Sensor *s, float value) {
  if (s == nullptr) {
    return;
  }
  const bool same = s->has_state() && ((std::isnan(s->state) && std::isnan(value)) || s->state == value);
  if (!same) {
    s->publish_state(value);
  }
}
#endif

#ifdef USE_BINARY_SENSOR
static void publish_bool(binary_sensor::BinarySensor *s, bool value) {
  if (s != nullptr && (!s->has_state() || s->state != value)) {
    s->publish_state(value);
  }
}
#endif

#ifdef USE_TEXT_SENSOR
static void publish_text(text_sensor::TextSensor *s, const std::string &value) {
  if (s != nullptr && (!s->has_state() || s->get_state() != value)) {
    s->publish_state(value);
  }
}
#endif

void UsbHidUps::publish_(const ups_status_t &st) {
#ifdef USE_BINARY_SENSOR
  publish_bool(this->connected_, st.connected);
  if (st.connected) {
    publish_bool(this->online_, st.online);
    publish_bool(this->on_battery_, st.on_battery);
    publish_bool(this->charging_, st.charging);
    publish_bool(this->discharging_, st.discharging);
    publish_bool(this->low_battery_, st.low_battery);
    publish_bool(this->replace_battery_, st.replace_battery);
    publish_bool(this->overload_, st.overload);
  }
#endif

#ifdef USE_SENSOR
  // Without a UPS every value becomes unknown (NaN).
  const float nan = NAN;
  publish_float(this->battery_charge_, st.connected ? st.battery_charge : nan);
  publish_float(this->battery_charge_low_, st.connected ? st.battery_charge_low : nan);
  publish_float(this->battery_runtime_, st.connected ? st.battery_runtime : nan);
  publish_float(this->battery_runtime_low_, st.connected ? st.battery_runtime_low : nan);
  publish_float(this->battery_voltage_, st.connected ? st.battery_voltage : nan);
  publish_float(this->battery_voltage_nominal_, st.connected ? st.battery_voltage_nominal : nan);
  publish_float(this->input_voltage_, st.connected ? st.input_voltage : nan);
  publish_float(this->input_voltage_nominal_, st.connected ? st.input_voltage_nominal : nan);
  publish_float(this->input_transfer_low_, st.connected ? st.input_transfer_low : nan);
  publish_float(this->input_transfer_high_, st.connected ? st.input_transfer_high : nan);
  publish_float(this->load_, st.connected ? st.load : nan);
  publish_float(this->realpower_nominal_, st.connected ? st.realpower_nominal : nan);
  publish_float(this->realpower_, st.connected ? st.realpower : nan);
  publish_float(this->apparent_power_, st.connected ? st.power : nan);
  publish_float(this->apparent_power_nominal_, st.connected ? st.power_nominal : nan);
#endif

  char flags[48];
  ups_status_format_flags(&st, flags, sizeof(flags));
  if (this->last_flags_ != flags) {
    this->last_flags_ = flags;
    ESP_LOGD(TAG, "Status %s, charge %.0f %%, runtime %.0f s, battery %.2f V, input %.1f V, load %.0f %% (%.0f W)",
             flags, st.battery_charge, st.battery_runtime, st.battery_voltage, st.input_voltage, st.load, st.realpower);
  }

#ifdef USE_TEXT_SENSOR
  publish_text(this->status_, flags);
  if (st.connected) {
    publish_text(this->manufacturer_, st.device.manufacturer);
    publish_text(this->model_, st.device.product);
    publish_text(this->serial_number_, st.device.serial);
    publish_text(this->ups_mfr_date_, st.ups_mfr_date);
    publish_text(this->battery_mfr_date_, st.battery_mfr_date);
  }
#endif
}

void UsbHidUps::dump_config() {
  ESP_LOGCONFIG(TAG,
                "USB HID UPS:\n"
                "  Poll interval: %" PRIu32 " ms\n"
                "  Dump fields on connect: %s",
                this->poll_interval_ms_, YESNO(this->dump_fields_));
  ups_hid_device_info_t info;
  if (ups_hid_get_device_info(&info)) {
    ESP_LOGCONFIG(TAG,
                  "  Device: %04X:%04X \"%s\" \"%s\"\n"
                  "  Serial: %s",
                  info.vid, info.pid, info.manufacturer, info.product, info.serial);
  } else {
    ESP_LOGCONFIG(TAG, "  Device: not connected");
  }
}

}  // namespace esphome::usb_hid_ups
