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
    static constexpr uint8_t ADDRESS_UNKNOWN      = 0x00; // _address value until confirmed
    static constexpr uint8_t ADDRESS_PROBE_CYCLES = 2;    // `00 FF 30` cycles seen with no answer
    static constexpr uint8_t AUX_IDENTITY         = 0x02; // byte 1 of the `40 FF 30` answer

    uint8_t _address        = ADDRESS_UNKNOWN; // our address on the bus (0xFF once confirmed)
    uint8_t _cyclesSeen     = 0;               // `00 FF 30` broadcast polls observed
    bool    _broadcastTaken = false;           // a `40 FF 30` answer was seen -> FF is used

    // --- setpoint write path: `0x36` param 0x0000, value in 0.1 degC ---
    static constexpr uint16_t SETPOINT_PARAM = 0x0000; // heating (room) setpoint, as F0 writes it
    // Word-sized atomic on purpose (rv32: native, lock-free, no libatomic); the
    // wire value stays a u16 little-endian, built in buildAuxAnswer().
    std::atomic<int32_t> _setpointRequest{-1};         // 0.1 degC value pending, -1 = none

    // --- heating ON/OFF write path: `0x35` switch params, 3-byte entries
    //     (param u16 LE + 1-byte value), same pair and order as F0 writes ---
    static constexpr uint16_t MODE_PARAM_A = 0x0031;
    static constexpr uint16_t MODE_PARAM_B = 0x002F;
    std::atomic<int32_t> _modeRequest{-1};             // 1 = heat, 0 = off, -1 = none

    // --- DHW (ECS) ON/OFF write path: same `0x35` channel, param 0x0040 (as F0) ---
    static constexpr uint16_t DHW_MODE_PARAM = 0x0040;
    std::atomic<int32_t> _dhwModeRequest{-1};          // 1 = heat, 0 = off, -1 = none

public:
    DriverDaikin(DeviceDatas* datas, DriverHomebus* hbs);
    ~DriverDaikin();

    void defaultState();

    void onDataReceived(const std::vector<uint8_t>& buffer);

    // Setters
    void setSetpointTemperature(float temp);
    void setMode(const std::string& mode);
    void setDhwSetpointTemperature(float temp);
    void setDhwMode(const std::string& mode);

private:
    static uint8_t computeCRC(const std::vector<uint8_t>& data);
    static void printPacket(const std::vector<uint8_t>& data);
    static std::string bytesToHex(const std::vector<uint8_t>& data);
    static std::string byteToBinary(const std::vector<uint8_t>& data, size_t index);

    void onOperatingPacketReceived(const std::vector<uint8_t>& buffer, bool isResponse);
    void onTemperaturePacketReceived(const std::vector<uint8_t>& buffer, bool isResponse);
    void onSoftTargetFlowPacketReceived(const std::vector<uint8_t>& buffer, bool isResponse);

    void detectAvailableAddress(const std::vector<uint8_t>& buffer);
    void onBroadcastRequest(const std::vector<uint8_t>& buffer);
    bool buildAuxAnswer(uint8_t packetType, const std::vector<uint8_t>& buffer,
                        std::vector<uint8_t>& payload);
    
    void sendResponse(uint8_t packetType, const std::vector<uint8_t>& datas);
};
