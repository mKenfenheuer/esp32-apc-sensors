#pragma once

#include <atomic>
#include <string>

#include "esphome/core/component.h"
#include "esphome/core/defines.h"

#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif

#include "ups_hid.h"
#include "ups_status.h"

namespace esphome::usb_hid_ups {

/// Reads a USB HID Power Device (e.g. APC Back-UPS) on the ESP32-P4 USB OTG port.
/// The C driver in ups_hid.c runs its own FreeRTOS tasks; this component only
/// publishes its values from the main loop.
class UsbHidUps : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_poll_interval(uint32_t ms) { this->poll_interval_ms_ = ms; }
  void set_dump_fields(bool dump) { this->dump_fields_ = dump; }

#ifdef USE_SENSOR
  void set_battery_charge_sensor(sensor::Sensor *s) { this->battery_charge_ = s; }
  void set_battery_charge_low_sensor(sensor::Sensor *s) { this->battery_charge_low_ = s; }
  void set_battery_runtime_sensor(sensor::Sensor *s) { this->battery_runtime_ = s; }
  void set_battery_runtime_low_sensor(sensor::Sensor *s) { this->battery_runtime_low_ = s; }
  void set_battery_voltage_sensor(sensor::Sensor *s) { this->battery_voltage_ = s; }
  void set_battery_voltage_nominal_sensor(sensor::Sensor *s) { this->battery_voltage_nominal_ = s; }
  void set_input_voltage_sensor(sensor::Sensor *s) { this->input_voltage_ = s; }
  void set_input_voltage_nominal_sensor(sensor::Sensor *s) { this->input_voltage_nominal_ = s; }
  void set_input_transfer_low_sensor(sensor::Sensor *s) { this->input_transfer_low_ = s; }
  void set_input_transfer_high_sensor(sensor::Sensor *s) { this->input_transfer_high_ = s; }
  void set_load_sensor(sensor::Sensor *s) { this->load_ = s; }
  void set_realpower_nominal_sensor(sensor::Sensor *s) { this->realpower_nominal_ = s; }
  void set_realpower_sensor(sensor::Sensor *s) { this->realpower_ = s; }
  void set_apparent_power_sensor(sensor::Sensor *s) { this->apparent_power_ = s; }
  void set_apparent_power_nominal_sensor(sensor::Sensor *s) { this->apparent_power_nominal_ = s; }
#endif
#ifdef USE_BINARY_SENSOR
  void set_connected_binary_sensor(binary_sensor::BinarySensor *s) { this->connected_ = s; }
  void set_online_binary_sensor(binary_sensor::BinarySensor *s) { this->online_ = s; }
  void set_on_battery_binary_sensor(binary_sensor::BinarySensor *s) { this->on_battery_ = s; }
  void set_charging_binary_sensor(binary_sensor::BinarySensor *s) { this->charging_ = s; }
  void set_discharging_binary_sensor(binary_sensor::BinarySensor *s) { this->discharging_ = s; }
  void set_low_battery_binary_sensor(binary_sensor::BinarySensor *s) { this->low_battery_ = s; }
  void set_replace_battery_binary_sensor(binary_sensor::BinarySensor *s) { this->replace_battery_ = s; }
  void set_overload_binary_sensor(binary_sensor::BinarySensor *s) { this->overload_ = s; }
#endif
#ifdef USE_TEXT_SENSOR
  void set_status_text_sensor(text_sensor::TextSensor *s) { this->status_ = s; }
  void set_manufacturer_text_sensor(text_sensor::TextSensor *s) { this->manufacturer_ = s; }
  void set_model_text_sensor(text_sensor::TextSensor *s) { this->model_ = s; }
  void set_serial_number_text_sensor(text_sensor::TextSensor *s) { this->serial_number_ = s; }
  void set_ups_mfr_date_text_sensor(text_sensor::TextSensor *s) { this->ups_mfr_date_ = s; }
  void set_battery_mfr_date_text_sensor(text_sensor::TextSensor *s) { this->battery_mfr_date_ = s; }
#endif

 protected:
  static void on_driver_event_(ups_hid_event_t event, void *arg);
  void publish_(const ups_status_t &st);

  uint32_t poll_interval_ms_{10000};
  bool dump_fields_{true};
  std::atomic<bool> update_pending_{true};
  std::atomic<bool> dump_pending_{false};
  std::atomic<bool> new_device_{false};
  std::atomic<bool> polled_{false};  // a full feature poll finished since the last connect
  std::string last_flags_;
  bool dumped_{false};
  bool was_connected_{false};
  uint32_t disconnected_ms_{0};  // millis() when the UPS went away, 0 while connected

  static constexpr uint32_t DISCONNECT_GRACE_MS = 30000;

#ifdef USE_SENSOR
  sensor::Sensor *battery_charge_{nullptr};
  sensor::Sensor *battery_charge_low_{nullptr};
  sensor::Sensor *battery_runtime_{nullptr};
  sensor::Sensor *battery_runtime_low_{nullptr};
  sensor::Sensor *battery_voltage_{nullptr};
  sensor::Sensor *battery_voltage_nominal_{nullptr};
  sensor::Sensor *input_voltage_{nullptr};
  sensor::Sensor *input_voltage_nominal_{nullptr};
  sensor::Sensor *input_transfer_low_{nullptr};
  sensor::Sensor *input_transfer_high_{nullptr};
  sensor::Sensor *load_{nullptr};
  sensor::Sensor *realpower_nominal_{nullptr};
  sensor::Sensor *realpower_{nullptr};
  sensor::Sensor *apparent_power_{nullptr};
  sensor::Sensor *apparent_power_nominal_{nullptr};
#endif
#ifdef USE_BINARY_SENSOR
  binary_sensor::BinarySensor *connected_{nullptr};
  binary_sensor::BinarySensor *online_{nullptr};
  binary_sensor::BinarySensor *on_battery_{nullptr};
  binary_sensor::BinarySensor *charging_{nullptr};
  binary_sensor::BinarySensor *discharging_{nullptr};
  binary_sensor::BinarySensor *low_battery_{nullptr};
  binary_sensor::BinarySensor *replace_battery_{nullptr};
  binary_sensor::BinarySensor *overload_{nullptr};
#endif
#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *status_{nullptr};
  text_sensor::TextSensor *manufacturer_{nullptr};
  text_sensor::TextSensor *model_{nullptr};
  text_sensor::TextSensor *serial_number_{nullptr};
  text_sensor::TextSensor *ups_mfr_date_{nullptr};
  text_sensor::TextSensor *battery_mfr_date_{nullptr};
#endif
};

}  // namespace esphome::usb_hid_ups
