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
#include <bitset>
#include <cstring>

#include <time.h>
#include <sys/time.h>

#include <format>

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

// static, for debug
std::string DriverDaikin::bytesToHex(const std::vector<uint8_t>& data)
{
    if (data.empty()) {
        return "";
    }

    static constexpr char hex_chars[] = "0123456789abcdef";
    
    // Each byte takes 2 hex chars + 1 space, minus 1 trailing space
    std::string result(data.size() * 3 - 1, ' ');

    for (size_t i = 0; i < data.size(); ++i) {
        result[i * 3]     = hex_chars[(data[i] >> 4) & 0x0F];
        result[i * 3 + 1] = hex_chars[data[i] & 0x0F];
    }

    return result;
}

std::string DriverDaikin::byteToBinary(const std::vector<uint8_t>& data, size_t index)
{
    index += 3;
    if (index >= data.size()) {
        return ""; // Return empty string if index is out of bounds
    }

    return std::format("Byte {} : ", index - 3) + std::bitset<8>(data[index]).to_string();
}

void DriverDaikin::defaultState()
{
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
    _pDatas->setByKey(DataKey::dhwOn,                   "off");
    _pDatas->setByKey(DataKey::dhwCurrentTemperature,   0.0f);
        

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

        // Handle temperature packets (from main controller, address 0x00)
        if(packetType == PacketType::TEMPERATURES) {
            onTemperaturePacketReceived(buffer, isResponse);
            return;
        } else if (packetType == PacketType::OPERATING_STATUS) {
            onOperatingPacketReceived(buffer, isResponse);
            return;
        } else if (packetType == PacketType::SOFT_TARGET_FLOW) {
            onSoftTargetFlowPacketReceived(buffer, isResponse);
            return;
        }

    } else if (_address != ADDRESS_UNKNOWN && address == _address) {
        onDedicatedPacketReceived(buffer); // our slot on the auxiliary channel
        return;
    } else if (address == Address::BROADCAST && direction == Direction::REQUEST
               && packetType >= PacketType::POLL_AUX && packetType <= PacketType::AUX_LAST) {
        // `00 FF 3x`: the master addresses "any auxiliary controller" - the
        // enrollment dialog (`00 FF 30` answered -> master sends `00 FF 31`, ...)
        // and the broadcast enumeration. `00 FF 30` also closes a discovery group.
        if (_address == ADDRESS_UNKNOWN) {
            detectAvailableAddress(buffer); // may reveal our slot on this very frame
        }
        onBroadcastRequest(buffer);
        return;
    } else if (_address == ADDRESS_UNKNOWN) {
        // Address discovery: observe the auxiliary poll channel (`0x30`) until our
        // slot is found - dead once _address is set (packet type test is inside)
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
        _pDatas->setByKey(DataKey::waterPressure, 
                    static_cast<float>( buffer[SoftTargetFlowPacket::WATER_PRESSURE_OFFSET] ) / 10.0f);
       
        _pDatas->setByKey(DataKey::flowrate, 
                    static_cast<float>( uint16FromPosition(buffer, SoftTargetFlowPacket::FLOWRATE_OFFSET)) / 10.0f);


    } else { // Request packet 00 00 13

    }
}

// Packet dedicated to our device (slot _address, once discovered).
// Our own transmissions come back as RESPONSE echoes -> ignored; the requests
// (`00 <_address> 3x`) are answered with the same payloads as the `00 FF 3x`
// broadcast path, so a direct poll (`00 F2 30`) and a direct enumeration
// (`00 F2 31/32/35/...`) are served too.
void DriverDaikin::onDedicatedPacketReceived(const std::vector<uint8_t>& buffer)
{
    if (buffer.size() < P1P2::HEADER_SIZE + 1) {
        return; // malformed frame
    }
    if (buffer[0] == Direction::RESPONSE) {
        return; // our own echo on the bus
    }

    const uint8_t packetType = buffer[2];
    if (packetType < PacketType::POLL_AUX || packetType > PacketType::AUX_LAST) {
        ESP_LOGW(TAG, "Message sent to our device type %d - not registered", packetType);
        return;
    }

    std::vector<uint8_t> payload;
    if (!buildAuxAnswer(packetType, buffer, payload)) {
        return; // type not answered (already logged)
    }
    ESP_LOGD(TAG, "Answering `00 %02X %02X` on slot 0x%02X", _address, packetType, _address);
    sendResponse(packetType, payload);
}

