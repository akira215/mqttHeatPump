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

#define UART1_NUM           UART_NUM_1


// Driver class used for testing only
class DriverAhd final
{
    static constexpr int    UART1_BAUD_RATE   = 9600;
    static constexpr size_t UART1_BUFFER_SIZE = 512;

    static constexpr uint16_t REG_SLAVE_POINTER = 0x0001;

    //AHD is kind of Modbus Ascii, frame shall be converted to ASCII first
    std::array<char, UART1_BUFFER_SIZE> _data {};  // The raw ASCII data as read on UART
    std::vector<uint8_t> _bytes;  // The frame decoded from ASCII - includes the LRC
    size_t _rxIndex = 0;            // index for the UART read buffer

    // Diagnostics counters (sniffer health check, no functional impact)
    static constexpr uint32_t IDLE_HEARTBEAT   = 100;  // x 50 ms = 5 s without any UART event
    size_t       _bytesRx    = 0;            // raw ASCII bytes read from the UART
    size_t       _framesOk   = 0;            // frames with a valid LRC
    size_t       _lrcErrors  = 0;            // frames rejected by the LRC check
    size_t       _incomplete = 0;            // partial frames dropped after the 50 ms silence
    uint32_t     _idleTicks  = 0;            // 50 ms idle ticks, for the heartbeat log

    uint8_t     _slaveId        = 0;
    uint8_t     _function       = 0;
    uint8_t     _nBytes         = 0;
    uint16_t    _startingAdd    = 0;
    uint16_t    _nRegisters     = 0;
    uint16_t    _writeAdd       = 0;
    uint16_t    _nWrite         = 0;
    TaskHandle_t  _rxTaskHandle = nullptr;
    static QueueHandle_t uart_event_queue;
    
public:
    DriverAhd();
    ~DriverAhd();

    static void uartRxTask(void *pvParameters);

    void start();
    void stop();

    void sentBytes(const std::vector<uint8_t>& bytes);

private:
    void processFrame(const std::vector<uint8_t>& frame);

    bool buildFrame(size_t size);
    void decodeFrame();

    // Helper function to convert a single hex char to its 4-bit numeric value
    static uint8_t hex_to_val(char ch);
    static bool isHex(char ch);
    static char val_to_hex(uint8_t val);
    static uint8_t checkSum(const std::vector<uint8_t>& bytes, size_t count);
    static void printVectorInline(const std::vector<uint8_t>& bytes);
    static void printRawFrame(const char* data, size_t size);


}; //class DriverAdh