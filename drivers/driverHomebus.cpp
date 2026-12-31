/*
  diverHomebus
  Repository: https://github.com/akira215/esp-ash-components
  License: GNU GENERAL PUBLIC LICENSE Version 3, 29 June 2007
  Author: Akira Shimahara
  
  This class decode Homebus data using RMT. Needs to configure 3 pins:
   - CONFIG_HBS_TX
   - CONFIG_HBS_RX
   - CONFIG_HBS_RST
  Application need to register a callback that using registerCallback(&Main::callback, this)
  The callback signature should be void (const std::vector<uint8_t>&)
  Bytes are send using sendBytes(const std::vector<uint8_t>&)
*/

#include <esp_log.h>

#include "driver/rmt_encoder.h"
#include "DriverHomebus.h"

static const char *TAG = "DriverHomebus";
std::function<void(const std::vector<uint8_t>&)> DriverHomebus::_callback = nullptr;



// Static ISR handler
bool IRAM_ATTR DriverHomebus::rxRmtIsr(rmt_channel_handle_t channel,
                                                const rmt_rx_done_event_data_t *edata,
                                                void *user_data)
{
    DriverHomebus* instance = (DriverHomebus*)user_data;
    BaseType_t woken = pdFALSE;
    //ESP_LOGV(TAG, "Interrupt");

    if (edata->num_symbols > 0) {
        if (edata->num_symbols <= instance->_rxBufferSize) {
            // Hand the completed buffer over to the rx task
            RxFrame done{ edata->received_symbols, edata->num_symbols };
            if (xQueueSendFromISR(instance->_rxDoneQueue, &done, &woken) != pdTRUE) {
                // Ready queue full: the rx task is behind, this frame is lost
                instance->_rxOverflowCount.fetch_add(1, std::memory_order_relaxed);
            }
        } else {
            instance->_rxOverflowCount.fetch_add(1, std::memory_order_relaxed);
        }
    }

    // Immediately restart reception on a free buffer (ISR-safe in ESP-IDF 5.x/6.x)
    RxFrame next{};
    if (xQueueReceiveFromISR(instance->_rxFreeQueue, &next, &woken) == pdTRUE) {
        rmt_receive(instance->_rx, next.symbols,
                    instance->_rxBufferSize * sizeof(rmt_symbol_word_t), &instance->_rxCfg);
        instance->_rxArmed.store(true, std::memory_order_release);
    } else {
        // No free buffer: reception stays stopped, the rx task will re-arm it
        instance->_rxArmed.store(false, std::memory_order_release);
        instance->_rxOverflowCount.fetch_add(1, std::memory_order_relaxed);
    }

    return woken == pdTRUE;  // Tell the driver to yield to the rx task
}

