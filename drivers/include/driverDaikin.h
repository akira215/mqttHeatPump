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

#include <vector>

#include "p1p2protocol.h"


// Driver class used for testing only
class DriverDaikin final
{
    static const uint8_t CRC_TABLE[];
    DeviceDatas*    _pDatas = nullptr;
    DriverHomebus*  _hbs    = nullptr;

    // --- auxiliary controller address discovery (one shot) ---
    static constexpr uint8_t ADDRESS_UNKNOWN          = 0x00; // _address value until discovered
    static constexpr uint8_t ADDRESS_DISCOVERY_CYCLES = 2;    // poll groups observed before committing

    uint8_t  _address      = ADDRESS_UNKNOWN; // our slot on the bus, 0x00 = not set yet
    uint16_t _polledMask   = 0;               // bit N = slot (AUX_FIRST + N) polled in the group
    uint16_t _answeredMask = 0;               // bit N = slot answered with a `40 Fx 30` frame
    uint8_t  _cyclesSeen   = 0;               // complete auxiliary poll groups observed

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
    void onDedicatedPacketReceived(const std::vector<uint8_t>& buffer);

    void detectAvailableAddress(const std::vector<uint8_t>& buffer);
    void commitAddress();
    void onBroadcastRequest(const std::vector<uint8_t>& buffer);
    bool buildAuxAnswer(uint8_t packetType, const std::vector<uint8_t>& buffer,
                        std::vector<uint8_t>& payload);
    
    void sendAcknowledge(uint8_t packetType);
    void sendResponse(uint8_t packetType, const std::vector<uint8_t>& datas);
};
