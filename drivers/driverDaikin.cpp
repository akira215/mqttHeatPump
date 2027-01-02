/*
  diverDaikin
  Repository: https://github.com/akira215/esp-ash-components
  License: GNU GENERAL PUBLIC LICENSE Version 3, 29 June 2007
  Author: Akira Shimahara

  This class decode the data coming from homebus and populate the application data structure (DeviceData)

  The constructor shall be called with a pointer to the application data structure (DeviceData)
  and a pointer to the homebus object to sendbyte
*/


#include <cstdio>
#include <bit> // For std::bit_cast

#include <time.h>
#include <sys/time.h>

#include <esp_timer.h>

#include "driverDaikin.h"
#include "p1p2protocol.h"

#include <esp_log.h>

static const char *TAG = "DriverDaikin";


// Static
// ==========================================================================
// CRC Calculation
// ==========================================================================
const uint8_t DriverDaikin::CRC_TABLE[256] = {
    0x00, 0xd0, 0x13, 0xc3, 0x26, 0xf6, 0x35, 0xe5, 0x4c, 0x9c, 0x5f, 0x8f,
    0x6a, 0xba, 0x79, 0xa9, 0x98, 0x48, 0x8b, 0x5b, 0xbe, 0x6e, 0xad, 0x7d,
    0xd4, 0x04, 0xc7, 0x17, 0xf2, 0x22, 0xe1, 0x31, 0x83, 0x53, 0x90, 0x40,
    0xa5, 0x75, 0xb6, 0x66, 0xcf, 0x1f, 0xdc, 0x0c, 0xe9, 0x39, 0xfa, 0x2a,
    0x1b, 0xcb, 0x08, 0xd8, 0x3d, 0xed, 0x2e, 0xfe, 0x57, 0x87, 0x44, 0x94,
    0x71, 0xa1, 0x62, 0xb2, 0xb5, 0x65, 0xa6, 0x76, 0x93, 0x43, 0x80, 0x50,
    0xf9, 0x29, 0xea, 0x3a, 0xdf, 0x0f, 0xcc, 0x1c, 0x2d, 0xfd, 0x3e, 0xee,
    0x0b, 0xdb, 0x18, 0xc8, 0x61, 0xb1, 0x72, 0xa2, 0x47, 0x97, 0x54, 0x84,
    0x36, 0xe6, 0x25, 0xf5, 0x10, 0xc0, 0x03, 0xd3, 0x7a, 0xaa, 0x69, 0xb9,
    0x5c, 0x8c, 0x4f, 0x9f, 0xae, 0x7e, 0xbd, 0x6d, 0x88, 0x58, 0x9b, 0x4b,
    0xe2, 0x32, 0xf1, 0x21, 0xc4, 0x14, 0xd7, 0x07, 0xd9, 0x09, 0xca, 0x1a,
    0xff, 0x2f, 0xec, 0x3c, 0x95, 0x45, 0x86, 0x56, 0xb3, 0x63, 0xa0, 0x70,
    0x41, 0x91, 0x52, 0x82, 0x67, 0xb7, 0x74, 0xa4, 0x0d, 0xdd, 0x1e, 0xce,
    0x2b, 0xfb, 0x38, 0xe8, 0x5a, 0x8a, 0x49, 0x99, 0x7c, 0xac, 0x6f, 0xbf,
    0x16, 0xc6, 0x05, 0xd5, 0x30, 0xe0, 0x23, 0xf3, 0xc2, 0x12, 0xd1, 0x01,
    0xe4, 0x34, 0xf7, 0x27, 0x8e, 0x5e, 0x9d, 0x4d, 0xa8, 0x78, 0xbb, 0x6b,
    0x6c, 0xbc, 0x7f, 0xaf, 0x4a, 0x9a, 0x59, 0x89, 0x20, 0xf0, 0x33, 0xe3,
    0x06, 0xd6, 0x15, 0xc5, 0xf4, 0x24, 0xe7, 0x37, 0xd2, 0x02, 0xc1, 0x11,
    0xb8, 0x68, 0xab, 0x7b, 0x9e, 0x4e, 0x8d, 0x5d, 0xef, 0x3f, 0xfc, 0x2c,
    0xc9, 0x19, 0xda, 0x0a, 0xa3, 0x73, 0xb0, 0x60, 0x85, 0x55, 0x96, 0x46,
    0x77, 0xa7, 0x64, 0xb4, 0x51, 0x81, 0x42, 0x92, 0x3b, 0xeb, 0x28, 0xf8,
    0x1d, 0xcd, 0x0e, 0xde};

