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

  // Candidates in the order they are tried (first free one is claimed)
  constexpr uint8_t CANDIDATES[] = { CANDIDATE_A, CANDIDATE_B, CANDIDATE_C };
  constexpr size_t  CANDIDATE_COUNT = sizeof(CANDIDATES) / sizeof(CANDIDATES[0]);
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
  constexpr uint16_t OTHER_BLOCK      = 0x1000;  // 0x80 probe: read 3 regs at 0x1000 (other layout)
  constexpr uint16_t OTHER_BLOCK_COUNT = 0x0003;
}

// Register addresses of the 30-register display block (0x00C8..0x00E5, written by the master).
// Use them directly with registerFromFrame() below.
// Meaning and certainty of every register: doc/ahd20Protocol.md section 6
namespace DisplayBlock
{
  constexpr uint16_t START     = ModbusRegister::DISPLAY;        // 0x00C8
  constexpr size_t   SIZE      = ModbusRegister::DISPLAY_COUNT;  // 30 registers
  constexpr uint16_t CLOCK     = 0x00CA;  // (weekday<<13)|(hour<<8)|minute
  constexpr uint16_t DAY       = 0x00CB;  // requested DAY temperature, 0.01 degC
  constexpr uint16_t NIGHT     = 0x00CD;  // requested NIGHT temperature
  constexpr uint16_t MODE      = 0x00CF;  // [mode u8][00]
  constexpr uint16_t ECO_TEMP  = 0x00D3;  // ECO requested temperature
  constexpr uint16_t SLOT_SEL  = 0x00DC;  // [flags][slot]
  constexpr uint16_t MEASURED  = 0x00DD;  // s16, 0.01 degC
  constexpr uint16_t REQUESTED = 0x00DE;  // s16, 0.01 degC
  constexpr uint16_t FLAGS     = 0x00DF;  // bit 3 PARTY, bit 5 ECO

  // Index of a register inside the stored block (_display[])
  constexpr size_t indexOf(uint16_t reg) { return static_cast<size_t>(reg - START); }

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

// Read one 16 bit register out of a master write frame (function 0x10):
//   byte 0 slave, 1 function, 2-3 start address, 4-5 register count, 6 byte count,
//   7.. data (big endian), last byte LRC.
// The start address is taken from the frame, so the caller only gives the register it
// wants. Returns 0 when the register is not part of the frame.
inline uint16_t registerFromFrame(const std::vector<uint8_t>& frame, uint16_t address)
{
  if ((frame.size() < 8) || (frame[1] != ModbusFunction::WRITE)) {
    return 0;
  }
  const uint16_t start = uint16from2Bytes(frame, 2);
  if (address < start) {
    return 0;
  }
  const size_t offset = 7 + (2 * static_cast<size_t>(address - start));
  const size_t end    = frame.size() - 1;   // last byte is the LRC
  if ((offset + 2) > end) {
    return 0;
  }
  return uint16from2Bytes(frame, offset);
}
