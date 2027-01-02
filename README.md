# mqttHeatPump

This device allow to interface Daikin Heat pump + ASCII modbus hydraulic mixing module for second heat area to mqtt, using OpenThread network

## Functions

 * Connection to MQTT broker using OpenThread Network
 * Connection to Daikin Heat Pumpusing Homebus protocol
 * Connection to Hydraulic Mixing Module using ASCII modbus
 * OTA software update
 * Send configuration message to Home Assistant  

## Build Instructions

The embedded software required `esp-ash-components`:

```
git submodule add https://github.com/akira215/esp-ash-components.git components
```

Create a partition.csv for zigbee and configure menuconfig with custom partition table (shall be done by default)

## Configuration

Provide a `sdkconfig.secret` files for your Mqtt credentials and thread active tvl dataset:

```
CONFIG_MQTT_BROKER_URL="mqtt://[fde4:......]"

CONFIG_MQTT_USERNAME="user-mqtt"
CONFIG_MQTT_PASSWORD="mqttpassword"

# OpenThread
CONFIG_TARGET_THREAD_TLV="0e080000......."
```

Configuration is available in `menuconfig` in the `Project setting` section:

In `sdkconfig.default`, change the dns server with correct gatewayh

```
CONFIG_OPENTHREAD_DNS_SERVER_ADDR="192.168.50.1"
```

`CONFIG_TIMEZONE` should be correctly set `CET-1CEST,M3.5.0,M10.5.0/3` for Paris.
There is no NTP: the device clock is synchronized on the Daikin heat pump clock, so the
timezone is what converts it (local time) to/from UTC.



## MQTT message
```json
{
  "device": {
    "identifiers": ["pac_principale_01"],
    "name": "Pompe à Chaleur",
    "manufacturer": "DIY",
    "model": "Controller PAC"
  },
  "origin": {
    "name": "PAC_MQTT_Bridge",
    "sw_version": "1.0"
  },
  "components": {
    "thermostat": {
      "platform": "climate",
      "name": "Thermostat",
      "unique_id": "pac_01_climate",
      "current_temperature_topic": "pac/ambiance/temperature",
      "temperature_state_topic": "pac/consigne/etat",
      "temperature_command_topic": "pac/consigne/set",
      "mode_state_topic": "pac/mode/etat",
      "mode_command_topic": "pac/mode/set",
      "modes": ["off", "heat"],
      "min_temp": 15,
      "max_temp": 26,
      "temp_step": 0.5,
      "temperature_unit": "C"
    },
    "alimentation": {
      "platform": "switch",
      "name": "Marche / Arrêt",
      "unique_id": "pac_01_switch",
      "state_topic": "pac/power/etat",
      "command_topic": "pac/power/set",
      "payload_on": "ON",
      "payload_off": "OFF",
      "icon": "mdi:heat-pump"
    },
    "pression_eau": {
      "platform": "sensor",
      "name": "Pression d'eau",
      "unique_id": "pac_01_pression",
      "state_topic": "pac/pression/etat",
      "device_class": "pressure",
      "unit_of_measurement": "bar",
      "state_class": "measurement"
    },
    "temp_depart": {
      "platform": "sensor",
      "name": "Température départ d'eau",
      "unique_id": "pac_01_temp_depart",
      "state_topic": "pac/eau/depart/temperature",
      "device_class": "temperature",
      "unit_of_measurement": "°C",
      "state_class": "measurement"
    },
    "temp_exterieure": {
      "platform": "sensor",
      "name": "Température extérieure",
      "unique_id": "pac_01_temp_ext",
      "state_topic": "pac/exterieur/temperature",
      "device_class": "temperature",
      "unit_of_measurement": "°C",
      "state_class": "measurement"
    }
  }
}
```


| Entité | Rôle | Topic MQTT | Valeurs attendues |
| :--- | :--- | :--- | :--- |
| **Thermostat** | Envoi temp. ambiante | `pac/ambiance/temperature` | Ex. `20.5` |
| **Thermostat** | Envoi consigne actuelle | `pac/consigne/etat` | Ex. `21.0` |
| **Thermostat** | Réception nouvelle consigne | `pac/consigne/set` | Ex. `21.5` *(envoyé par HA)* |
| **Thermostat** | Envoi du mode | `pac/mode/etat` | `off` ou `heat` |
| **Thermostat** | Réception du mode | `pac/mode/set` | `off` ou `heat` *(envoyé par HA)* |
| **Switch** | Envoi état On/Off | `pac/power/etat` | `ON` ou `OFF` |
| **Switch** | Réception commande On/Off | `pac/power/set` | `ON` ou `OFF` *(envoyé par HA)* |
| **Capteur** | Envoi pression d'eau | `pac/pression/etat` | Ex. `1.5` |
| **Capteur** | Envoi temp. départ d'eau | `pac/eau/depart/temperature` | Ex. `38.2` |
| **Capteur** | Envoi temp. extérieure | `pac/exterieur/temperature` | Ex. `4.5` |

## Status

ON going works



## Credits

 * [Daikin ESP32 WiFi controller by Greg Davill](https://gregdavill.com/posts/daikin-esp-001/)
 * [Control your heat pump from Home Assistant with P1P2MQTT](https://github.com/Arnold-n/P1P2MQTT)

## Flashing troubleshooting (backup procedure)

Normally a plain `idf.py -p <COM> flash` works: the zHeat board has no USB-UART bridge,
the USB socket goes straight to the ESP32-C6 native **USB-Serial/JTAG**, which is also the
console (the only COM port of the board, VID:PID `303A:1001`).

**Before anything else**: close every serial monitor (VS Code `idf.py monitor`,
`idf_monitor.py`, `esp_idf_monitor`, PuTTY, ...). A COM port can be opened by one program
only - a monitor left open makes esptool hang at `Connecting.............`.

If esptool still cannot connect, e.g.

```
Serial port COM16:
Connecting.............
ERROR: Failed to connect to ESP32-C6: Serial data stream stopped: Possible serial noise or corruption
```

it means the chip is still running the application (the port stays open and esptool reads
the firmware logs) and never entered download mode - the application owns the
USB-Serial/JTAG, so its DTR/RTS reset sequence is ignored (`--before default-reset` and
`--before usb-reset` both fail the same way). The board has **no RESET button** either.

**Force the ROM download mode by hand** (backup procedure):

1. **Unplug the USB cable**.
2. Press and hold the **S1** push button (the only button of the board, on GPIO9 = the boot
   strapping pin).
3. **Plug the USB cable back in** while still holding S1.
4. Keep holding ~1 s after power up, then **release S1**.
5. The chip is now in download mode on the same USB-Serial/JTAG - the COM number may
   change (Windows re-enumerates it), check `[System.IO.Ports.SerialPort]::GetPortNames()`.
6. Flash again: `idf.py -p <COM> flash` (then `idf.py -p <COM> monitor`).

Note: holding S1 at power up *is* "joint download boot" (GPIO8 = 1 via its pull-up,
GPIO9 = 0) - the firmware does not start, there are no logs and no MQTT until the next
power cycle with S1 released. If the board stays silent after a power cut, check that the
enclosure is not pressing the button.