DriverDaikin::DriverDaikin(DeviceDatas* datas, DriverHomebus* hbs) : _pDatas(datas), _hbs(hbs)
{
    ESP_LOGI(TAG, "DriverDaikin::DriverDaikin() starting");
}

DriverDaikin::~DriverDaikin()
{

}

//static 
uint8_t DriverDaikin::computeCRC(const std::vector<uint8_t>& data)
{
    uint8_t crc = 0;
    for (size_t i = 0; i < data.size() - 1; i++) {
        crc = CRC_TABLE[(crc ^ data[i]) & 0xFF];
    }
    return crc;
}

//static 
void DriverDaikin::printPacket(const std::vector<uint8_t>& data)
{
    // filter log
    //if(data[1] != 0x00)
    //    return;


    struct timeval tv;
    struct tm      timeinfo;

    // Wall-clock time with sub-second precision (esp_timer backed, us resolution)
    gettimeofday(&tv, nullptr);
    localtime_r(&tv.tv_sec, &timeinfo);

    printf("%04d-%02d-%02d %02d:%02d:%02d.%03d | ",
        timeinfo.tm_year + 1900,
        timeinfo.tm_mon + 1,
        timeinfo.tm_mday,
        timeinfo.tm_hour,
        timeinfo.tm_min,
        timeinfo.tm_sec,
        static_cast<int>(tv.tv_usec / 1000));

    for (uint8_t byte : data) {
        // %02X prints 0-15 as '00'-'0F' in uppercase hex
        printf("%02X ", byte); 
    }
    printf("\n"); // Newline at the end
}

void DriverDaikin::defaultState()
{
    if (_pDatas == nullptr)
        return;

    _pDatas->setByKey(DataKey::heatingOn,               "off");
    _pDatas->setByKey(DataKey::setpointTemperature,     0.0f);
    _pDatas->setByKey(DataKey::roomTemperature,         0.0f);
    _pDatas->setByKey(DataKey::waterPressure,           0.0f);
    _pDatas->setByKey(DataKey::leavingTemperature,      0.0f);
    _pDatas->setByKey(DataKey::outdoorTemperature,      0.0f);  
    _pDatas->setByKey(DataKey::returnTemperature,       0.0f);
    _pDatas->setByKey(DataKey::flowrate,                0.0f);
    _pDatas->setByKey(DataKey::compressor,              false);
    _pDatas->setByKey(DataKey::circulator,              false);
    _pDatas->setByKey(DataKey::backupHeater1,           false);
    _pDatas->setByKey(DataKey::backupHeater2,           false);
    _pDatas->setByKey(DataKey::valve3way,               "HEAT");
    _pDatas->setByKey(DataKey::dhwOn,                   "off");
    _pDatas->setByKey(DataKey::dhwCurrentTemperature,   0.0f);
    _pDatas->setByKey(DataKey::dhwSetpointTemperature,   0.0f);
    _pDatas->setByKey(DataKey::dhwTargetTemperature,    0.0f);
        
}

