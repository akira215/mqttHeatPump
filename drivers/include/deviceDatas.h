/*
  DeviceDatas
  Repository: https://github.com/akira215/esp-ash-components
  License: GNU GENERAL PUBLIC LICENSE Version 3, 29 June 2007
  Author: Akira Shimahara

  This class is application data structure. basically it is an array of 
  Values that are predermined at compile time, each driver should 
  populate it's own value, and the main loop should check and send
  all the reportable values. Thread safe, some method are here for convenience 
  to avoid locking single objects.

*/


#pragma once


#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "data.h"
#include <array>
#include <type_traits>


// Define your keys as sequential integers starting at 0
enum class DataKey : size_t {
    heatingOn = 0,
    roomTemperature,
    setpointTemperature,
    waterPressure,
    leavingTemperature,
    outdoorTemperature,
    returnTemperature,
    flowrate,
    compressor,
    circulator,
    backupHeater1,
    backupHeater2,
    valve3way,
    operationMode,
    dhwOn,
    dhwCurrentTemperature,
    dhwSetpointTemperature,
    errorCode,
    dhwTargetTemperature,
    upstairLeavingTemperature,
    upstairOutdoorTemperature,
    upstairSourceTemperature,
    upstairReturnTemperature,
    upstairRoomTemperature,
    upstairSetpointTemperature,
    upstairMode,
    Count // Automatically tracks total number of keys
};

class DeviceDatas {

    // Single FreeRTOS mutex protecting all DeviceData members (~80 bytes RAM)
    mutable SemaphoreHandle_t mutex = nullptr;

public:
    // RAII Scoped Lock helper for safe multi-step operations
    class ScopedLock {
            SemaphoreHandle_t _handle;
        public:
            explicit ScopedLock(SemaphoreHandle_t m) : _handle(m) {
                if (_handle) xSemaphoreTake(_handle, portMAX_DELAY);
            }
            ~ScopedLock() {
                if (_handle) xSemaphoreGive(_handle);
            }
            ScopedLock(const ScopedLock&) = delete;
            ScopedLock& operator=(const ScopedLock&) = delete;
    };  

    DeviceDatas() {
        mutex = xSemaphoreCreateMutex();
    }

    ~DeviceDatas() {
        if (mutex) {
            vSemaphoreDelete(mutex);
        }
    }

    // Prevent accidental copying of mutex handle
    DeviceDatas(const DeviceDatas&) = delete;
    DeviceDatas& operator=(const DeviceDatas&) = delete;

