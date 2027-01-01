/*
  diverAhd
  Repository: https://github.com/akira215/esp-ash-components
  License: GNU GENERAL PUBLIC LICENSE Version 3, 29 June 2007
  Author: Akira Shimahara

  This class decode the SELTRON AHD20 message on ASCII modbus com

*/

#include <esp_log.h>
#include <algorithm> // Required for std::min
#include <cstdio>    // Required for printf / snprintf
#include <numeric> // Required for std::accumulate
#include <cmath>
#include <cstring>

#include <time.h>
#include <sys/time.h>

#include "ahd20protocol.h"
#include "driverAhd.h"

static const char *TAG = "DriverAhd";
QueueHandle_t DriverAhd::uart_event_queue = nullptr;

DriverAhd::DriverAhd()
{
    _bytes.reserve(UART1_BUFFER_SIZE/2);

    uart_config_t uart_config = {};
    uart_config.baud_rate = UART1_BAUD_RATE;
    uart_config.data_bits = UART_DATA_8_BITS;
    uart_config.parity = UART_PARITY_DISABLE;
    uart_config.stop_bits = UART_STOP_BITS_1;
    uart_config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uart_config.rx_flow_ctrl_thresh = 122;
    uart_config.source_clk = UART_SCLK_DEFAULT;  // Use APB clock for ESP32-C6

    ESP_ERROR_CHECK(uart_driver_install(UART1_NUM, UART1_BUFFER_SIZE, 0, 
                CONFIG_UART_QUEUE_SIZE ,&DriverAhd::uart_event_queue, 0));
    ESP_ERROR_CHECK(uart_param_config(UART1_NUM, &uart_config));
    ESP_ERROR_CHECK(uart_set_pin(UART1_NUM, CONFIG_UART_TX, CONFIG_UART_RX, 
                        UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    
    // Optional: Tune idle timeout (in symbol lengths) to detect end-of-packet faster
    uart_set_rx_timeout(UART1_NUM, 3);

    ESP_LOGI(TAG, "UART1 initialized at %d baud", UART1_BAUD_RATE);

    //Reserve to avoid heap allocation
    //_registerMap.reserve(REGISTER_MAP_SIZE);

}

DriverAhd::~DriverAhd()
{

}

void DriverAhd::start()
{
    xTaskCreate(DriverAhd::uartRxTask, "DriverAhd_Task", 3072, this, 5, &_rxTaskHandle);

    // No terminal clear here: the ANSI escape was wiping the boot log (including
    // the UART init lines) right after the RX task had been preempted in.
}

void DriverAhd::stop()
{
    // Delete the task using its handle
    if (_rxTaskHandle != nullptr) {
        vTaskDelete(_rxTaskHandle);
        _rxTaskHandle = nullptr; // Prevent using an invalid handle
    }

    ESP_LOGI(TAG, "Rx stopped");
}

void DriverAhd::sentBytes(const std::vector<uint8_t>& bytes) 
{
    uint8_t chk = checkSum(bytes, bytes.size());
    std::vector<char> toSend;
    toSend.reserve(1 + (bytes.size() * 2) + 4); // 1 start byte 2 checksum 2 stops
    
    toSend.push_back(ModbusASCII::START_BYTE);

    for (uint8_t byte : bytes) {

        char high_char = val_to_hex(byte >> 4);   // Upper 4 bits
        char low_char  = val_to_hex(byte & 0x0F); // Lower 4 bits

        toSend.push_back(high_char);
        toSend.push_back(low_char);
    }

    char high_chk = val_to_hex(chk >> 4);   // Upper 4 bits
    char low_chk  = val_to_hex(chk & 0x0F); // Lower 4 bits

    toSend.push_back(high_chk);
    toSend.push_back(low_chk);

    toSend.push_back(ModbusASCII::STOP_BYTE2);
    toSend.push_back(ModbusASCII::STOP_BYTE1);

    //printRawFrame(toSend, toSend.size());


    int bytesSent = uart_write_bytes(UART1_NUM, toSend.data(), toSend.size());
    
    if (bytesSent < toSend.size()) {
        ESP_LOGE(TAG, "UART TX error");
    } else {
        ESP_LOGV(TAG, "Sent line packet: %d raw bytes", bytesSent);
    }
    
}


//Static
void DriverAhd::uartRxTask(void *pvParameters)
{
    DriverAhd* instance = static_cast<DriverAhd*>(pvParameters);

    ESP_LOGI(TAG, "UART1 RX Task started. Listening on GPIO %d... (idle RX level %d)",
                CONFIG_UART_RX, gpio_get_level(static_cast<gpio_num_t>(CONFIG_UART_RX)));

    uart_event_t event;

    while (1) {
        
        // Sleep completely (0% CPU) until the UART hardware sends an event
        if (xQueueReceive(uart_event_queue, (void *)&event,  pdMS_TO_TICKS(50))) {
            
            switch (event.type) {
                case UART_DATA:
                {
                    size_t remaining = event.size;  // Hardware RX FIFO buffer is 128 bytes (triggering at 120 bytes)
                                                    // Our frame are greater, so we need to accumulate
                    char *const buf = instance->_data.data();

                    while (remaining > 0) {
                        // 1. Check how much room is left in _data
                        size_t availableSpace = instance->_data.size() - instance->_rxIndex;
                        if (availableSpace == 0) {
                            ESP_LOGW(TAG, "Frame overflow (%zu bytes). Resetting.", instance->_rxIndex);
                            instance->_rxIndex = 0;
                            availableSpace = instance->_data.size();
                        }

                        // 2. Read directly into _data at the current offset (bounded wait: the
                        //    event.size bytes are already in the driver ring buffer, and a short
                        //    count must never block this task for ever)
                        size_t toRead = std::min(remaining, availableSpace);
                        int len = uart_read_bytes(UART1_NUM, buf + instance->_rxIndex, toRead,
                                                    pdMS_TO_TICKS(20));

                        if (len <= 0) {
                            break;
                        }

                        remaining -= len;
                        size_t startScan = instance->_rxIndex;
                        instance->_rxIndex += len;

                        // Diagnostics counter (used by the heartbeat log)
                        instance->_bytesRx += static_cast<size_t>(len);

                        // 3. Scan the newly added bytes for START_BYTE and STOP_BYTEs
                        size_t i = startScan;
                        while (i < instance->_rxIndex) {
                            // Case A: We haven't found START_BYTE yet
                            if (buf[0] != ModbusASCII::START_BYTE) {
                                if (buf[i] == ModbusASCII::START_BYTE) {
                                    // Shift everything from START_BYTE onward to index 0
                                    size_t validLen = instance->_rxIndex - i;
                                    std::memmove(buf, buf + i, validLen);
                                    instance->_rxIndex = validLen;
                                    i = 1; // Continue scanning right after START_BYTE
                                } else {
                                    i++;
                                }
                                continue;
                            }

                            // Case B: We have START_BYTE at index 0; check if 'i' completes the 2 stop bytes
                            if (i >= 2 &&
                                buf[i - 1] == ModbusASCII::STOP_BYTE2 &&
                                buf[i] == ModbusASCII::STOP_BYTE1) {

                                size_t frameLen = i + 1;
                                ESP_LOGV(TAG, "Complete frame received (%zu bytes)", frameLen);
                                // ASCII -> bytes into _bytes (LRC included), then check/serve it
                                if (instance->buildFrame(frameLen)) {
                                    instance->processFrame(instance->_bytes);
                                } else {
                                    ESP_LOGW(TAG, "Non hex character in a frame (%zu chars) - ignored", frameLen);
                                    instance->_incomplete++;
                                }

                                // If extra bytes from the NEXT frame arrived in the same read, shift them to index 0
                                size_t leftover = instance->_rxIndex - frameLen;
                                if (leftover > 0) {
                                    std::memmove(buf, buf + frameLen, leftover);
                                }
                                instance->_rxIndex = leftover;
                                i = 0; // Restart scan on the shifted leftover bytes
                            } else {
                                i++;
                            }
                        }

                        // If the entire buffer had no START_BYTE at all, discard it so _rxIndex stays 0
                        if (instance->_rxIndex > 0 && buf[0] != ModbusASCII::START_BYTE) {
                            instance->_rxIndex = 0;
                        }
                    }
                    break;
                }
                case UART_FIFO_OVF:
                case UART_BUFFER_FULL:
                    // Hardware or ring buffer overflowed: flush to recover cleanly
                    ESP_LOGW(TAG, "UART Overflow! Flushing input.");
                    uart_flush_input(UART1_NUM);
                    xQueueReset(uart_event_queue);
                    break;

                case UART_BREAK:
                case UART_DATA_BREAK:
                case UART_FRAME_ERR:
                case UART_PARITY_ERR:
                    ESP_LOGW(TAG, "UART Frame/Parity Error");
                    break;

                case UART_PATTERN_DET:
                case UART_WAKEUP:
                case UART_EVENT_MAX:
                default:
                    break;
            }
        } else { // 50ms of silence on the UART line: discard any incomplete frame
            if (instance->_rxIndex > 0) {
                ESP_LOGW(TAG, "UART RX timeout: discarding incomplete frame (%zu bytes)", instance->_rxIndex);
                instance->_incomplete++;
                instance->_rxIndex = 0;
            }

            // Heartbeat: proves the task is alive and tells whether anything reaches
            // the UART at all (bytesRx stays 0 => no traffic, or a wrong RX level)
            if (++instance->_idleTicks >= IDLE_HEARTBEAT) {
                instance->_idleTicks = 0;
                ESP_LOGI(TAG, "RX idle: %zu bytes, %zu frames, %zu LRC errors, %zu incomplete, RX level %d",
                            instance->_bytesRx, instance->_framesOk, instance->_lrcErrors,
                            instance->_incomplete,
                            gpio_get_level(static_cast<gpio_num_t>(CONFIG_UART_RX)));
            }
        }
    } // While(1)

    // Should never reach here
    vTaskDelete(NULL);
}

void DriverAhd::processFrame(const std::vector<uint8_t>& frame)
{
    // frame = every ASCII interpreted byte of the frame, LRC included
    if (frame.size() < 2) { // need at least the slave address + the LRC
        ESP_LOGW(TAG, "Frame too short (%zu bytes) - ignored", frame.size());
        _incomplete++;
        return;
    }

    if (checkSum(frame, frame.size() - 1) != frame.back()) {
        ESP_LOGW(TAG, "Checksum error in a frame");
        _lrcErrors++;
        return;
    }

    _framesOk++;

    #ifdef CONFIG_PRINT_AHD20_PACKETS
        printVectorInline(frame); // includes the LRC
    #endif
    //sentBytes(frame); // to debug sendBytes
    //decodeFrame(frame); // decodeFrame() uses frame[0 .. size-2], the last byte is the LRC

}

bool DriverAhd::buildFrame(size_t size)
{
    // Frame layout in _data: ':' + 2 ASCII hex chars per byte + CR LF
    // -> (size - 3) / 2 bytes, LRC included
    if (size < 5) {
        _bytes.clear();
        return false;
    }
    const size_t nBytes = (size - 3) / 2;
    _bytes.resize(nBytes);

    for (size_t i = 0; i < nBytes; ++i) {
        const char hi = _data[1 + 2 * i];
        const char lo = _data[2 + 2 * i];
        if (!isHex(hi) || !isHex(lo)) {
            _bytes.clear();
            return false;
        }
        _bytes[i] = static_cast<uint8_t>((hex_to_val(hi) << 4) | hex_to_val(lo));
    }
    return true;
}

void DriverAhd::decodeFrame()
{
    _slaveId    = _bytes[0];  //First Byte is slave address
    _function   = _bytes[1];  //Modbus function

    if (_function == ModbusFunction::READ) {// function read register
        if (_bytes.size() == 7) { // Master query
            _startingAdd = uint16from2Bytes(_bytes, 2);
            _nRegisters = uint16from2Bytes(_bytes, 4);
        } else { // Slave Response
            if (_startingAdd == REG_SLAVE_POINTER) { // Master query slave what to do next
                // Here slave answer 3 words : function - start - num of reg
                if (_bytes[4] == ModbusFunction::WRITE) {  // Capture when slave ask a write
                    _writeAdd = uint16from2Bytes(_bytes, 5);
                    _nWrite = uint16from2Bytes(_bytes, 7);
                }
            } else { // Slave response data
                _nBytes = _bytes[2];
                if (_nBytes != (_bytes.size() - 4))
                    ESP_LOGW(TAG, "Slave Answer read - size not equal to nb Bytes");
                else {
                    for (uint8_t i = 0; i < _nBytes / 2; ++i) {
                        //uint16_t value = (static_cast<uint16_t>(_bytes[3+i*2]) << 8) | _bytes[4+i*2];
                        uint16_t value = uint16from2Bytes(_bytes, 3+i*2);

                        //_registerMap.lock();
                        //RegisterMap::register_t* reg = _registerMap.getItem(_startingAdd + i);
                        //if (reg == nullptr) {
                        //    _registerMap[_startingAdd + i].value = value;
                        //    _registerMap[_startingAdd + i].updated = true;

                        //} else {
                        //    if (reg->value == value)
                        //        reg->updated = false;
                        //    else {
                        //        reg->updated = true;
                        //        reg->value = value;
                        //    }
                        //}
                        //_registerMap.unlock();

                    }
                }
            }
            _nRegisters = 0;
            _startingAdd = 0;
        }
    } else if (_function ==  ModbusFunction::WRITE) { // function write register
        if (_bytes.size() == 7) { // Slave Response
        
        } else { // Master query
            uint16_t start = uint16from2Bytes(_bytes, 2);
            //uint16_t n = (static_cast<uint16_t>(_bytes[4]) << 8) | _bytes[5];
            _nBytes = _bytes[6];

            if (_nBytes != (_bytes.size() - 8))
                ESP_LOGW(TAG,"Master Write - size not equal to nb Bytes      ");
            else {
                 for (uint8_t i = 0; i < _nBytes / 2; ++i) {
                    //uint16_t value = (static_cast<uint16_t>(_bytes[7+i*2]) << 8) | _bytes[8+i*2];
                    uint16_t value = uint16from2Bytes(_bytes, 7+i*2);
                    
                    //_registerMap.lock();
                    //RegisterMap::register_t* reg = _registerMap.getItem(start + i);
                    //if (reg == nullptr) {
                    //   _registerMap[start + i].value = value;
                    //    _registerMap[start + i].updated = true;

                    //} else {
                    //    if (reg->value == value)
                    //        reg->updated = false;
                    //    else {
                    //        reg->updated = true;
                    //        reg->value = value;
                    //    }
                    //}
                    //_registerMap.unlock();
                }
            }

        }
    }

}

// Static
uint8_t DriverAhd::hex_to_val(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return 0;
}

// Static
bool DriverAhd::isHex(char ch) {
    return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'F') || (ch >= 'a' && ch <= 'f');
}

//Static
char DriverAhd::val_to_hex(uint8_t val) {
    // Mask to 4 bits (0-15) for safety
    val &= 0x0F; 
    if (val < 10) return '0' + val;
    return 'A' + (val - 10); // Change 'A' to 'a' if you need lowercase hex
}


// Static
uint8_t DriverAhd::checkSum(const std::vector<uint8_t>& bytes, size_t count)
{
    if (count > bytes.size()) {
        count = bytes.size();
    }
    uint32_t sum = 0;
    if (count > 0) {
        sum = std::accumulate(bytes.begin(), bytes.begin() + count, 0u);
    }
    return (uint8_t)((-sum) & 0xFF);

}

// Static
void DriverAhd::printVectorInline(const std::vector<uint8_t>& bytes) {
    static constexpr char HEX_DIGITS[] = "0123456789ABCDEF";
    static constexpr size_t LINE_SIZE = 240; // "DD " per byte + header + margin

    time_t       now;
    struct tm    timeinfo;
    // Get the current system time (seconds since epoch)
    time(&now);
    // Convert time_t to a local tm structure
    localtime_r(&now, &timeinfo);

    // Build the whole line and print it in one go: one printf()/write() per frame
    // instead of one per byte (the console write is the expensive part)
    char   line[LINE_SIZE];
    size_t len = 0;

    int hdr = snprintf(line, sizeof(line), "%04d-%02d-%02d %02d:%02d:%02d | ",
                        timeinfo.tm_year + 1900,
                        timeinfo.tm_mon + 1,
                        timeinfo.tm_mday,
                        timeinfo.tm_hour,
                        timeinfo.tm_min,
                        timeinfo.tm_sec);
    if (hdr > 0 && static_cast<size_t>(hdr) < sizeof(line)) {
        len = static_cast<size_t>(hdr);
    }

    for (uint8_t byte : bytes) {
        if (len + 4 > sizeof(line)) {          // flush a full chunk
            line[len] = '\0';
            printf("%s", line);
            len = 0;
        }
        line[len++] = HEX_DIGITS[byte >> 4];
        line[len++] = HEX_DIGITS[byte & 0x0F];
        line[len++] = ' ';
    }

    if (len + 2 > sizeof(line)) {
        len = sizeof(line) - 2;
    }
    line[len++] = '\n';
    line[len] = '\0';
    printf("%s", line);
}

// Static
void DriverAhd::printRawFrame(const char* data, size_t size)
{
    //AHD is kind of Modbus Ascii, frame shall be converted to ASCII first
    ESP_LOGI(TAG, "Frame Converted to ASCII (%zu bytes):", size);
    ESP_LOG_BUFFER_HEX(TAG, data, size );
    //ESP_LOG_BUFFER_CHAR(TAG, data, size );
}