// this method only route the data to the correct handler
void DriverDaikin::onDataReceived(const std::vector<uint8_t>& buffer)
{
    // Validate CRC
    uint8_t received_crc = buffer.back();
    uint8_t calculated_crc = computeCRC( buffer );

    if (received_crc != calculated_crc) {
        ESP_LOGE(TAG, "CRC error: received 0x%02X, calculated 0x%02X (len=%lu)",
                received_crc, calculated_crc, buffer.size());
        ESP_LOG_BUFFER_HEXDUMP(TAG, buffer.data(), buffer.size(), ESP_LOG_INFO);
        return;
    }

    #ifdef CONFIG_PRINT_DAIKIN_PACKETS
        printPacket(buffer);
    #endif

    // The 3 firts bytes are the header 
    uint8_t direction = buffer[0];
    uint8_t address = buffer[1];
    uint8_t packetType = buffer[2];

    if (address == Address::MAIN_CONTROLLER)
    {
        bool isResponse = (direction == Direction::RESPONSE);

        // Routing packet type
        if (packetType == PacketType::OPERATING_STATUS) {
            onOperatingPacketReceived(buffer, isResponse);
            return;
        } else if (packetType == PacketType::TEMPERATURES) {
            onTemperaturePacketReceived(buffer, isResponse);
            return;
        } else if (packetType == PacketType::TIME_AND_STATUS) {
            onTimeAndStatusPacketReceived(buffer, isResponse);
            return;
        } else if (packetType == PacketType::SOFT_TARGET_FLOW) {
            onSoftTargetFlowPacketReceived(buffer, isResponse);
            return;
        }

    } else if (address == Address::DEVICE_ADDRESS && direction == Direction::REQUEST
               && packetType >= PacketType::POLL_AUX && packetType <= PacketType::AUX_LAST) {
        // `00 FF 3x`: the master addresses "any auxiliary controller" - the
        // enrollment dialog (`00 FF 30` answered -> master sends `00 FF 31`, ...)
        // and the broadcast enumeration. `00 FF 30` also drives the FF check.
        if (_address == Address::UNKNOWN) {
            detectAvailableAddress(buffer); // counts the `00 FF 30` cycles
        }
        onBroadcastRequest(buffer);
        return;
    } else if (_address == Address::UNKNOWN) {
        // Still checking whether 0xFF is free: watch for a `40 FF 30` answer.
        // (Our own `40 FF 3x` echo only exists once _address is set -> never here.)
        detectAvailableAddress(buffer);
        return;
    } // (address == Address::MAIN_CONTROLLER)

}

// Packet type 10
void DriverDaikin::onOperatingPacketReceived(const std::vector<uint8_t>& buffer, bool isResponse)
{

    if (isResponse) // Response packet 40 00 10
    {
        if (buffer.size() < (OperatingPacket::DHW_MODE  + 1)){
            ESP_LOGW(TAG, "Request Packet type 10 length is %d < required %d. All packet is ignored", 
                        buffer.size(), (OperatingPacket::DHW_MODE  + 1));
            return;
        }
        
        _pDatas->setByKey(DataKey::heatingOn, 
                        getBit(byteFromPosition(buffer, OperatingPacket::CONTROL_MODE ), 0) ? "heat" : "off");
    
        _pDatas->setByKey(DataKey::dhwOn, 
                        getBit(byteFromPosition(buffer, OperatingPacket::DHW_POWER_STATUS ), 0) ? "heat" : "off");
        
        _pDatas->setByKey(DataKey::setpointTemperature, 
                        integerDecToFloat(buffer, OperatingPacket::SETPOINT_TEMPERATURE ));

        // user DHW setpoint (0x10 payload 4-5, integer + tenths, 37 00 = 55.0)
        _pDatas->setByKey(DataKey::dhwSetpointTemperature, 
                        integerDecToFloat(buffer, OperatingPacket::DHW_SETPOINT_TEMPERATURE ));

        ActuatorsStatus actuators =  std::bit_cast<ActuatorsStatus>(
                                byteFromPosition(buffer, OperatingPacket::ACTUATORS));
        // bit-fields are uint8_t: cast to bool, else setByKey() picks the
        // (empty) IData::setValue(const int&) stub through integral promotion
        _pDatas->setByKey(DataKey::compressor,      static_cast<bool>(actuators.compressor));
        _pDatas->setByKey(DataKey::circulator,      static_cast<bool>(actuators.circulator));
        _pDatas->setByKey(DataKey::backupHeater1,   static_cast<bool>(actuators.backup1));
        _pDatas->setByKey(DataKey::backupHeater2,   static_cast<bool>(actuators.backup2));

    } else { // Request packet 00 00 10
        // Nothing to do, we already read what is interesting on response packet
    }
    
}

