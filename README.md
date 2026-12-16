# ESP32-P4 APC UPS sensor

Home Assistant sensor for an APC Back-UPS, built on a Waveshare ESP32-P4-Nano. The UPS connects to the board's USB 2.0 OTG high-speed port, and the ESP32-P4 acts as USB host. The firmware speaks the USB HID Power Device class, so other HID UPS brands should work as well. The board reports to Home Assistant over Ethernet through the ESPHome native API.

Tested with an APC Back-UPS BX500MI (USB ID `051D:0002`, low speed).

## Hardware

| Part | Detail |
|---|---|
| Board | Waveshare ESP32-P4-Nano (chip revision v3.2, 16 MB flash, 32 MB PSRAM, IP101 Ethernet) |
| Console / flashing | USB-C port via CH343 USB-UART bridge, 115200 baud |
| UPS | USB HS OTG port of the board, no hub in between |
| Network | Ethernet (RJ45) |

## Home Assistant firmware (ESPHome)

The ESPHome configuration lives in `esphome/apc-ups.yaml`. It loads the external component `usb_hid_ups` from this repository on GitHub and needs ESPHome 2026.11 or newer; older releases lack support for ESP32-P4 revision v3.

**ESPHome Device Builder add-on** Create a new device, open the YAML editor and paste `esphome/apc-ups.yaml`. Add an API key to the add-on's secrets:

```yaml
apc_ups_api_key: "<32-byte base64 key>"
```

Generate the key with `python3 -c "import base64,os;print(base64.b64encode(os.urandom(32)).decode())"`. Flash the first build over USB; later updates go over the network. Home Assistant then discovers the device as `apc-ups` and asks for the same key.

**Local build** For development against the working copy, override the component source:

```sh
python3.13 -m venv .venv && .venv/bin/pip install "esphome==2026.11.3"
cd esphome
cp secrets.example.yaml secrets.yaml      # then set the API key
../.venv/bin/esphome -s component_source ../components run apc-ups.yaml
```

### Entities

| Type | Key | Meaning |
|---|---|---|
| sensor | `battery_charge` | Battery charge in % |
| sensor | `battery_runtime` | Estimated runtime in s |
| sensor | `battery_voltage` | Battery voltage in V |
| sensor | `input_voltage` | Mains voltage in V (0 V on battery) |
| sensor | `load` | Load in %; the BX500MI only measures it on battery |
| sensor | `realpower` | Active power in W: reported by the UPS, otherwise load × `realpower_nominal`. The BX500MI reports 0 W on mains because it only measures the load on battery |
| sensor | `apparent_power`, `apparent_power_nominal` | Apparent power in VA, for UPS models that report a VA rating (the BX500MI does not) |
| sensor | `battery_charge_low`, `battery_runtime_low` | Thresholds at which the UPS signals low battery |
| sensor | `battery_voltage_nominal`, `input_voltage_nominal`, `input_transfer_low`, `input_transfer_high`, `realpower_nominal` | Rated values (diagnostic) |
| binary_sensor | `online` | Mains power present |
| binary_sensor | `on_battery`, `charging`, `discharging` | Power and battery state |
| binary_sensor | `low_battery`, `replace_battery`, `overload` | Alarms |
| binary_sensor | `connected` | UPS attached to the USB port |
| text_sensor | `status` | NUT style status, e.g. `OL CHRG`, `OB DISCHRG LB` |
| text_sensor | `manufacturer`, `model`, `serial_number`, `ups_mfr_date`, `battery_mfr_date` | Device information (diagnostic) |

Every key is optional. `usb_hid_ups:` accepts `poll_interval` (default `10s`) and `dump_fields` (default `true`: log all report fields once after the UPS connects).

The component installs the ESP-IDF USB host stack itself. Do not combine it with ESPHome's `usb_host:` component.

## Standalone debug firmware (PlatformIO)

`src/main.c` is a minimal firmware without network that prints the UPS status on the serial console. It uses the same driver files and helps with debugging a new UPS model.

The project uses the [pioarduino](https://github.com/pioarduino/platform-espressif32) platform (release 55.03.313, ESP-IDF 5.5.6), because the official PlatformIO platform does not support the ESP32-P4. This platform release requires PlatformIO Core 6.2.0 or newer.

```sh
pio run -t upload && pio device monitor
```

## Source layout

| File | Purpose |
|---|---|
| `components/usb_hid_ups/ups_hid.c` | USB host client: enumeration, report descriptor, feature report polling, interrupt IN |
| `components/usb_hid_ups/hid_parser.c` | HID report descriptor parser and value conversion to SI units |
| `components/usb_hid_ups/hid_usage_names.c` | Names for the Power Device (0x84) and Battery System (0x85) usage pages |
| `components/usb_hid_ups/ups_status.c` | Maps usage paths to NUT variables and status flags |
| `components/usb_hid_ups/usb_hid_ups.cpp`, `*.py` | ESPHome component and entity schemas |
| `components/usb_hid_ups/CMakeLists.txt` | ESP-IDF component for the PlatformIO build |
| `esphome/apc-ups.yaml` | ESPHome device configuration |
| `src/main.c` | Standalone debug firmware |

## APC specifics

**Units** HID units are cgs based, so a Volt carries a factor of 10^7. The BX500MI declares input voltage with exponent 7 (raw 230 = 230 V) and battery voltage with exponent 5 (raw 1360 = 13.60 V). `hid_field_to_physical()` applies the cgs-to-SI conversion.

**Input reports** The UPS repeats its input reports every ~24 ms and ignores `SET_IDLE`; the request never completes and blocks all later control transfers. Some input reports are truncated (`16 64`) or carry another report's payload (`14 0d 00`), and the Charging bit toggles after every poll. The firmware therefore takes all values from feature reports, polled every 10 s. An input report that contradicts a polled power or alarm bit triggers an immediate poll. In a test with the mains plug pulled, the status changed to `OB DISCHRG` within one second and back to `OL CHRG` within one second after reconnecting.

**Transitions** On mains loss the UPS reports `OB CHRG` for about one second before `OB DISCHRG`; on return it reports `OL DISCHRG` before `OL CHRG`.

**Dates** `Battery.ManufacturerDate` reads 2001-01-01 until someone sets the battery date. `UPS.ManufacturerDate` holds the actual production date of the UPS.

**Recovery** Several times an hour the UPS stops answering a `GET_REPORT`, and the request never completes. The ESP-IDF USB host library cannot time out or cancel a control transfer, so after two failed polls the driver switches the USB port off and on again. The UPS gets a bus reset and enumerates afresh; in a test it answered again after about one second. The ESPHome component holds back a disconnect for 30 s, so Home Assistant sees no gap. If the UPS does not come back within 60 s, the firmware restarts.

## License

MIT, see `LICENSE`.