DriverHomebus::DriverHomebus()
{
    
    // Allocate RX buffers
    for (size_t i = 0; i < RX_BUFFER_COUNT; i++) {
        _rxBuffers[i] = (rmt_symbol_word_t *)heap_caps_calloc(
                            RX_BUFFER_SYMBOLS, sizeof(rmt_symbol_word_t), MALLOC_CAP_8BIT);
        if (_rxBuffers[i] == nullptr) {
            ESP_LOGE(TAG, "Failed to allocate RX buffer %zu", i);
            return;
        }
    }
    _rxBufferSize = RX_BUFFER_SYMBOLS;
    
    
    // Initialize RMT TX Channel for sending P1/P2 frames
    rmt_tx_channel_config_t tx_config{};
    tx_config.gpio_num =  static_cast<gpio_num_t>(CONFIG_HBS_TX);
    tx_config.clk_src = RMT_CLK_SRC_DEFAULT;
    tx_config.resolution_hz = HOMEBUS_RMT_RESOLUTION_HZ;
    tx_config.mem_block_symbols = 64;
    tx_config.trans_queue_depth = 1;
    tx_config.flags.invert_out = 0;

    esp_err_t err = rmt_new_tx_channel(&tx_config, &_tx);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to create TX channel: %s", esp_err_to_name(err));
        return;
    }

    // Create copy encoder for raw symbol transmission
    rmt_copy_encoder_config_t encoder_config = {};
    err = rmt_new_copy_encoder(&encoder_config, &_txEncoder);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to create TX encoder: %s", esp_err_to_name(err));
        return;
    }


    // Initialize RMT RX Channel for decoding incoming P1/P2 waveforms
    rmt_rx_channel_config_t rx_config{};
    rx_config.gpio_num = static_cast<gpio_num_t>(CONFIG_HBS_RX);
    rx_config.clk_src = RMT_CLK_SRC_DEFAULT;
    rx_config.resolution_hz = HOMEBUS_RMT_RESOLUTION_HZ;  
    rx_config.mem_block_symbols = 64;
    rx_config.flags.invert_in = 0;
    rx_config.flags.with_dma = false;
    

    err = rmt_new_rx_channel(&rx_config, &_rx);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to create RX channel: %s", esp_err_to_name(err));
        return;
    }

    // Register RX done callback
    rmt_rx_event_callbacks_t rx_cbs = {};
    rx_cbs.on_recv_done = rxRmtIsr;
    err = rmt_rx_register_event_callbacks(_rx, &rx_cbs, this);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to register RX callbacks: %s", esp_err_to_name(err));
        return;
    }

    // Configure enable pin as output (enable pin for transceiver)
    //gpio_num_t enable_gpio = static_cast<gpio_num_t>(this->enable_pin_);
    gpio_config_t conf{}; 
    conf.pin_bit_mask = 1ULL << static_cast<uint8_t>(_enable);
    conf.mode = GPIO_MODE_OUTPUT;
    conf.pull_up_en = GPIO_PULLUP_DISABLE;
    conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    conf.intr_type = GPIO_INTR_DISABLE;

    gpio_config(&conf);
    gpio_set_direction(_enable, GPIO_MODE_OUTPUT);

    // Enable Tx and Rx
    err = rmt_enable(_rx);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to enable RX channel: %s", esp_err_to_name(err));
        return;
    }
    _rxEnabled = true;

    err = rmt_enable(_tx);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to enable TX channel: %s", esp_err_to_name(err));
        return;
    }

    // Transmit dummy byte to initialize TX line high
    rmt_symbol_word_t tx_items[1] = {};
    tx_items[0].duration0 = HOMEBUS_BIT_DURATION * 12;
    tx_items[0].level0 = 1;
    tx_items[0].duration1 = 1;
    tx_items[0].level1 = 1;

    rmt_transmit_config_t tx_cfg = {};
    tx_cfg.loop_count = 0;
    tx_cfg.flags.eot_level = 1;  // idle high
    rmt_transmit(_tx, _txEncoder, tx_items, sizeof(tx_items), &tx_cfg);
    rmt_tx_wait_all_done(_tx, portMAX_DELAY);


    ESP_LOGI(TAG, "Tx and Rx RMT initialized");

}

DriverHomebus::~DriverHomebus()
{
    stop();
    if (_txEncoder) {
        rmt_del_encoder(_txEncoder);
        _txEncoder = nullptr;
    }
    if (_tx) {
        rmt_disable(_tx);
        rmt_del_channel(_tx);
        _tx = nullptr;
    }
    if (_rx) {
        if (_rxEnabled) {
            rmt_disable(_rx);
            _rxEnabled = false;
        }
        rmt_del_channel(_rx);
        _rx = nullptr;
    }
   

    for (int i = 0; i < 2; i++) {
        if (_rxBuffers[i]) {
            heap_caps_free(_rxBuffers[i]);
            _rxBuffers[i] = nullptr;
        }
    }

}