// Packet type 11
void DriverDaikin::onTemperaturePacketReceived(const std::vector<uint8_t>& buffer, bool isResponse)
{
    
    if (isResponse) // Response packet 40 00 11
    {
        if (buffer.size() < (TemperaturePacket::ROOM_TEMP_OFFSET + 2)){
            ESP_LOGW(TAG, "Request Packet type 11 length is %d < required %d. All packet is ignored", 
                        buffer.size(), (TemperaturePacket::ROOM_TEMP_OFFSET + 2));
            return;
        }
       
        _pDatas->setByKey(DataKey::leavingTemperature, 
                        fixedPointToFloat(buffer, TemperaturePacket::LWT_TEMP_OFFSET));
        
        _pDatas->setByKey(DataKey::dhwCurrentTemperature, 
                        fixedPointToFloat(buffer, TemperaturePacket::DWT_TEMP_OFFSET));
        
        _pDatas->setByKey(DataKey::outdoorTemperature, 
                        fixedPointToFloat(buffer, TemperaturePacket::OUTDOOR_TEMP_OFFSET));
        
        _pDatas->setByKey(DataKey::returnTemperature, 
                        fixedPointToFloat(buffer, TemperaturePacket::RWT_TEMP_OFFSET));
        
        _pDatas->setByKey(DataKey::roomTemperature, 
                        fixedPointToFloat(buffer, TemperaturePacket::ROOM_TEMP_OFFSET));

    } else { // Request packet 00 00 11
       // Nothing to do, we already read what is interesting on response packet
    }
}

// Packet type 12
void DriverDaikin::onTimeAndStatusPacketReceived(const std::vector<uint8_t>& buffer, bool isResponse)
{
    if (isResponse) // Response packet 40 00 12
    {
         if (buffer.size() < (TimeAndStatusPacket::VALVE_3_WAY + 2)){
            ESP_LOGW(TAG, "Request Packet type 12 length is %d < required %d. All packet is ignored", 
                        buffer.size(), (TimeAndStatusPacket::VALVE_3_WAY + 2));
            return;
        }

        _pDatas->setByKey(DataKey::valve3way, 
                        getBit(byteFromPosition(buffer, TimeAndStatusPacket::VALVE_3_WAY ), 7) ? "DHW" : "HEAT");

    } else { // Request packet 00 00 12
        // Nothing to do, we already read what is interesting on response packet
    }

}

// Packet type 13
void DriverDaikin::onSoftTargetFlowPacketReceived(const std::vector<uint8_t>& buffer, bool isResponse)
{
    
    if (isResponse) // Response packet 40 00 13
    {
         if (buffer.size() < (SoftTargetFlowPacket::FLOWRATE_OFFSET   + 2)){
            ESP_LOGW(TAG, "Request Packet type 13 length is %d < required %d. All packet is ignored", 
                        buffer.size(), (SoftTargetFlowPacket::FLOWRATE_OFFSET + 2));
            return;
        }

        _pDatas->setByKey(DataKey::dhwTargetTemperature, 
                        integerDecToFloat( buffer, SoftTargetFlowPacket::DHW_SETPOINT ));

        _pDatas->setByKey(DataKey::waterPressure, 
                    static_cast<float>( buffer[SoftTargetFlowPacket::WATER_PRESSURE_OFFSET] ) / 10.0f);
       
        _pDatas->setByKey(DataKey::flowrate, 
                    static_cast<float>( uint16FromPosition(buffer, SoftTargetFlowPacket::FLOWRATE_OFFSET)) / 10.0f);


    } else { // Request packet 00 00 13
        // Nothing to do, we already read what is interesting on response packet
    }
}