// Discover the first free auxiliary controller slot (Fx) on the bus.
// The master polls the slots it knows with `00 Fx 30` and a device owning a slot
// answers immediately with `40 Fx 30`. It never polls a slot nobody owns, so an
// answer is the only proof that a slot is taken: the auxiliary poll group of a
// master cycle is closed by the `00 FF 30` broadcast frame, and the first slot
// of F0..FE that did not answer during the observed groups is ours.
// One shot: it runs while _address == 0x00 and is never called again after.
void DriverDaikin::detectAvailableAddress(const std::vector<uint8_t>& buffer)
{
    if (_address != ADDRESS_UNKNOWN || buffer.size() < P1P2::HEADER_SIZE) {
        return; // already discovered / malformed frame
    }

    const uint8_t direction  = buffer[0];
    const uint8_t address    = buffer[1]; // slot addressed by the master
    const uint8_t packetType = buffer[2];

    if (packetType != PacketType::POLL_AUX) {
        return; // only the `0x30` frames carry the address handshake
    }
    
    if (address == Address::BROADCAST) {
        // `00 FF 30` broadcast: closes the auxiliary poll group of this cycle
        if (direction == Direction::REQUEST && _polledMask != 0) {
            commitAddress();
        }
        return;
    }
    if (address < Address::AUX_FIRST || address > Address::AUX_LAST) {
        return;
    }

    const uint16_t bit = static_cast<uint16_t>(1U) << (address - Address::AUX_FIRST);

    if (direction == Direction::RESPONSE) { // `40 Fx 30` -> a device owns this slot
        _answeredMask |= bit;
        ESP_LOGV(TAG, "Slot 0x%02X answered - Unavailable", address);
        return;
    }
    if (direction != Direction::REQUEST) {
        return;
    }

    if (_polledMask & bit) {
        // the same slot is polled twice in a row: a new group started without its
        // `00 FF 30` terminator (frame lost) -> close the previous one
        commitAddress();
    }
    _polledMask |= bit;
}

// One auxiliary poll group was observed: the first slot nobody answered is ours
// (a polled-and-silent slot and a never-polled slot are both free).
// The masks accumulate over ADDRESS_DISCOVERY_CYCLES groups so a start in the
// middle of a group cannot miss an answer.
void DriverDaikin::commitAddress()
{
    _polledMask = 0;

    if (++_cyclesSeen < ADDRESS_DISCOVERY_CYCLES) {
        return; // keep accumulating, _answeredMask is preserved
    }

    for (uint8_t slot = Address::AUX_FIRST; slot <= Address::AUX_LAST; slot++) {
        const uint16_t bit = static_cast<uint16_t>(1U) << (slot - Address::AUX_FIRST);
        if ((_answeredMask & bit) == 0) { // nobody answered this slot
            _address = slot;
            ESP_LOGI(TAG, "Available auxiliary address found: 0x%02X (answered mask 0x%04X)",
                     _address, static_cast<unsigned>(_answeredMask));
            return;
        }
    }

    // pathological: every slot answered -> keep listening, never overwrite _address
    ESP_LOGW(TAG, "No free auxiliary address: all slots answered (mask 0x%04X)",
             static_cast<unsigned>(_answeredMask));
    _cyclesSeen   = 0;
    _answeredMask = 0;
}

