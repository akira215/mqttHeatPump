/*
  p1p2protovol
  Repository: https://github.com/akira215/esp-ash-components
  License: GNU GENERAL PUBLIC LICENSE Version 3, 29 June 2007
  Author: Akira Shimahara

  This file gather the definition of the p1p2 protocol for Daikin heat pump
*/


#pragma once

#include <stdint.h>
#include <vector>

// =============================================================================
// P1P2 Protocol Constants
// =============================================================================
// Header is Direction | Address | Packet Type
namespace P1P2
{
  constexpr size_t HEADER_SIZE = 3;
}
// Packet direction (first byte)
namespace Direction
{
  constexpr uint8_t REQUEST = 0x00;
  constexpr uint8_t RESPONSE = 0x40;
  constexpr uint8_t INIT = 0x80;
}

// Device addresses (second byte)
namespace Address
{
  constexpr uint8_t UNKNOWN        = 0x00;  // no address yet: `_address` value until the 0xFF check completes
                                            // (same value as MAIN_CONTROLLER, but a different meaning)
  constexpr uint8_t MAIN_CONTROLLER = 0x00; // master (heat pump): the only address we decode from (40 00 xx)
  constexpr uint8_t DEVICE_ADDRESS = 0xFF;  // OUR address: the auxiliary controller is emulated on the broadcast
                                            // (master polls 00 FF 3x, we answer 40 FF 3x once no `40 FF 30` is seen)
}

// Auxiliary (external) controller role - the one we emulate on the broadcast address
namespace AuxController
{
  constexpr uint8_t IDENTITY = 0x02; // byte 1 of the `40 FF 30` answer (F0 = 0x00, F1 = 0x01)
}

// Packet types (third byte)
namespace PacketType
{
  constexpr uint8_t OPERATING_STATUS = 0x10;
  constexpr uint8_t TEMPERATURES = 0x11;
  constexpr uint8_t TIME_AND_STATUS = 0x12;
  constexpr uint8_t SOFT_TARGET_FLOW = 0x13;
  constexpr uint8_t POLL_AUX = 0x30;
  constexpr uint8_t UNKNOWN_32 = 0x32;
  constexpr uint8_t OUTDOOR_UNIT_NAME = 0x35;
  constexpr uint8_t INDOOR_UNIT_NAME = 0x36;
  constexpr uint8_t OPERATION_CONTROL = 0x38;
  constexpr uint8_t COUNTER_ALARM = 0x39;
  constexpr uint8_t UNKNOWN_3A = 0x3A;
  constexpr uint8_t AUX_CONTROLLER_ID_DATE_TIME = 0x31; // aux controller identity + the master's date/time (echoed)
  constexpr uint8_t UNKNOWN_3B = 0x3B;
  constexpr uint8_t UNKNOWN_3C = 0x3C;
  constexpr uint8_t UNKNOWN_3E = 0x3E;
  constexpr uint8_t AUX_LAST = 0x3F; // last auxiliary controller packet type
}

// =============================================================================
// Packet Structures
// =============================================================================

struct ActuatorsStatus {
    uint8_t compressor: 1; // Bit 0 (on/off) (LSB)
    uint8_t backup1   : 1; // Bit 1 (on/off)
    uint8_t unknown1  : 1; // Bit 2 
    uint8_t circulator: 1; // Bit 3 (on/off)
    uint8_t unknown2  : 1; // Bit 4 (on/off)
    uint8_t backup2   : 1; // Bit 5 (on/off) 
    uint8_t unknown3  : 2; // Bits 6-7 (on/off) (MSB)
};

// Packet Type 0x10 - Operation Control (Request payload offsets)
namespace OperatingPacket
{
    constexpr size_t CONTROL_MODE             = 0 + P1P2::HEADER_SIZE;
    constexpr size_t DHW_POWER_STATUS         = 3 + P1P2::HEADER_SIZE;
    constexpr size_t ZONES_STATUS             = 2 + P1P2::HEADER_SIZE;
    constexpr size_t DHW_SETPOINT_TEMPERATURE = 4 + P1P2::HEADER_SIZE; // abs 7-8: USER DHW setpoint (integer + tenths, 37 00 = 55.0)
    constexpr size_t SETPOINT_TEMPERATURE     = 8 + P1P2::HEADER_SIZE;
    constexpr size_t ERROR_CODE               = 12 + P1P2::HEADER_SIZE; // 3 bytes
    constexpr size_t DEFROST_OP               = 10 + P1P2::HEADER_SIZE; 
    constexpr size_t ACTUATORS                = 18 + P1P2::HEADER_SIZE; 
    constexpr size_t DHW_MODE                 = 19 + P1P2::HEADER_SIZE;
}