void DriverHomebus::sendBytes(const std::vector<uint8_t>& datas)
{
    if((!_tx)||(!_txEncoder)) {
        ESP_LOGE(TAG, "Unable to sendBytes - TX is not well initialized");
        return;
    }
    static std::vector<rmt_symbol_word_t> symbols;
    symbols.clear();
    symbols.reserve(datas.size() * 11 + 11); // stop + 8 bits + parity +  stop bit

    for (uint8_t byte : datas) {

        symbols.push_back(hbs_bit0); // Start bit
        bool parity = 0;
        for (int bit = 0; bit < 8; bit++)
        {
            // LSB for Homebus
            bool tx_bit = (byte >> bit) & 0x01;
            parity ^= tx_bit;
            symbols.push_back(tx_bit ? hbs_bit1 : hbs_bit0);
        }
        
        // Even Parity
        symbols.push_back(parity ? hbs_bit1 : hbs_bit0);
        // Stop
        symbols.push_back(hbs_bit1);
    }
    

    rmt_transmit_config_t tx_cfg = {};
    tx_cfg.loop_count = 0;
    tx_cfg.flags.eot_level = 1;  // idle high

     // Check if TX is ongoing
    esp_err_t err = rmt_tx_wait_all_done(_tx, 0);

    if (err == ESP_ERR_TIMEOUT) {
        // Transmission is ONGOING

        // Wait if previous transmission is still ongoing
        esp_err_t err = rmt_tx_wait_all_done(_tx, portMAX_DELAY);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to wait for previous transmission to complete: %s", esp_err_to_name(err));
            return;
        }
        // RESET > 50 µs
        esp_rom_delay_us(60);
    }
    

    err = rmt_transmit(_tx, _txEncoder,
                                    symbols.data(),
                                    symbols.size() * sizeof(rmt_symbol_word_t),
                                    &tx_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "TX transmit failed: %s", esp_err_to_name(err));
        return;
    }


}

void DriverHomebus::start()
{
    // If already started do nothing
    if (_rxTaskHandle != nullptr)
        return;

    // Queues for the buffer pool handoff (RMT ISR <-> rx task)
    if (_rxFreeQueue == nullptr) {
        _rxFreeQueue = xQueueCreate(RX_BUFFER_COUNT, sizeof(RxFrame));
    }
    if (_rxDoneQueue == nullptr) {
        _rxDoneQueue = xQueueCreate(RX_BUFFER_COUNT, sizeof(RxFrame));
    }
    if ((_rxFreeQueue == nullptr) || (_rxDoneQueue == nullptr)) {
        ESP_LOGE(TAG, "Failed to create RX queues");
        return;
    }

    // The RX channel may have been disabled by stop(), re-enable it if needed
    if (!_rxEnabled) {
        esp_err_t err = rmt_enable(_rx);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to enable RX channel: %s", esp_err_to_name(err));
            return;
        }
        _rxEnabled = true;
    }

    // Put every buffer in the pool, then arm the first reception on one of them
    _rxOverflowCount.store(0);
    for (size_t i = 0; i < RX_BUFFER_COUNT; i++) {
        RxFrame frame{ _rxBuffers[i], 0 };
        xQueueSend(_rxFreeQueue, &frame, 0);
    }

    RxFrame first{};
    if (xQueueReceive(_rxFreeQueue, &first, 0) != pdTRUE) {
        ESP_LOGE(TAG, "No RX buffer available to arm the reception");
        return;
    }

    // Set RST pin to low
    gpio_set_level(_enable, 0);

    _rxCfg.signal_range_min_ns = 1000;  // filter noise < 1us
    _rxCfg.signal_range_max_ns = (HOMEBUS_BIT_DURATION * 12) * 1000000000ULL / HOMEBUS_RMT_RESOLUTION_HZ;

    esp_err_t err = rmt_receive(_rx,
                                first.symbols,
                                _rxBufferSize * sizeof(rmt_symbol_word_t),
                                &_rxCfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start RMT receive: %s", esp_err_to_name(err));
        xQueueSend(_rxFreeQueue, &first, 0);  // give the buffer back to the pool
        return;
    }
    _rxArmed.store(true, std::memory_order_release);

    // Clear screen and home cursor once at startup
    //printf("\e[2J\e[H");

    xTaskCreate(DriverHomebus::rxTask, "HbsRxTask", 4096, this, 5, &_rxTaskHandle);
    ESP_LOGI(TAG, "Rx started");
}