// Our address is the broadcast address 0xFF, but only if nobody uses it: the
// master polls the broadcast once per cycle with `00 FF 30`, and an auxiliary
// controller using FF would answer `40 FF 30`. After CONFIG_ADDRESS_PROBE_CYCLES
// (Kconfig, "Daikin driver configuration", default 2) complete cycles with no
// answer, FF becomes our address; a single `40 FF 30` marks it as taken and we
// stay silent.
// One shot: runs while _address is Address::UNKNOWN, never again once FF is
// confirmed.
void DriverDaikin::detectAvailableAddress(const std::vector<uint8_t>& buffer)
{
    if (_address != Address::UNKNOWN || buffer.size() < P1P2::HEADER_SIZE) {
        return; // already confirmed / malformed frame
    }
    if (buffer[1] != Address::DEVICE_ADDRESS || buffer[2] != PacketType::POLL_AUX) {
        return; // only `00 FF 30` / `40 FF 30` matter here
    }

    if (buffer[0] == Direction::RESPONSE) { // `40 FF 30`: somebody already answers FF
        if (!_broadcastTaken) {
            ESP_LOGW(TAG, "Address 0xFF is answered by a device - not taking it");
        }
        _broadcastTaken = true;
        return;
    }
    if (buffer[0] != Direction::REQUEST || _broadcastTaken) {
        return;
    }

    // the first poll arms the check, each following poll closes one cycle
    if (++_cyclesSeen <= CONFIG_ADDRESS_PROBE_CYCLES) {
        return;
    }

    _address = Address::DEVICE_ADDRESS;
    ESP_LOGI(TAG, "No answer to `00 FF 30` for %d cycles - our address is 0xFF",
             CONFIG_ADDRESS_PROBE_CYCLES);
}

// The master's clock, taken from the `0x31` request addressed to us (payload 6..11 =
// YY MM DD HH MM SS, local time, year = 2000 + byte): it is the time source of the
// device. Valid as soon as the year is > 2000 - at start up the master sends 00 (no
// date yet) and the device clock stays at 1970 (invalid). Nothing is logged here:
// Main logs each synchronisation.
void DriverDaikin::onMasterClock(const std::vector<uint8_t>& buffer)
{
    const uint8_t year   = buffer[DateTimePacket::YEAR];
    const uint8_t month  = buffer[DateTimePacket::MONTH];
    const uint8_t day    = buffer[DateTimePacket::DAY];
    const uint8_t hour   = buffer[DateTimePacket::HOUR];
    const uint8_t minute = buffer[DateTimePacket::MINUTE];
    const uint8_t second = buffer[DateTimePacket::SECOND];

    if (year == 0) { // 2000: no date yet -> invalid
        _clock.store(0);
        return;
    }
    _clock.store((static_cast<uint32_t>(year)   << 26) |
                 (static_cast<uint32_t>(month)  << 22) |
                 (static_cast<uint32_t>(day)    << 17) |
                 (static_cast<uint32_t>(hour)   << 12) |
                 (static_cast<uint32_t>(minute) << 6)  |
                  static_cast<uint32_t>(second));
    _clockStampUs.store(static_cast<uint32_t>(esp_timer_get_time()));
}

bool DriverDaikin::getMasterClock(DateTimePacket::Clock& out, uint32_t& ageMs) const
{
    const uint32_t packed = _clock.load();
    if (packed == 0) {
        return false; // no valid clock received yet
    }
    out.year   = static_cast<uint16_t>(2000 + (packed >> 26));
    out.month  = static_cast<uint8_t>((packed >> 22) & 0x0F);
    out.day    = static_cast<uint8_t>((packed >> 17) & 0x1F);
    out.hour   = static_cast<uint8_t>((packed >> 12) & 0x1F);
    out.minute = static_cast<uint8_t>((packed >> 6) & 0x3F);
    out.second = static_cast<uint8_t>(packed & 0x3F);
    ageMs = static_cast<uint32_t>(static_cast<uint32_t>(esp_timer_get_time()) -
                                  _clockStampUs.load()) / 1000u;
    return true;
}