// Packet Type 0x11 - Temperature readings
// first data bytes is 3 as header is | direction | address | packet type |
// Response (direction=0x40): Actual room temperature is 15-16
// Request (direction=0x00): Actual room temperature is 3-4
namespace TemperaturePacket
{
    constexpr size_t LWT_TEMP_OFFSET      = 0 + P1P2::HEADER_SIZE;
    constexpr size_t DWT_TEMP_OFFSET      = 2 + P1P2::HEADER_SIZE;
    constexpr size_t OUTDOOR_TEMP_OFFSET  = 4 + P1P2::HEADER_SIZE;
    constexpr size_t RWT_TEMP_OFFSET      = 6 + P1P2::HEADER_SIZE;
    constexpr size_t ROOM_TEMP_OFFSET     = 12 + P1P2::HEADER_SIZE;
}

namespace TimeAndStatusPacket
{
    constexpr size_t VALVE_3_WAY     = 9 + P1P2::HEADER_SIZE;
}

// Packet Type 0x31 - auxiliary controller channel: identity + the master's date/time,
// echoed back identically by the real controllers (F0 / F1). `00 Fx 31` request and
// `40 Fx 31` answer, payload 6..11 = one byte per field, plain binary, year = 2000 + byte.
namespace DateTimePacket
{
    constexpr size_t YEAR   = 6  + P1P2::HEADER_SIZE; // abs 9  : 20YY (0x1A = 2026)
    constexpr size_t MONTH  = 7  + P1P2::HEADER_SIZE; // abs 10
    constexpr size_t DAY    = 8  + P1P2::HEADER_SIZE; // abs 11
    constexpr size_t HOUR   = 9  + P1P2::HEADER_SIZE; // abs 12
    constexpr size_t MINUTE = 10 + P1P2::HEADER_SIZE; // abs 13
    constexpr size_t SECOND = 11 + P1P2::HEADER_SIZE; // abs 14

    /// @brief The 6 date/time bytes unpacked (as sent by the master, local time)
    struct Clock
    {
        uint16_t year   = 0; // full year, e.g. 2027
        uint8_t  month  = 0; // 1..12
        uint8_t  day    = 0; // 1..31
        uint8_t  hour   = 0; // 0..23
        uint8_t  minute = 0; // 0..59
        uint8_t  second = 0; // 0..59
    };
}

// Packet Type 0x13 - Soft version DHW target and flowrate readings
namespace SoftTargetFlowPacket
{
    constexpr size_t DHW_SETPOINT           = 0 + P1P2::HEADER_SIZE; // abs 3-4: DHW target currently applied by the pump
                                                                     // (integer + tenths), 37 00 = 55.0
    constexpr size_t WATER_PRESSURE_OFFSET  = 6 + P1P2::HEADER_SIZE;
    constexpr size_t FLOWRATE_OFFSET        = 8 + P1P2::HEADER_SIZE;
}

// Write parameters an auxiliary controller pushes to the master: parameter ids
// (u16 little-endian) of the `0x36` (values) and `0x35` (ON/OFF switches) answers,
// same ids and order as the real controllers F0 / F1 use.
namespace WriteParam
{
    // `0x36` - parameter push: `[param u16 LE][value u16 LE]`, value in 0.1 degC
    constexpr uint16_t SETPOINT        = 0x0000; // heating (room) setpoint, as F0 writes it
    // `0x35` - ON/OFF switches: 3-byte entries `[param u16 LE][value u8]` (1 = on, 0 = off)
    constexpr uint16_t HEATING_MODE_A  = 0x0031; // heating switch pair, written in this order by F0
    constexpr uint16_t HEATING_MODE_B  = 0x002F;
    constexpr uint16_t DHW_MODE        = 0x0040; // DHW (ECS) switch
}


// =============================================================================
// Helper Functions
// =============================================================================

inline float fixedPointToFloat(const std::vector<uint8_t>& buffer, size_t offset) {
  return static_cast<float>(buffer[offset]) + (static_cast<float>(buffer[offset + 1]) / 256.0f);
}

inline float integerDecToFloat(const std::vector<uint8_t>& buffer, size_t offset) {
  return static_cast<float>(buffer[offset]) + (static_cast<float>(buffer[offset + 1]) / 10.0f);
}

inline uint8_t byteFromPosition(const std::vector<uint8_t>& buffer, size_t offset) {
  // offset should be in the buffer size, no test to speed up
  return static_cast<int>(buffer[offset]);
}

inline bool getBit(uint8_t byte, uint8_t bitPos) {
    // Bit position must be between 0 and 7.")
    return (byte >> bitPos) & 1U;
}

inline uint16_t uint16FromPosition(const std::vector<uint8_t>& buffer, size_t pos) {
    if ((buffer[pos] == 0xFF)&&(buffer[pos+1] == 0xFE)) // marks for invalid data ?
        return 0;
    return (static_cast<uint16_t>(buffer[pos]) << 8) |
            static_cast<uint16_t>(buffer[pos + 1]);
}