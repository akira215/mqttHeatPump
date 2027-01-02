/*
  diverAhd
  Repository: https://github.com/akira215/esp-ash-components
  License: GNU GENERAL PUBLIC LICENSE Version 3, 29 June 2007
  Author: Akira Shimahara

  This class decode the SELTRON AHD20 message on ASCII modbus com

*/

#pragma once

#include "driver/uart.h"
#include "driver/gpio.h"
#include <array>
#include <vector>
#include <string>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#include "ahd20protocol.h"
#include "deviceDatas.h"

#define UART1_NUM           UART_NUM_1


// SELTRON AHD20 bus driver. On this bus the AHD20 is the Modbus master and the RCD20
// room unit is the slave 0x03: this driver listens to that dialog AND emulates an extra
// slave: it claims the first free address of the master's poll list (0x0A, then 0x14,
// then 0x80) and lets the master write its 0x00C8 dataset to us.
// Protocol reference: doc/ahd20Protocol.md
class DriverAhd final
{
    static constexpr int    UART1_BAUD_RATE   = 9600;
    static constexpr size_t UART1_BUFFER_SIZE = 512;
    static constexpr size_t UART1_TX_BUFFER   = 256;   // 0 = blocking uart_write_bytes()

    // Emulation timing: the RCD20 answers a request in 20-40 ms
    static constexpr int64_t PROBE_WINDOW_US    = 500000; // an answer can still come until then
    static constexpr int64_t ECHO_WINDOW_US     = 500000; // our own TX echoes back into our RX

    //AHD is kind of Modbus Ascii, frame shall be converted to ASCII first
    std::array<char, UART1_BUFFER_SIZE> _data {};  // The raw ASCII data as read on UART
    std::vector<uint8_t> _bytes;  // The frame decoded from ASCII - includes the LRC
    size_t _rxIndex = 0;            // index for the UART read buffer

    // Diagnostics counters (sniffer health check, no functional impact)
    size_t       _bytesRx    = 0;            // raw ASCII bytes read from the UART
    size_t       _framesOk   = 0;            // frames with a valid LRC
    size_t       _lrcErrors  = 0;            // frames rejected by the LRC check
    size_t       _incomplete = 0;            // partial frames dropped after the 50 ms silence

    TaskHandle_t  _rxTaskHandle = nullptr;
    static QueueHandle_t uart_event_queue;

    // --- address claim ---
    enum class Claim : uint8_t {
        Observing,  // looking for a free candidate address (0x0A, then 0x14, then 0x80)
        Claimed     // the address is ours: we answer the master's pointer query
    };
    Claim        _claim         = Claim::Observing;
    uint8_t      _candIdx       = 0;         // candidate being tried: 0 = 0x0A, 1 = 0x14, 2 = 0x80
    uint8_t      _probeCand     = 0;         // candidate the open answer window belongs to
    uint8_t      _myAddress     = 0;         // our address, valid once _claim == Claimed
    bool         _allBusy       = false;     // the 3 candidates are answered by other devices
    uint8_t      _probesSeen    = 0;         // probes counted as unanswered
    int64_t      _probeDeadline = 0;         // esp_timer time when the last probe is confirmed unanswered
    int64_t      _lastProbeTime = 0;         // esp_timer time of the previous probe (cadence log)

    // --- transmission ---
    std::vector<uint8_t> _lastTx;           // our last frame incl. LRC (it echoes back into RX)
    int64_t      _lastTxTime    = 0;

    // --- the 0x00C8 block the master writes to us ---
    std::array<uint16_t, DisplayBlock::SIZE> _display {};

    DeviceDatas*    _pDatas = nullptr;      // application data model (shared, mutex protected)

public:
    DriverAhd(DeviceDatas* datas);
    ~DriverAhd();

    static void uartRxTask(void *pvParameters);

    void start();
    void stop();

    void defaultState();

    void sentBytes(const std::vector<uint8_t>& bytes);

private:
    void processFrame(const std::vector<uint8_t>& frame);

    bool buildFrame(size_t size);

    // --- emulation: claim a free COM address, let the master push its dataset ---
    void emulate(const std::vector<uint8_t>& frame);
    void checkProbeDeadline();
    void onFrameForMe(const std::vector<uint8_t>& frame);
    void onMasterWrite(const std::vector<uint8_t>& frame);
    void publishSlotValue(const std::vector<uint8_t>& frame, uint16_t reg, DataKey key, const char* name,
                          uint16_t selector, uint8_t slot);
    void sendFrame(const std::vector<uint8_t>& frame);
    bool isOwnEcho(const std::vector<uint8_t>& frame) const;
    static bool isPointerQuery(const std::vector<uint8_t>& frame, uint8_t address);
    static bool isProbe(const std::vector<uint8_t>& frame, uint8_t address);

    // Helper function to convert a single hex char to its 4-bit numeric value
    static uint8_t hex_to_val(char ch);
    static bool isHex(char ch);
    static char val_to_hex(uint8_t val);
    static uint8_t checkSum(const std::vector<uint8_t>& bytes, size_t count);
    static void printVectorInline(const std::vector<uint8_t>& bytes, const char* prefix = "");
    static void printRawFrame(const char* data, size_t size);


}; //class DriverAdh
