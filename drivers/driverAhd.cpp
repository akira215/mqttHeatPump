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

#include <esp_timer.h>

#include "ahd20protocol.h"
#include "driverAhd.h"

#include "freertos/task.h"   // after FreeRTOS.h (pulled in by driverAhd.h)

static const char *TAG = "DriverAhd";
QueueHandle_t DriverAhd::uart_event_queue = nullptr;

DriverAhd::DriverAhd(DeviceDatas* datas) : _pDatas(datas)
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

    // TX ring buffer: the answers are written from the RX task, so a buffered TX
    // keeps uart_write_bytes() from blocking it while the frame is on the wire
    ESP_ERROR_CHECK(uart_driver_install(UART1_NUM, UART1_BUFFER_SIZE, UART1_TX_BUFFER, 
                CONFIG_UART_QUEUE_SIZE ,&DriverAhd::uart_event_queue, 0));
    ESP_ERROR_CHECK(uart_param_config(UART1_NUM, &uart_config));
    ESP_ERROR_CHECK(uart_set_pin(UART1_NUM, CONFIG_UART_TX, CONFIG_UART_RX, 
                        UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    
    // Optional: Tune idle timeout (in symbol lengths) to detect end-of-packet faster
    uart_set_rx_timeout(UART1_NUM, 3);

    ESP_LOGI(TAG, "UART1 initialized at %d baud", UART1_BAUD_RATE);

    ESP_LOGI(TAG, "Emulation: claiming the first free address among 0x%02X / 0x%02X / 0x%02X after %d unanswered probe(s), answer delay %d ms",
             ModbusAddress::CANDIDATE_A, ModbusAddress::CANDIDATE_B, ModbusAddress::CANDIDATE_C,
             CONFIG_AHD20_EMULATE_PROBES, CONFIG_AHD20_EMULATE_DELAY_MS);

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

// Seed the AHD20 values before any frame arrives, so the broker and Home Assistant
// get an initial state at wake up (same idea as DriverDaikin::defaultState())
void DriverAhd::defaultState()
{
    if (_pDatas == nullptr) {
        return;
    }

    _pDatas->setByKey(DataKey::upstairLeavingTemperature, 0.0f);
    _pDatas->setByKey(DataKey::upstairOutdoorTemperature, 0.0f);
    _pDatas->setByKey(DataKey::upstairSourceTemperature,  0.0f);
    _pDatas->setByKey(DataKey::upstairReturnTemperature,  0.0f);
    _pDatas->setByKey(DataKey::upstairRoomTemperature,    0.0f);
    _pDatas->setByKey(DataKey::upstairSetpointTemperature, 0.0f);
    _pDatas->setByKey(DataKey::upstairMode, "off");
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
    
    if (bytesSent < static_cast<int>(toSend.size())) {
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

    // The driver is installed at boot, but this task only starts on the first MQTT
    // connect: the RX ring filled up meanwhile (UART_BUFFER_FULL + interrupts off
    // until it is read). Drop that backlog so we start on the live bus.
    uart_flush_input(UART1_NUM);
    xQueueReset(uart_event_queue);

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
            // an unanswered probe is confirmed by the passage of time
            instance->checkProbeDeadline();
        }
    } // While(1)

    // Should never reach here
    vTaskDelete(NULL);
}

void DriverAhd::processFrame(const std::vector<uint8_t>& frame)
{
    // An unanswered probe is confirmed by the passage of time: check it on every
    // frame so the address claim is always up to date
    checkProbeDeadline();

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

    // Our own transmission echoes back into our RX (single half duplex wire):
    // drop it silently - no log, no frame print, no further processing
    if (isOwnEcho(frame)) {
        return;
    }

    _framesOk++;

    #ifdef CONFIG_PRINT_AHD20_PACKETS
        printVectorInline(frame, "RX ");
    #endif

    emulate(frame);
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

// =============================================================================
// AHD20 emulation: claim a free COM address and let the master push its dataset
// Protocol reference: doc/ahd20Protocol.md (section 4 pointer, 5 dialog, 7 probes)
// =============================================================================

// Static
bool DriverAhd::isPointerQuery(const std::vector<uint8_t>& frame, uint8_t address)
{
    // Master asks the pointer: read 3 registers at 0x0001 = "what shall I do next?"
    return frame.size() == 7 &&
           frame[0] == address &&
           frame[1] == ModbusFunction::READ &&
           uint16from2Bytes(frame, 2) == ModbusRegister::POINTER &&
           uint16from2Bytes(frame, 4) == ModbusRegister::POINTER_COUNT;
}

// Static
bool DriverAhd::isProbe(const std::vector<uint8_t>& frame, uint8_t address)
{
    // 0x80 is polled with the other layout: read 3 registers at 0x1000 (doc section 7)
    if (address == ModbusAddress::CANDIDATE_C) {
        return frame.size() == 7 &&
               frame[0] == address &&
               frame[1] == ModbusFunction::READ &&
               uint16from2Bytes(frame, 2) == ModbusRegister::OTHER_BLOCK &&
               uint16from2Bytes(frame, 4) == ModbusRegister::OTHER_BLOCK_COUNT;
    }
    // 0x0A / 0x14 get the same pointer query as the room unit
    return isPointerQuery(frame, address);
}

bool DriverAhd::isOwnEcho(const std::vector<uint8_t>& frame) const
{
    if (_lastTx.empty() || frame.size() != _lastTx.size()) {
        return false;
    }
    const int64_t ageUs = esp_timer_get_time() - _lastTxTime;
    if (ECHO_WINDOW_US < ageUs) {
        return false;
    }
    return std::equal(frame.begin(), frame.end(), _lastTx.begin());
}

void DriverAhd::sendFrame(const std::vector<uint8_t>& frame)
{
    // sentBytes() appends the LRC itself: keep a copy with it for the log and for
    // the echo check (the frame we read back carries the LRC)
    auto sent = frame;
    sent.push_back(checkSum(frame, frame.size()));

    _lastTx     = sent;
    _lastTxTime = esp_timer_get_time();

    #ifdef CONFIG_PRINT_AHD20_PACKETS
        printVectorInline(sent, "TX ");
    #endif

    sentBytes(frame);
}

void DriverAhd::checkProbeDeadline()
{
    if (_claim != Claim::Observing || _probeDeadline == 0) {
        return;
    }
    if (esp_timer_get_time() < _probeDeadline) {
        return; // a device can still answer
    }
    _probeDeadline = 0;

    if (_allBusy) {
        // the candidate just probed stayed silent: it is free again, try it
        _candIdx    = _probeCand;
        _allBusy    = false;
        _probesSeen = 0;
        ESP_LOGI(TAG, "Address 0x%02X did not answer its probe - trying it again",
                 ModbusAddress::CANDIDATES[_candIdx]);
    }

    ++_probesSeen;

    const uint8_t candidate = ModbusAddress::CANDIDATES[_candIdx];
    if (_probesSeen >= CONFIG_AHD20_EMULATE_PROBES) {
        _claim     = Claim::Claimed;
        _myAddress = candidate;
        ESP_LOGI(TAG, "No device answered %u probe(s) to 0x%02X: this address is ours.",
                 static_cast<unsigned>(_probesSeen), candidate);
    } else {
        ESP_LOGI(TAG, "Probe to 0x%02X unanswered (%u/%d)", candidate,
                 static_cast<unsigned>(_probesSeen), CONFIG_AHD20_EMULATE_PROBES);
    }
}

void DriverAhd::emulate(const std::vector<uint8_t>& frame)
{
    if (_claim == Claim::Claimed) {
        if (frame[0] == _myAddress) {
            onFrameForMe(frame);
        }
        return;
    }

    // Which candidate address is this frame about? Others are none of our business
    const uint8_t addr = frame[0];
    int idx = -1;
    for (size_t i = 0; i < ModbusAddress::CANDIDATE_COUNT; ++i) {
        if (ModbusAddress::CANDIDATES[i] == addr) {
            idx = static_cast<int>(i);
            break;
        }
    }
    if (idx < 0) {
        return;
    }
    const uint8_t candIdx = static_cast<uint8_t>(idx);

    if (isProbe(frame, addr)) {
        // A master query: open the window in which a device could still answer
        // (the RCD20 answers in 20-40 ms)
        if (!_allBusy && (candIdx != _candIdx)) {
            return; // not the candidate this driver is trying right now
        }
        if (_allBusy) {
            ESP_LOGE(TAG, "All candidate addresses are already used by other devices "
                          "(0x%02X, 0x%02X, 0x%02X) - probe to 0x%02X",
                     ModbusAddress::CANDIDATE_A, ModbusAddress::CANDIDATE_B,
                     ModbusAddress::CANDIDATE_C, addr);
        }
        const int64_t now = esp_timer_get_time();
        if (_lastProbeTime != 0) {
            ESP_LOGI(TAG, "Probe to 0x%02X seen (%ld ms since the previous probe) - watching for an answer",
                     addr, static_cast<long>((now - _lastProbeTime) / 1000));
        } else {
            ESP_LOGI(TAG, "Probe to 0x%02X seen - watching for an answer", addr);
        }
        _lastProbeTime = now;
        _probeCand     = candIdx;
        _probeDeadline = now + PROBE_WINDOW_US;
        return;
    }

    // Anything else from that address = another device answered it
    if ((_probeDeadline == 0) || (candIdx != _probeCand)) {
        return; // not an answer to a probe this driver is timing
    }
    _probeDeadline = 0;

    if (_allBusy) {
        return; // already reported on the probe itself
    }
    if ((static_cast<size_t>(_candIdx) + 1) < ModbusAddress::CANDIDATE_COUNT) {
        ++_candIdx;
        _probesSeen = 0;
        ESP_LOGW(TAG, "Address 0x%02X is answered by another device - trying 0x%02X",
                 addr, ModbusAddress::CANDIDATES[_candIdx]);
    } else {
        _allBusy = true;
        ESP_LOGE(TAG, "All candidate addresses are already used by other devices "
                      "(0x%02X, 0x%02X, 0x%02X) - no address can be claimed",
                 ModbusAddress::CANDIDATE_A, ModbusAddress::CANDIDATE_B, ModbusAddress::CANDIDATE_C);
    }
}

void DriverAhd::onFrameForMe(const std::vector<uint8_t>& frame)
{
    const uint8_t address = frame[0];

    // 0x80 is polled with the other layout: the master reads 3 registers at 0x1000. The
    // meaning of those registers is unknown, answer three zero registers and say so
    if (address == ModbusAddress::CANDIDATE_C) {
        if (isProbe(frame, address)) {
            vTaskDelay(pdMS_TO_TICKS(CONFIG_AHD20_EMULATE_DELAY_MS));
            sendFrame(std::vector<uint8_t>{ address, ModbusFunction::READ, 0x06,
                                            0x00, 0x00, 0x00, 0x00, 0x00, 0x00 });
            ESP_LOGW(TAG, "0x80: answered the 3 registers @0x%04X read with zeros (content unknown)",
                     ModbusRegister::OTHER_BLOCK);
        }
        return;
    }

    // The master asks the pointer: announce the 0x00C8 write, i.e. "write your 30
    // register display dataset to me". We never announce a read: we have no data to
    // publish on this bus (no room temperature sensor).
    if (isPointerQuery(frame, address)) {
        vTaskDelay(pdMS_TO_TICKS(CONFIG_AHD20_EMULATE_DELAY_MS));
        // pointer answer = 3 registers: [next function][next address][next count].
        // The function is a 16 bit word too: 0x0010 = master writes the block to us
        sendFrame(std::vector<uint8_t>{
            address, ModbusFunction::READ, 0x06,
            0x00, ModbusFunction::WRITE,
            static_cast<uint8_t>(ModbusRegister::DISPLAY >> 8),
            static_cast<uint8_t>(ModbusRegister::DISPLAY & 0xFF),
            static_cast<uint8_t>(ModbusRegister::DISPLAY_COUNT >> 8),
            static_cast<uint8_t>(ModbusRegister::DISPLAY_COUNT & 0xFF) });
        return;
    }

    // The master writes the display block: store it and acknowledge it exactly like
    // the RCD20 does, i.e. echo the 6 header bytes (section 3)
    if (frame[1] == ModbusFunction::WRITE) {
        const uint16_t start = uint16from2Bytes(frame, 2);
        const uint16_t count = uint16from2Bytes(frame, 4);
        if (frame.size() == 68 && start == ModbusRegister::DISPLAY &&
            count == ModbusRegister::DISPLAY_COUNT &&
            frame[6] == ModbusRegister::DISPLAY_COUNT * 2) {

            for (size_t i = 0; i < _display.size(); ++i) {
                _display[i] = uint16from2Bytes(frame, 7 + (2 * i));
            }

            vTaskDelay(pdMS_TO_TICKS(CONFIG_AHD20_EMULATE_DELAY_MS));
            sendFrame(std::vector<uint8_t>{
                address, ModbusFunction::WRITE,
                static_cast<uint8_t>(ModbusRegister::DISPLAY >> 8),
                static_cast<uint8_t>(ModbusRegister::DISPLAY & 0xFF),
                static_cast<uint8_t>(ModbusRegister::DISPLAY_COUNT >> 8),
                static_cast<uint8_t>(ModbusRegister::DISPLAY_COUNT & 0xFF) });

            onMasterWrite(frame);
            return;
        }
        ESP_LOGW(TAG, "Unexpected write from the master (%zu bytes, start 0x%04X, count %u) - not acknowledged",
                 frame.size(), start, count);
        return;
    }

    ESP_LOGW(TAG, "Unsupported request from the master (function 0x%02X, %zu bytes) - ignored",
             frame[1], frame.size());
}

// Called for every 0x10 (write) frame the master sends to our address: the payload is
// the 30-register display dataset (doc/ahd20Protocol.md section 6)
void DriverAhd::onMasterWrite(const std::vector<uint8_t>& frame)
{
    if (frame.size() < (7 + (2 * DisplayBlock::SIZE) + 1)) {
        ESP_LOGW(TAG, "Master write: frame too short (%zu bytes)", frame.size());
        return;
    }

    // Operating mode 0x00CF (high byte): in the static part of the block, present in every write
    const uint8_t mode = static_cast<uint8_t>(registerFromFrame(frame, DisplayBlock::MODE) >> 8);
    const char* modeName = nullptr;
    switch (mode) {
        case DisplayBlock::MODE_SCHEDULED:       modeName = "automatic day/night"; break;
        case DisplayBlock::MODE_REQUESTED_DAY:   modeName = "day";                 break;
        case DisplayBlock::MODE_REQUESTED_NIGHT: modeName = "night";               break;
        case DisplayBlock::MODE_OFF:             modeName = "off";                 break;
        default: break; // unknown mode, nothing published
    }
    if ((modeName != nullptr) && (_pDatas != nullptr)) {
        _pDatas->setByKey(DataKey::upstairMode, modeName);
    }

    // register 0x00DC of the block = [flags][slot]: the slot the master refreshes now
    const uint16_t selector = registerFromFrame(frame, DisplayBlock::SLOT_SEL);
    const uint8_t  slot     = static_cast<uint8_t>(selector & 0xFF);

    switch (slot) {
        case DisplayBlock::SLOT_T1:
            publishSlotValue(frame, DisplayBlock::MEASURED, DataKey::upstairLeavingTemperature, "T1", selector, slot);
            break;
        case DisplayBlock::SLOT_T2:
            publishSlotValue(frame, DisplayBlock::MEASURED, DataKey::upstairOutdoorTemperature, "T2", selector, slot);
            break;
        case DisplayBlock::SLOT_T3:
            publishSlotValue(frame, DisplayBlock::MEASURED, DataKey::upstairSourceTemperature, "T3", selector, slot);
            break;
        case DisplayBlock::SLOT_T4:
            publishSlotValue(frame, DisplayBlock::MEASURED, DataKey::upstairReturnTemperature, "T4", selector, slot);
            break;
        case DisplayBlock::SLOT_TR:
            publishSlotValue(frame, DisplayBlock::MEASURED, DataKey::upstairRoomTemperature, "TR", selector, slot);
            // 0x00DE of the TR slot = requested room temperature in force (day / night / eco / frost)
            publishSlotValue(frame, DisplayBlock::REQUESTED, DataKey::upstairSetpointTemperature, "TR setback", selector, slot);
            break;
        default:
            ESP_LOGI(TAG, "Master write 0x00DC=0x%04X: slot 0x%02X (unused)", selector, slot);
            break;
    }
}

// Decode one register of the slot the master is refreshing and push it into the data model.
// Usually 0x00DD (measured) or 0x00DE (requested / calculated). The -50.00 "not connected"
// sentinel is never published.
void DriverAhd::publishSlotValue(const std::vector<uint8_t>& frame, uint16_t reg, DataKey key,
                                 const char* name, uint16_t selector, uint8_t slot)
{
    const int16_t value = static_cast<int16_t>(registerFromFrame(frame, reg));

    if ((value != DisplayBlock::NOT_CONNECTED) && (_pDatas != nullptr)) {
        _pDatas->setByKey(key, static_cast<float>(value) / 100.0f);
    }

    ESP_LOGI(TAG, "Master write 0x00DC=0x%04X: slot 0x%02X = %s (%04X) %d (0.01 degC)",
             selector, slot, name, reg, value);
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
void DriverAhd::printVectorInline(const std::vector<uint8_t>& bytes, const char* prefix) {
    static constexpr char HEX_DIGITS[] = "0123456789ABCDEF";
    static constexpr size_t LINE_SIZE = 260; // "DD " per byte + header + prefix + margin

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

    int hdr = snprintf(line, sizeof(line), "%04d-%02d-%02d %02d:%02d:%02d | %s",
                        timeinfo.tm_year + 1900,
                        timeinfo.tm_mon + 1,
                        timeinfo.tm_mday,
                        timeinfo.tm_hour,
                        timeinfo.tm_min,
                        timeinfo.tm_sec,
                        prefix ? prefix : "");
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