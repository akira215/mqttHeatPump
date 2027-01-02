/*
  ahd20protovol
  Repository: https://github.com/akira215/esp-ash-components
  License: GNU GENERAL PUBLIC LICENSE Version 3, 29 June 2007
  Author: Akira Shimahara

  This file gather the definition of the AHD20 protocol, a weather compensated controller for temperature
  regulation

  Bus / protocol reference (reverse engineering notes, always kept up to date):
  doc/ahd20Protocol.md

*/


#pragma once

#include <vector>
#include <stdint.h>
#include <stddef.h>

// =============================================================================
// AHD20 Protocol Constants
// =============================================================================
// Frame: ':' + ASCII hex bytes + LRC + CR LF
namespace ModbusASCII
{
  constexpr uint8_t START_BYTE = 0x3A;
  constexpr uint8_t STOP_BYTE1 = 0x0A;
  constexpr uint8_t STOP_BYTE2 = 0x0D;
}
// Function code (second byte)
namespace ModbusFunction
{
  constexpr uint8_t READ  = 0x03;
  constexpr uint8_t WRITE = 0x10;
}

// Device addresses (second byte)
namespace ModbusAddress
{
  constexpr uint8_t SLAVE       = 0x03;  // RCD20 room unit - the only device that answers
  // Addresses the AHD20 polls regularly and that never answer (doc section 7)
  constexpr uint8_t CANDIDATE_A = 0x0A;  // pointer query, median period ~62 s
  constexpr uint8_t CANDIDATE_B = 0x14;  // pointer query, median period ~32 s
  constexpr uint8_t CANDIDATE_C = 0x80;  // read 3 regs @0x1000 (other layout), ~30 s
}

// Register addresses (16 bit, big endian on the wire)
namespace ModbusRegister
{
  constexpr uint16_t POINTER        = 0x0001;  // 3 regs: [next func][next addr][next count]
  constexpr uint16_t POINTER_COUNT  = 0x0003;
  constexpr uint16_t SETTINGS       = 0x00A0;  // usual read: 2 regs (0x00A0 + Tr at 0x00A1)
  constexpr uint16_t SETTINGS_COUNT = 0x0014;  // the 20-register settings block
  constexpr uint16_t DISPLAY        = 0x00C8;  // 30 registers written by the master
  constexpr uint16_t DISPLAY_COUNT  = 0x001E;
  constexpr uint16_t DISPLAY_SLOT_SELECTOR = 0x00DC;  // [flags][slot] inside the display block
}

// Offsets inside the 30-register display block (index = register - ModbusRegister::DISPLAY)
// Meaning and certainty of every register: doc/ahd20Protocol.md section 6
namespace DisplayBlock
{
  constexpr size_t SIZE      = ModbusRegister::DISPLAY_COUNT;
  constexpr size_t CLOCK     = 0x00CA - ModbusRegister::DISPLAY; // (weekday<<13)|(hour<<8)|minute
  constexpr size_t DAY       = 0x00CB - ModbusRegister::DISPLAY; // requested DAY temperature, 0.01 degC
  constexpr size_t NIGHT     = 0x00CD - ModbusRegister::DISPLAY; // requested NIGHT temperature
  constexpr size_t MODE      = 0x00CF - ModbusRegister::DISPLAY; // [mode u8][00]
  constexpr size_t ECO_TEMP  = 0x00D3 - ModbusRegister::DISPLAY; // ECO requested temperature
  constexpr size_t SLOT_SEL  = ModbusRegister::DISPLAY_SLOT_SELECTOR - ModbusRegister::DISPLAY; // [flags][slot]
  constexpr size_t MEASURED  = 0x00DD - ModbusRegister::DISPLAY; // s16, 0.01 degC
  constexpr size_t REQUESTED = 0x00DE - ModbusRegister::DISPLAY; // s16, 0.01 degC
  constexpr size_t FLAGS     = 0x00DF - ModbusRegister::DISPLAY; // bit 3 PARTY, bit 5 ECO

  // Temperature sentinel: -5000 = -50.00 degC = "sensor not connected" (0xEC78)
  constexpr int16_t NOT_CONNECTED = -5000;

  // Operating mode = high byte of the MODE register
  constexpr uint8_t MODE_SCHEDULED       = 0x00;
  constexpr uint8_t MODE_REQUESTED_DAY   = 0x01;
  constexpr uint8_t MODE_REQUESTED_NIGHT = 0x02;
  constexpr uint8_t MODE_OFF             = 0x03;

  // Slot selector values = low byte of the register 0x00DC
  constexpr uint8_t SLOT_T1 = 0x01;
  constexpr uint8_t SLOT_T2 = 0x02;
  constexpr uint8_t SLOT_T3 = 0x03;
  constexpr uint8_t SLOT_T4 = 0x04;
  constexpr uint8_t SLOT_TR = 0x0D;  // room temperature
}


// =============================================================================
// Helper Functions
// =============================================================================

inline uint16_t uint16from2Bytes(const std::vector<uint8_t>& data, size_t start)
{
  return (static_cast<uint16_t>(data[start]) << 8) | data[start+1];
}