// `00 FF 3x` broadcast request: the master addresses "any auxiliary controller".
// This is the enrollment dialog - answering `00 FF 30` with our slot makes the
// master continue with `00 FF 31` (identity + date), then the rest of its
// work-list (`32`, `35`, `36`, ...). Payloads mirror the real controllers:
//   0x30: `01 <slot> 00x12`   -> 40 F0 30 01 00..00 EB / 40 F1 30 01 01..00 DD
//   0x31: `00 00 00 01 00 00` + the request date/tick (F1's identity bytes)
//   0x32: 16 x 0x00 (like F1)
//   0x35/36/38/39/3A/3B/3C: all 0xFF, same length as the request (F0 answers
//          "no data" that way); 0x3E echoes its sub-index byte, rest 0xFF
// The answer is expected within ~20 ms (100 ms max) of the request. Silent while
// our slot is still unknown. Runs in the rx task right after the frame is
// decoded: sendBytes() is non-blocking (copy encoder) so it leaves within a few
// ms; our own echo comes back as `address == _address`.
void DriverDaikin::onBroadcastRequest(const std::vector<uint8_t>& buffer)
{
    if (_address == ADDRESS_UNKNOWN || buffer.size() < P1P2::HEADER_SIZE + 1) {
        return; // discovery not finished yet / malformed frame
    }

    const uint8_t packetType = buffer[2];
    std::vector<uint8_t> payload;
    if (!buildAuxAnswer(packetType, buffer, payload)) {
        return; // type not answered (already logged)
    }

    ESP_LOGD(TAG, "Answering `00 FF %02X` broadcast on slot 0x%02X", packetType, _address);
    sendResponse(packetType, payload);
}

// Build the answer payload of an auxiliary controller request (`00 Fx 3x` direct
// or `00 FF 3x` broadcast), mirroring the real controllers on this bus:
//   0x30: `01 <slot> 00x12`   (F0 -> ...EB, F1 -> ...DD, F2 -> ...87)
//   0x31: `00 00 00 01 00 00` + the request date/tick echoed (F1's identity)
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
        case PacketType::POLL_AUX: // 0x30: preset 0x01 + our slot index
            payload.assign(14, 0x00);
            payload[0] = 0x01;
            payload[1] = static_cast<uint8_t>(_address - Address::AUX_FIRST);
            return true;

        case PacketType::UNKNOWN_31: { // 0x31: identity + date/tick echoed from the request
            if (payloadLen < 12) {
                ESP_LOGW(TAG, "0x31 payload too short (%u)", static_cast<unsigned>(payloadLen));
                return false;
            }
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
        case PacketType::OUTDOOR_UNIT_NAME: // 0x35
        case PacketType::INDOOR_UNIT_NAME:  // 0x36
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
void DriverDaikin::sendAcknowledge(uint8_t packetType)
{
    if (_address == ADDRESS_UNKNOWN) {
        ESP_LOGW(TAG, "Cannot acknowledge: auxiliary address not yet discovered");
        return;
    }
    std::vector<uint8_t> res = {Direction::RESPONSE, _address, packetType, 0xFF};
    uint8_t crc = computeCRC( res );
    res.back() = crc;
    ESP_LOGD(TAG, "TX %s", bytesToHex(res).c_str());
    _hbs->sendBytes( res );
}

void DriverDaikin::sendResponse(uint8_t packetType, const std::vector<uint8_t>& datas)
{
    if (_address == ADDRESS_UNKNOWN) {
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
    ESP_LOGD(TAG, "TX %s", bytesToHex(res).c_str());
    _hbs->sendBytes( res );

}


///////////////////// Setters  /////////////////////
// TODEL the implementation should send to the device only 
// feedback on variables is done by the device itself, not by members 
// (no member stores the requested value: it is read back from the bus)

void DriverDaikin::setSetpointTemperature(float temp)
{
    ESP_LOGD(TAG, "Setpoint temperature: %f", temp);
}

void DriverDaikin::setMode(const std::string& mode)
{
    ESP_LOGD(TAG, "Turning Heat Pump Mode to %s", mode.c_str());
}

void DriverDaikin::setDhwSetpointTemperature(float temp)
{
    ESP_LOGD(TAG, "DHW Setpoint temperature: %f", temp);
}

void DriverDaikin::setDhwMode(const std::string& mode)
{
    ESP_LOGD(TAG, "Turning DHW Mode to %s", mode.c_str());
}