void DriverHomebus::stop()
{
    // Stop the RMT reception first so the ISR cannot touch the task/queues anymore
    if (_rxEnabled && (_rx != nullptr)) {
        rmt_disable(_rx);
        _rxEnabled = false;
    }
    _rxArmed.store(false, std::memory_order_release);

    // Delete the task using its handle
    if (_rxTaskHandle != nullptr) {
        vTaskDelete(_rxTaskHandle);
        _rxTaskHandle = nullptr; // Prevent using an invalid handle
    }

    if (_rxFreeQueue != nullptr) {
        vQueueDelete(_rxFreeQueue);
        _rxFreeQueue = nullptr;
    }
    if (_rxDoneQueue != nullptr) {
        vQueueDelete(_rxDoneQueue);
        _rxDoneQueue = nullptr;
    }

    // Set RST pin to high
    gpio_set_level(_enable, 1);

    ESP_LOGI(TAG, "Rx stopped");
}

//Static
void DriverHomebus::rxTask(void *pvParameters)
{
    DriverHomebus* instance = static_cast<DriverHomebus*>(pvParameters);
    RxFrame frame{};

    while (1) {
        // Block until the ISR hands over a completed frame (no polling, no delay)
        if (xQueueReceive(instance->_rxDoneQueue, &frame, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        // Decode the raw symbols of the completed buffer
        std::vector<uint8_t> data = decodeRmtData(frame.symbols, frame.numSymbols);

        // Give the buffer back to the pool BEFORE the (potentially slow) callback / logging,
        // so the ISR always has a buffer available to arm the next reception
        xQueueSend(instance->_rxFreeQueue, &frame, 0);

        // Recovery: the ISR could not re-arm because no buffer was free at that time
        if (!instance->_rxArmed.load(std::memory_order_acquire)) {
            RxFrame next{};
            if (xQueueReceive(instance->_rxFreeQueue, &next, 0) == pdTRUE) {
                esp_err_t err = rmt_receive(instance->_rx, next.symbols,
                                            instance->_rxBufferSize * sizeof(rmt_symbol_word_t),
                                            &instance->_rxCfg);
                if (err == ESP_OK) {
                    instance->_rxArmed.store(true, std::memory_order_release);
                } else {
                    xQueueSend(instance->_rxFreeQueue, &next, 0);
                    ESP_LOGE(TAG, "Failed to re-arm RMT receive: %s", esp_err_to_name(err));
                }
            }
        }

        // Filter for potential noise/invalid packets. We need at least the header present
        if (data.size() >= 3) {
            // printPacket(data);

            // Pass buffer up stack
            if (instance->_callback) {
                instance->_callback(data);
            }
        }

        // Report the frames lost since the last iteration (logged here, never from the ISR)
        uint32_t dropped = instance->_rxOverflowCount.exchange(0, std::memory_order_relaxed);
        if (dropped > 0) {
            ESP_LOGW(TAG, "RX frames dropped: %lu", static_cast<unsigned long>(dropped));
        }
    }

    // Should never reach
    vTaskDelete(NULL);
}

//static
std::vector<uint8_t> DriverHomebus::decodeRmtData(rmt_symbol_word_t *symbols, size_t num_symbols)
{
    std::vector<uint8_t> result;
    result.reserve(DECODE_BUFFER_SIZE);

    unsigned int symbol_index = 0;

    while (symbol_index < num_symbols) {
        // Sample towards the start of a half bit
        unsigned int accumulator = 0;
        unsigned int sampling_time = HOMEBUS_HALF_BIT_DURATION / 3;
        uint16_t decoded_byte = 0;
        size_t bit_pos = 0;
        while (sampling_time < (HOMEBUS_BIT_DURATION * (11))) {
            if (symbol_index < num_symbols) {
                rmt_symbol_word_t *symbol = &symbols[symbol_index];

                if (symbol->duration0 > (HOMEBUS_BIT_DURATION * (11))) {
                    ESP_LOGE(TAG, "Invalid symbol duration0: %lu > %lu", symbol->duration0, (HOMEBUS_BIT_DURATION * (11)));
                    return result;
                }
                if (symbol->duration1 > (HOMEBUS_BIT_DURATION * (11))) {
                    ESP_LOGE(TAG, "Invalid symbol duration1: %lu > %lu", symbol->duration1, (HOMEBUS_BIT_DURATION * (11)));
                    return result;
                }

                accumulator += symbol->duration0;
                while ((sampling_time < accumulator) && (bit_pos < 11)) {
                    sampling_time += HOMEBUS_BIT_DURATION;
                    decoded_byte >>= 1;
                    bit_pos++;
                }

                accumulator += symbol->duration1;
                // The last symbol of a reception is marked by duration1 == 0 (end of frame):
                // pad out the rest of the byte with idle (high) bits
                if (symbol->duration1 == 0) {
                    accumulator += HOMEBUS_BIT_DURATION * 11;
                }
                symbol_index++;
            } else {
                // Out of symbols in the middle of a byte: the line went idle, pad with high bits
                // (replaces the former out-of-bounds read of symbols[num_symbols])
                accumulator += HOMEBUS_BIT_DURATION * 11;
            }

            while ((sampling_time < accumulator) && (bit_pos < 11)) {
                    sampling_time += HOMEBUS_BIT_DURATION;
                    decoded_byte = (decoded_byte >> 1) | (1 << 10);
                    bit_pos++;
            }
        } //while (sampling_time < (HOMEBUS_BIT_DURATION * (11)))

        /* Check framing and parity */
        if ((decoded_byte & 0x001) == 0x001) {
            ESP_LOGE(TAG, "Bad Start framing, %lu (byte:0x%03x, idx=%u, len=%u)", accumulator, decoded_byte, symbol_index, result.size());
            printPacket(result);
            result.clear();
            return result;
        }
        if ((decoded_byte & 0x400) != 0x400) {
            ESP_LOGE(TAG, "Bad Stop framing, %lu (byte:0x%03x, idx=%u, len=%u)", accumulator, decoded_byte, symbol_index, result.size());
            printPacket(result);

            for(size_t i = 0; (i < 18) && (i < num_symbols); i++)
                ESP_LOGE(TAG, "  symbol[%u](dur0=%u, dur1=%u)", (unsigned)i, symbols[i].duration0, symbols[i].duration1);
    
            result.clear();
            return result;
        }
        if ((__builtin_popcount(decoded_byte) & 1) == 0) {
            ESP_LOGE(TAG, "Bad parity");
            result.clear();
            return result;
        }

        if (result.size() >= DECODE_BUFFER_SIZE) {
            ESP_LOGE(TAG, "Over max length: %lu >= %lu", result.size(), DECODE_BUFFER_SIZE);
            result.clear();
            return result;
        }

        decoded_byte >>= 1;
        //result.push_back(static_cast<uint8_t>(decoded_byte & 0xFF));
        result.push_back(static_cast<uint8_t>(decoded_byte));
    } // while (symbol_index < symbol_num)

    return result;
}

//static 
void DriverHomebus::printPacket(const std::vector<uint8_t>& data)
{
    // Each byte needs 3 chars ("xx "), plus prefix (~15) and suffix
    static constexpr size_t MAX_PRINT_BYTES = 48;
    char str[16 + MAX_PRINT_BYTES * 3 + 2];
    char *p = str;

    size_t print_len = (data.size() > MAX_PRINT_BYTES) ? MAX_PRINT_BYTES : data.size();
    p += sprintf(str, "len=%02d pkt=[", data.size());
    for (size_t i = 0; i < print_len; i++) {
        p += sprintf(p, "%02x ", data[i]);
    }
    if (print_len > 0) {
        *(p - 1) = ']';
    } else {
        *p++ = ']';
    }
    *p = 0;
    ESP_LOGV(TAG, "%s", str);
}
