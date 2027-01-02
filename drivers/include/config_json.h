// json_data.h
#pragma once

#include <string_view>

// Two-step stringification macros
#define STRINGIFY_IMPL(x) #x
#define STRINGIFY(x) STRINGIFY_IMPL(x)

// Using R"json( ... )json" avoids conflicts if your JSON contains )"

// To be aligned with definition of deviceDatas.h
// Domestic hot water DHW
inline constexpr std::string_view JSON_DEVICE_CONFIG = R"json(
{
  "device": {
    "identifiers": ["heat_pump_01"],
    "name": "ESP Heat Pump",
    "manufacturer": "Akira Corp.",
    "model": "mqttHeatPump"
  },
  "origin": {
    "name": "PAC_MQTT_Bridge",
    "sw_version": "1.0"
  },
  "availability": [
    {
      "topic": ")json" CONFIG_TOPIC_BASE R"json(status/online",
      "payload_available": "online",
      "payload_not_available": "offline"
    }
  ],
  "components": {
    "heating": {
      "platform": "climate",
      "name": "Heat Pump Thermostat",
      "unique_id": "heat_pump_01_climate",
      "precision": 0.1,
      "temp_step": 0.5,
      "min_temp": 5,
      "max_temp": 35,
      "temperature_unit": "C",
      "current_temperature_topic": ")json" CONFIG_TOPIC_BASE R"json(room/temperature",
      "temperature_state_topic": ")json" CONFIG_TOPIC_BASE R"json(setpoint/state",
      "temperature_command_topic": ")json" CONFIG_TOPIC_BASE R"json(setpoint/set",
      "mode_state_topic": ")json" CONFIG_TOPIC_BASE R"json(mode/state",
      "mode_command_topic": ")json" CONFIG_TOPIC_BASE R"json(mode/set",
      "modes": ["off", "heat"]
    },
    "water_pressure": {
      "platform": "sensor",
      "name": "Water Pressure",
      "unique_id": "heat_pump_01_pressure",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(pressure/state",
      "device_class": "pressure",
      "unit_of_measurement": "bar",
      "state_class": "measurement"
    },
    "leaving_water_temperature": {
      "platform": "sensor",
      "name": "Leaving Water Temperature",
      "unique_id": "heat_pump_01_leaving_temp",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(leavingwater/temperature",
      "device_class": "temperature",
      "unit_of_measurement": "°C",
      "state_class": "measurement"
    },
    "outdoor_temperature": {
      "platform": "sensor",
      "name": "Outdoor Temperature",
      "unique_id": "heat_pump_01_outdoor_temperature",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(outdoor/temperature",
      "device_class": "temperature",
      "unit_of_measurement": "°C",
      "state_class": "measurement"
    },
    "return_water_temperature": {
      "platform": "sensor",
      "name": "Return Water Temperature",
      "unique_id": "heat_pump_01_return_temp",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(returnwater/temperature",
      "device_class": "temperature",
      "unit_of_measurement": "°C",
      "state_class": "measurement"
    },
    "flow_rate": {
      "platform": "sensor",
      "name": "Flow rate",
      "unique_id": "heat_pump_01_flow_rate",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(flowrate/flow",
      "device_class": "volume_flow_rate",
      "unit_of_measurement": "L/min",
      "suggested_display_precision": 1,
      "state_class": "measurement"
    },
    "compressor": {
      "platform": "binary_sensor",
      "name": "Compressor",
      "unique_id": "heat_pump_01_compressor",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(compressor/state",
      "icon": "mdi:heat-pump-outline",
      "payload_on": "ON",
      "payload_off": "OFF",
      "device_class": "running"
    },
    "circulator": {
      "platform": "binary_sensor",
      "name": "Circulator",
      "unique_id": "heat_pump_01_circulator",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(circulator/state",
      "icon": "mdi:pump",
      "payload_on": "ON",
      "payload_off": "OFF",
      "device_class": "running"
    },
    "backup_heater_1": {
      "platform": "binary_sensor",
      "name": "Backup Heater 1",
      "unique_id": "heat_pump_01_backup_heater1",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(backup_heater1/state",
      "icon": "mdi:heating-coil",
      "payload_on": "ON",
      "payload_off": "OFF",
      "device_class": "running"
    },
    "backup_heater_2": {
      "platform": "binary_sensor",
      "name": "Backup Heater 2",
      "unique_id": "heat_pump_01_backup_heater2",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(backup_heater2/state",
      "icon": "mdi:heating-coil",
      "payload_on": "ON",
      "payload_off": "OFF",
      "device_class": "running"
    },
    "3_way_valve": {
      "platform": "sensor",
      "name": "3-Way Valve",
      "unique_id": "heat_pump_01_3way_valve",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(valve/state",
      "icon": "mdi:call-split",
      "device_class": "enum",
      "options": [
        "DHW",
        "HEAT"
      ]
    },
    "operation_mode": {
      "platform": "sensor",
      "name": "Operation mode",
      "unique_id": "heat_pump_01_operation_mode",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(operation/mode",
      "icon": "mdi:cog-sync",
      "device_class": "enum",
      "options": [
        "normal",
        "defrost",
        "oil_return"
      ]
    },
    "dhw": {
      "platform": "climate",
      "name": "Domestic Hot Water",
      "unique_id": "heat_pump_01_dhw",
      "precision": 0.1,
      "temp_step": 0.5,
      "min_temp": 5,
      "max_temp": 70,
      "temperature_unit": "C",
      "current_temperature_topic": ")json" CONFIG_TOPIC_BASE R"json(dhw_current/temperature",
      "temperature_state_topic": ")json" CONFIG_TOPIC_BASE R"json(dhw_setpoint/state",
      "temperature_command_topic": ")json" CONFIG_TOPIC_BASE R"json(dhw_setpoint/set",
      "json_attributes_topic": ")json" CONFIG_TOPIC_BASE R"json(dhw_setpoint/info",
      "mode_state_topic": ")json" CONFIG_TOPIC_BASE R"json(dhw_mode/state",
      "mode_command_topic": ")json" CONFIG_TOPIC_BASE R"json(dhw_mode/set",
      "modes": ["off", "heat"]
    },
    "dhw_setpoint": {
      "platform": "sensor",
      "name": "DHW Setpoint",
      "unique_id": "heat_pump_01_dhw_setpoint",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(dhw_setpoint/state",
      "device_class": "temperature",
      "unit_of_measurement": "°C",
      "state_class": "measurement",
      "suggested_display_precision": 1
    },
    "dhw_target": {
      "platform": "sensor",
      "name": "DHW Target",
      "unique_id": "heat_pump_01_dhw_target",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(dhw_target/state",
      "device_class": "temperature",
      "unit_of_measurement": "°C",
      "state_class": "measurement",
      "suggested_display_precision": 1
    },
    "upstair": {
      "platform": "climate",
      "name": "Underfloor heating upstair",
      "unique_id": "heat_pump_01_upstair",
      "precision": 0.1,
      "temp_step": 0.5,
      "min_temp": 5,
      "max_temp": 35,
      "temperature_unit": "C",
      "current_temperature_topic": ")json" CONFIG_TOPIC_BASE R"json(upstair/room/temperature",
      "temperature_state_topic": ")json" CONFIG_TOPIC_BASE R"json(upstair/setpoint/state",
      "temperature_command_topic": ")json" CONFIG_TOPIC_BASE R"json(upstair/setpoint/set",
      "preset_modes": ["automatic day/night", "day", "night", "off"],
      "preset_mode_state_topic": ")json" CONFIG_TOPIC_BASE R"json(upstair/mode/state",
      "preset_mode_command_topic": ")json" CONFIG_TOPIC_BASE R"json(upstair/mode/set",
      "modes": ["off", "heat"],
      "mode_state_topic": ")json" CONFIG_TOPIC_BASE R"json(upstair/mode/state",
      "mode_state_template": "{{ 'off' if value == 'off' else 'heat' }}",
      "mode_command_topic": ")json" CONFIG_TOPIC_BASE R"json(upstair/mode/set"
    },
    "Upstair_leaving_temperature": {
      "platform": "sensor",
      "name": "Upstair Leaving Water Temperature",
      "unique_id": "heat_pump_01_upstair_leaving_temp",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(upstair/leavingwater/temperature",
      "device_class": "temperature",
      "unit_of_measurement": "°C",
      "state_class": "measurement"
    },
    "Upstair_return_temperature": {
      "platform": "sensor",
      "name": "Upstair Return Water Temperature",
      "unique_id": "heat_pump_01_upstair_return_temp",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(upstair/returnwater/temperature",
      "device_class": "temperature",
      "unit_of_measurement": "°C",
      "state_class": "measurement"
    },
    "Upstair_outdoor_temperature": {
      "platform": "sensor",
      "name": "Upstair Outdoor Temperature",
      "unique_id": "heat_pump_01_upstair_outdoor_temp",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(upstair/outdoor/temperature",
      "device_class": "temperature",
      "unit_of_measurement": "°C",
      "state_class": "measurement"
    },
    "Upstair_source_temperature": {
      "platform": "sensor",
      "name": "Upstair Source Temperature",
      "unique_id": "heat_pump_01_upstair_source_temperature",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(upstair/source/temperature",
      "device_class": "temperature",
      "unit_of_measurement": "°C",
      "state_class": "measurement"
    },
    "upstair_flow_rate": {
      "platform": "sensor",
      "name": "Upstair Flow rate",
      "unique_id": "heat_pump_01_upstair_flow_rate",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(upstair/flowrate/flow",
      "device_class": "volume_flow_rate",
      "unit_of_measurement": "L/min",
      "suggested_display_precision": 1,
      "state_class": "measurement"
    },
    "ipv6": {
      "platform": "sensor",
      "name": "IPv6 Address",
      "unique_id": "heat_pump_01_ipv6",
      "state_topic": ")json" CONFIG_TOPIC_BASE R"json(status/ipv6",
      "entity_category": "diagnostic",
      "icon": "mdi:ip-network"
    }
  }
}
)json";

// Clean up helper macros
#undef STRINGIFY
#undef STRINGIFY_IMPL