// `00 FF 3x` broadcast request: the master addresses "any auxiliary controller".
// This is the enrollment dialog - answering `00 FF 30` makes the master continue
// with `00 FF 31` (identity + date), then the rest of its work-list (`32`, `35`,
// `36`, ...). Payloads mirror the real controllers (F0 / F1):
//   0x30: `01 <identity> 00x12`  -> ours: 40 FF 30 01 02 00..00 58
//   0x31: `00 00 00 01 00 00` + the master's clock (request payload 6..11, DateTimePacket)
//   0x32: 16 x 0x00 (like F1)
//   0x35/36/38/39/3A/3B/3C: all 0xFF, same length as the request (F0 answers
//          "no data" that way); 0x3E echoes its sub-index byte, rest 0xFF
// The answer is expected within ~20 ms (100 ms max) of the request. Silent until
// FF is confirmed as our address. Runs in the rx task right after the frame is
// decoded: sendBytes() is non-blocking (copy encoder) so it leaves within a few
// ms; our own echo (`40 FF 3x`) is dropped by the router.
void DriverDaikin::onBroadcastRequest(const std::vector<uint8_t>& buffer)
{
    if (_address == Address::UNKNOWN || buffer.size() < P1P2::HEADER_SIZE + 1) {
        return; // address not confirmed yet / malformed frame
    }

    const uint8_t packetType = buffer[2];
    std::vector<uint8_t> payload;
    if (!buildAuxAnswer(packetType, buffer, payload)) {
        return; // type not answered (already logged)
    }

    //ESP_LOGD(TAG, "Answering `00 FF %02X` broadcast as 0x%02X", packetType, _address);
    sendResponse(packetType, payload);
}

