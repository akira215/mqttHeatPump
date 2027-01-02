/*
  diverDaikin
  Repository: https://github.com/akira215/esp-ash-components
  License: GNU GENERAL PUBLIC LICENSE Version 3, 29 June 2007
  Author: Akira Shimahara

  This class decode the data coming from homebus and populate the application data structure (DeviceData)

  The constructor shall be called with a pointer to the application data structure (DeviceData)
  and a pointer to the homebus object to sendbyte
*/

#pragma once
#include "deviceDatas.h"
#include "driverHomebus.h"

#include <atomic>
#include <vector>

#include "p1p2protocol.h"


// Driver class used for testing only
class DriverDaikin final
{
    static const uint8_t CRC_TABLE[];
    DeviceDatas*    _pDatas = nullptr;
    DriverHomebus*  _hbs    = nullptr;

    // --- our address: the broadcast address FF, once verified nobody uses it ---
    // (`00 FF 30` cycles seen with no answer -> CONFIG_ADDRESS_PROBE_CYCLES, Kconfig)
    uint8_t _address        = Address::UNKNOWN; // our address on the bus (0xFF once confirmed)
    uint8_t _cyclesSeen     = 0;                // `00 FF 30` broadcast polls observed
    bool    _broadcastTaken = false;            // a `40 FF 30` answer was seen -> FF is used

    // --- setpoint write path: `0x36` WriteParam::SETPOINT, value in 0.1 degC ---
    // Word-sized atomic on purpose (rv32: native, lock-free, no libatomic); the
    // wire value stays a u16 little-endian, built in buildAuxAnswer().
    std::atomic<int32_t> _setpointRequest{-1};         // 0.1 degC value pending, -1 = none

    // --- heating ON/OFF write path: `0x35` switches WriteParam::HEATING_MODE_A/B,
    //     3-byte entries (param u16 LE + 1-byte value), same pair and order as F0 writes ---
    std::atomic<int32_t> _modeRequest{-1};             // 1 = heat, 0 = off, -1 = none

    // --- DHW (ECS) ON/OFF write path: same `0x35` channel, WriteParam::DHW_MODE (as F0) ---
    std::atomic<int32_t> _dhwModeRequest{-1};          // 1 = heat, 0 = off, -1 = none

    // --- Daikin master clock: the `0x31` request payload 6..11 (YY MM DD HH MM SS,
    //     local time, year = 2000 + byte). Packed in one word (rv32: native, lock-free):
    //     year-2000 (6 bits) | month (4) | day (5) | hour (5) | minute (6) | second (6).
    //     0 = no valid clock received yet (a year byte of 00 -> year 2000 is not valid).
    std::atomic<uint32_t> _clock{0};
    std::atomic<uint32_t> _clockStampUs{0};            // esp_timer low 32 bits of the sample

public:
    DriverDaikin(DeviceDatas* datas, DriverHomebus* hbs);
    ~DriverDaikin();

    void defaultState();

    void onDataReceived(const std::vector<uint8_t>& buffer);

    /// @brief Last Daikin master clock received on the `0x31` request (valid once the
    /// year is > 2000: at start up the master sends 00 = no date yet).
    /// @param out the decoded date/time, local time (as shown by the heat pump)
    /// @param ageMs how old the sample is (for the sub-second part of a sync)
    /// @return false while no valid clock has been received
    bool getMasterClock(DateTimePacket::Clock& out, uint32_t& ageMs) const;

    // Setters
    void setSetpointTemperature(float temp);
    void setMode(const std::string& mode);
    void setDhwSetpointTemperature(float temp);
    void setDhwMode(const std::string& mode);

private:
    static uint8_t computeCRC(const std::vector<uint8_t>& data);
    static void printPacket(const std::vector<uint8_t>& data);

    void onOperatingPacketReceived(const std::vector<uint8_t>& buffer, bool isResponse);
    void onTemperaturePacketReceived(const std::vector<uint8_t>& buffer, bool isResponse);
    void onSoftTargetFlowPacketReceived(const std::vector<uint8_t>& buffer, bool isResponse);
    void onTimeAndStatusPacketReceived(const std::vector<uint8_t>& buffer, bool isResponse);
    void detectAvailableAddress(const std::vector<uint8_t>& buffer);
    void onMasterClock(const std::vector<uint8_t>& buffer);
    void onBroadcastRequest(const std::vector<uint8_t>& buffer);
    bool buildAuxAnswer(uint8_t packetType, const std::vector<uint8_t>& buffer,
                        std::vector<uint8_t>& payload);
    
    void sendResponse(uint8_t packetType, const std::vector<uint8_t>& datas);
};