    //  Concrete compile-time locked members (no heap allocation)
    // this should be aligned with the config definition of config_json.h
    // {std::string mqttTopic, int qos , int retain, int16_t minInterval, int16_t maxInterval , float delta }
    Data<std::string>   heatingOn           {"mode/state", 0, 0, 1};       // Empty, minDelta = 0.5f
    Data<float>         roomTemperature     {"room/temperature", 0, 0, 1, 3600, 0.05f};       // Empty, minDelta = 0.5f
    Data<float>         setpointTemperature {"setpoint/state", 0, 0, 1, 3600, 0.05f};      // Empty, minDelta = 0.5f
    Data<float>         waterPressure       {"pressure/state", 0, 0, 1, 3600, 0.05f};             // Empty, minDelta = 0.5f
    Data<float>         leavingTemperature  {"leavingwater/temperature", 0, 0, 1, 3600, 0.05f};   // Empty, minDelta = 0.5f
    Data<float>         outdoorTemperature  {"outdoor/temperature", 0, 0, 1, 3600, 0.05f};        // Empty, minDelta = 0.5f
    Data<float>         returnTemperature   {"returnwater/temperature", 0, 0, 1, 3600, 0.05f};    // Empty, minDelta = 0.5f
    Data<float>         flowrate            {"flowrate/flow", 0, 0, 1, 3600, 0.5f };              // Empty, minDelta = 0.5f
    Data<bool>          compressor          {"compressor/state", 0, 0, 0};// Empty, minDelta = 2.0f
    Data<bool>          circulator          {"circulator/state", 0, 0, 0};// Empty, minDelta = 2.0f
    Data<bool>          backupHeater1       {"backup_heater1/state", 0, 0, 0};// Empty, minDelta = 2.0f
    Data<bool>          backupHeater2       {"backup_heater2/state", 0, 0, 0};// Empty, minDelta = 2.0f
    Data<std::string>   valve3way           {"valve/state", 0, 0, 0};     // 3 way valve
    Data<std::string>   operationMode       {"operation/mode", 0, 0, 0};     // frost oil return 
    Data<std::string>   dhwOn               {"dhw_mode/state", 0, 0, 1}; 
    Data<float>         dhwCurrentTemperature   {"dhw_current/temperature"};        // Empty, minDelta = 0.5f
    Data<float>         dhwSetpointTemperature   {"dhw_setpoint/state", 0, 0, 1, 3600, 0.05f};   // Empty, minDelta = 0.5f
    Data<int>           errorCode           {"error/code"};   // error code is 3 bytes
    Data<float>         dhwTargetTemperature {"dhw_target/state", 0, 0, 1, 3600, 0.05f}; // 0x13 p0-1: DHW target applied by the pump
    Data<float>         upstairLeavingTemperature {"upstair/leavingwater/temperature", 0, 0, 1, 3600, 0.05f}; // AHD20 slot 0x01 (T1)
    Data<float>         upstairOutdoorTemperature {"upstair/outdoor/temperature", 0, 0, 1, 3600, 0.05f};      // AHD20 slot 0x02 (T2)
    Data<float>         upstairSourceTemperature  {"upstair/source/temperature", 0, 0, 1, 3600, 0.05f};       // AHD20 slot 0x03 (T3)
    Data<float>         upstairReturnTemperature  {"upstair/returnwater/temperature", 0, 0, 1, 3600, 0.05f};  // AHD20 slot 0x04 (T4)
    Data<float>         upstairRoomTemperature    {"upstair/room/temperature", 0, 0, 1, 3600, 0.05f};         // AHD20 slot 0x0D (TR)
    Data<float>         upstairSetpointTemperature {"upstair/setpoint/state", 0, 0, 1, 3600, 0.05f};           // AHD20 slot 0x0D 0x00DE: requested room temperature in force
    Data<std::string>   upstairMode     {"upstair/mode/state", 0, 0, 0};   // AHD20 0x00CF: automatic day/night / day / night / off

    
    // O(1) Direct-indexed array (order must match DataKey enum)
    static constexpr size_t kCount = static_cast<size_t>(DataKey::Count);
    const std::array<IData*, kCount> registry{{
        &heatingOn,
        &roomTemperature,
        &setpointTemperature,
        &waterPressure,
        &leavingTemperature,
        &outdoorTemperature,
        &returnTemperature,
        &flowrate,
        &compressor,
        &circulator,
        &backupHeater1,
        &backupHeater2,
        &valve3way,
        &operationMode,
        &dhwOn,
        &dhwCurrentTemperature,
        &dhwSetpointTemperature,
        &errorCode,
        &dhwTargetTemperature,
        &upstairLeavingTemperature,
        &upstairOutdoorTemperature,
        &upstairSourceTemperature,
        &upstairReturnTemperature,
        &upstairRoomTemperature,
        &upstairSetpointTemperature,
        &upstairMode
    }};

private:
    // Instant O(1) lookup by enum key
    IData* get(DataKey key) const {
        const auto idx = static_cast<size_t>(key);
        return (idx < kCount) ? registry[idx] : nullptr;
    }

public:
    // Direct helper to update a value by enum key
    template <typename T>
    void setByKey(DataKey key, const T& val) {
        // Guard against the silent overload trap: any type that is not one of the
        // IData overloads (e.g. a uint8_t bit-field, which promotes to int) selects
        // an empty IData::setValue() stub and the write is lost
        using U = std::decay_t<T>;
        static_assert(is_allowed_data_type<U> || std::is_same_v<U, const char*> ||
                      std::is_same_v<U, char*>,   // string literal: T deduced as char[N]
                      "DeviceDatas::setByKey supports only bool, int, float, std::string or const char*");
        if (IData* item = get(key)) {
        
            ScopedLock lock(mutex);
            item->setValue(val);
            return;
        }
    }

    std::string getByKey(DataKey key) {
        if (IData* item = get(key)) {

            ScopedLock lock(mutex);
            return item->getValue();
        }
        return std::string();   // invalid key -> empty value
    }

    // Force the publication of every populated value (e.g. after an MQTT reconnect)
    void forceReportAll() {
        ScopedLock lock(mutex);
        for (size_t i = 0; i < kCount; ++i) {
            registry[i]->forceReport();
        }
    }

    // ========================================================================
    // Atomic Batch Access (For reading/writing multiple fields together)
    // ========================================================================
    template <typename Func>
    void withLock(Func&& callback) {
        ScopedLock lock(mutex);
        callback(*this);
    }


    // Thread-safe iteration over all registered entries
    template <typename Func>
    void forEach(Func&& callback) const {
        ScopedLock lock(mutex);
        for (size_t i = 0; i < kCount; ++i) {
            callback(static_cast<DataKey>(i), *registry[i]);
        }
    }
};