// Build the answer payload of an auxiliary controller request (`00 FF 3x`),
// mirroring the real controllers on this bus:
//   0x30: `01 <identity> 00x12` (identity = AuxController::IDENTITY 0x02 -> ...58)
//   0x31: `00 00 00 01 00 00` + the master's clock echoed (F1's identity)
//   0x32: 16 x 0x00 (like F1)
//   0x35/36/38/39/3A/3B/3C: all 0xFF, same length as the request (F0 "no data")
//   0x3E: sub-index echoed, rest 0xFF (F0)
// Returns false when the type is not answered.
bool DriverDaikin::buildAuxAnswer(uint8_t packetType, const std::vector<uint8_t>& buffer,
                                  std::vector<uint8_t>& payload)
{
    const size_t payloadStart = P1P2::HEADER_SIZE;                // 3
    const size_t payloadLen   = buffer.size() - payloadStart - 1; // without the CRC
    payload.clear();

    switch (packetType) {
        case PacketType::POLL_AUX: // 0x30: preset 0x01 + our identity byte
            payload.assign(14, 0x00);
            payload[0] = 0x01;
            payload[1] = AuxController::IDENTITY;
            if (_setpointRequest.load(std::memory_order_relaxed) >= 0) {
                payload[5] = 0x01; // work-list byte 5 = 0x36 -> master sends `00 FF 36`
            }
            if (_modeRequest.load(std::memory_order_relaxed) >= 0 ||
                _dhwModeRequest.load(std::memory_order_relaxed) >= 0) {
                payload[4] = 0x01; // work-list byte 4 = 0x35 -> master sends `00 FF 35`
            }
            return true;

        case PacketType::INDOOR_UNIT_NAME: { // 0x36: parameter push, WriteParam::SETPOINT = setpoint
            payload.assign(payloadLen, 0xFF); // "no data" like F0, unless a setpoint is pending
            const int32_t pending = _setpointRequest.exchange(-1, std::memory_order_relaxed);
            if (pending >= 0 && payloadLen >= 4) {
                payload[0] = static_cast<uint8_t>(WriteParam::SETPOINT & 0xFF);
                payload[1] = static_cast<uint8_t>((WriteParam::SETPOINT >> 8) & 0xFF);
                payload[2] = static_cast<uint8_t>(pending & 0xFF);
                payload[3] = static_cast<uint8_t>((pending >> 8) & 0xFF);
                ESP_LOGI(TAG, "Sending setpoint 0x%04X = %ld (%.1f degC) in the 0x36 answer",
                         WriteParam::SETPOINT, static_cast<long>(pending), pending / 10.0f);
            }
            return true;
        }

        case PacketType::OUTDOOR_UNIT_NAME: { // 0x35: ON/OFF switches, 3-byte entries (param u16 LE + value u8)
            payload.assign(payloadLen, 0xFF); // "no data" like F0, unless a switch is pending
            size_t pos = 0;
            auto addSwitch = [&payload, &pos, payloadLen](uint16_t param, uint8_t value) {
                if (pos + 3 > payloadLen) {
                    return;
                }
                payload[pos++] = static_cast<uint8_t>(param & 0xFF);
                payload[pos++] = static_cast<uint8_t>((param >> 8) & 0xFF);
                payload[pos++] = value;
            };

            const int32_t mode = _modeRequest.exchange(-1, std::memory_order_relaxed);
            if (mode >= 0) {
                addSwitch(WriteParam::HEATING_MODE_A, static_cast<uint8_t>(mode)); // 0x0031
                addSwitch(WriteParam::HEATING_MODE_B, static_cast<uint8_t>(mode)); // 0x002F
                ESP_LOGI(TAG, "Sending heating mode %s (%ld) in the 0x35 answer",
                         mode ? "heat" : "off", static_cast<long>(mode));
            }

            const int32_t dhw = _dhwModeRequest.exchange(-1, std::memory_order_relaxed);
            if (dhw >= 0) {
                addSwitch(WriteParam::DHW_MODE, static_cast<uint8_t>(dhw)); // 0x0040
                ESP_LOGI(TAG, "Sending DHW mode %s (%ld) in the 0x35 answer",
                         dhw ? "heat" : "off", static_cast<long>(dhw));
            }
            return true;
        }

        case PacketType::AUX_CONTROLLER_ID_DATE_TIME: { // 0x31: identity + the master's clock echoed
            if (payloadLen < 12) {
                ESP_LOGW(TAG, "0x31 payload too short (%u)", static_cast<unsigned>(payloadLen));
                return false;
            }
            // The master fills the 6 bytes addressed to us with its own clock:
            // payload 6..11 (abs 9..14) = YY MM DD HH MM SS, plain binary, year = 2000 + byte
            // (doc/daikinProtocol.md 5.2). Kept for the device time sync, echoed below.
            onMasterClock(buffer);
            payload = { 0x00, 0x00, 0x00, 0x01, 0x00, 0x00 }; // identity bytes as F1
            payload.insert(payload.end(),
                           buffer.begin() + payloadStart + 6,
                           buffer.begin() + payloadStart + 12);
            return true;
        }

        case PacketType::UNKNOWN_32: // 0x32: 16 bytes, all zero (like F1)
            payload.assign(16, 0x00);
            return true;

        case PacketType::OPERATION_CONTROL: // 0x38
        case PacketType::COUNTER_ALARM:     // 0x39
        case PacketType::UNKNOWN_3A:        // 0x3A
        case PacketType::UNKNOWN_3B:        // 0x3B
        case PacketType::UNKNOWN_3C:        // 0x3C
            payload.assign(payloadLen, 0xFF); // "no data", like F0
            return true;

        case PacketType::UNKNOWN_3E: // sub-indexed tables: echo the sub-index, rest 0xFF
            payload.assign(payloadLen, 0xFF);
            if (payloadLen > 0) {
                payload[0] = buffer[payloadStart];
            }
            return true;

        default:
            ESP_LOGW(TAG, "Auxiliary type 0x%02X not answered", packetType);
            return false;
    }
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////
///                                 Communication to Daikin                                             //
//////////////////////////////////////////////////////////////////////////////////////////////////////////
void DriverDaikin::sendResponse(uint8_t packetType, const std::vector<uint8_t>& datas)
{
    if (_address == Address::UNKNOWN) {
        ESP_LOGW(TAG, "Cannot respond: auxiliary address not yet discovered");
        return;
    }
    std::vector<uint8_t> res;
    res.reserve(3 + datas.size() +1 );
    std::vector<uint8_t> header =  { Direction::RESPONSE, _address, packetType };
    res.insert(res.end(), header.begin(), header.end());
    res.insert(res.end(), datas.begin(), datas.end());
    res.push_back(0xFF);

    uint8_t crc = computeCRC( res );
    res.back() = crc;
    //ESP_LOGD(TAG, "TX %s", bytesToHex(res).c_str());

    _hbs->sendBytes( res );

}


///////////////////// Setters  /////////////////////
// setSetpointTemperature() (0x36 param 0x0000), setMode() (0x35 params
// 0x0031 / 0x002F) and setDhwMode() (0x35 param 0x0040) perform bus writes;
// setDhwSetpointTemperature() is still a stub. Applied values are read back
// from the bus.

// Request a new heating setpoint (same mechanism as the real external
// controllers): the value is not written directly - we first ask the master for
// the `0x36` exchange (work-list byte 5 in the `40 FF 30` answer) and then
// answer `00 FF 36` with param `WriteParam::SETPOINT` (0x0000) = value in
// 0.1 degC (`00 00 <lo> <hi>` + 0xFF padding, e.g. 22.0 degC -> `00 00 DC 00`).
// The master forwards it to the heat pump; the applied value comes back on
// `40 00 10` (setpointTemperature).
void DriverDaikin::setSetpointTemperature(float temp)
{
    if (!(temp >= 5.0f && temp <= 30.0f)) {
        ESP_LOGW(TAG, "Setpoint temperature %f out of range - ignored", temp);
        return;
    }
    const int32_t raw = static_cast<int32_t>(temp * 10.0f + 0.5f);
    _setpointRequest.store(raw, std::memory_order_relaxed);
    ESP_LOGI(TAG, "Setpoint %.1f degC requested (%ld) - waiting for the 0x36 exchange",
             temp, static_cast<long>(raw));
}

// Turn the heating ON ("heat") or OFF ("off") - same mechanism as F0: ask the
// master for the `0x35` exchange (work-list byte 4 in the `40 FF 30` answer),
// then answer `00 FF 35` with the switch pair `WriteParam::HEATING_MODE_A/B`
// (0x0031 / 0x002F) = 1 (heat) or 0 (off) - 3-byte entries: param u16 LE +
// 1-byte value, 0xFF padding. The master forwards it to the heat pump; the
// applied state comes back on `40 00 10` byte 3 (CONTROL_MODE -> heatingOn).

void DriverDaikin::setMode(const std::string& mode)
{
    int32_t value;
    if (mode == "heat") {
        value = 1;
    } else if (mode == "off") {
        value = 0;
    } else {
        ESP_LOGW(TAG, "Unknown mode \"%s\" - expected \"heat\" or \"off\"", mode.c_str());
        return;
    }
    _modeRequest.store(value, std::memory_order_relaxed);
    ESP_LOGI(TAG, "Heating mode %s requested - waiting for the 0x35 exchange", mode.c_str());
}

void DriverDaikin::setDhwSetpointTemperature(float temp)
{
    ESP_LOGD(TAG, "DHW Setpoint temperature: %f", temp);
}

// Turn the DHW (ECS) ON ("heat") or OFF ("off") - same `0x35` switch channel as
// setMode(); F0 writes param `WriteParam::DHW_MODE` (0x0040) = 1 / 0
// (`40 F0 35 40 00 00 FFx15 27` for off).
// Our answer `40 FF 35 40 00 <v> FFx15` = A6 (off) / 7F (heat); the applied state
// comes back on `40 00 10` byte 6 (DHW_POWER_STATUS -> dhwOn).
void DriverDaikin::setDhwMode(const std::string& mode)
{
    int32_t value;
    if (mode == "heat") {
        value = 1;
    } else if (mode == "off") {
        value = 0;
    } else {
        ESP_LOGW(TAG, "Unknown DHW mode \"%s\" - expected \"heat\" or \"off\"", mode.c_str());
        return;
    }
    _dhwModeRequest.store(value, std::memory_order_relaxed);
    ESP_LOGI(TAG, "DHW mode %s requested - waiting for the 0x35 exchange", mode.c_str());
}
