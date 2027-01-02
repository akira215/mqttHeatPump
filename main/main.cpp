#include "main.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "config_json.h"
#include "scheduledTask.h"
#include "periodicSoftTask.h"

#include <format>
#include <time.h>
#include <sys/time.h>

#include <esp_log.h>

static const char *TAG = "MainApp";

// The device clock is taken from the Daikin master clock: resynchronized once a day
static constexpr uint64_t CLOCK_RESYNC_PERIOD_MS = 24ULL * 60ULL * 60ULL * 1000ULL;

GpioOutput Main::_led { (gpio_num_t)CONFIG_PIN_LED };
DeviceDatas Main::_deviceDatas{};

Main App;



Main::Main()
{
    // Setting the log level for each module
    esp_log_level_set("MainApp", ESP_LOG_VERBOSE);  // Put verbose to check available stack
    esp_log_level_set("MqttClient", ESP_LOG_INFO);
    esp_log_level_set("DriverHomebus", ESP_LOG_VERBOSE);
    esp_log_level_set("DriverDaikin", ESP_LOG_VERBOSE);
    esp_log_level_set("DriverAhd", ESP_LOG_INFO);
    _led.on();
}

// Set our RTC on the Daikin master clock: the `0x31` request the master sends to us
// carries its date/time (payload 6..11 = YY MM DD HH MM SS) which is local time, so it
// is converted to the epoch with CONFIG_TIMEZONE (mktime handles CET/CEST).
// The Daikin clock is the only time source of the device - there is no NTP.
// Note: the clock is invalid until the first sync (time() returns 1970), and the
// Daikin side itself is only valid once its year is > 2000.
bool Main::syncClockFromDaikin()
{
    if (!_daikin) {
        return false;
    }

    DateTimePacket::Clock clock;
    uint32_t ageMs = 0;
    if (!_daikin->getMasterClock(clock, ageMs)) {
        return false; // no valid Daikin clock received yet
    }

    struct tm t = {};
    t.tm_year  = clock.year - 1900;
    t.tm_mon   = clock.month - 1;
    t.tm_mday  = clock.day;
    t.tm_hour  = clock.hour;
    t.tm_min   = clock.minute;
    t.tm_sec   = clock.second;
    t.tm_isdst = -1; // summer/winter time decided by CONFIG_TIMEZONE
    const time_t epoch = mktime(&t);
    if (epoch <= 0) {
        ESP_LOGW(TAG, "Daikin clock %04d-%02d-%02d %02d:%02d:%02d is not a valid date",
                 clock.year, clock.month, clock.day, clock.hour, clock.minute, clock.second);
        return false;
    }

    // The sample is up to ~2 s old (one 0x31 per bus cycle): add its age so that the
    // seconds match the heat pump display
    struct timeval tv = {};
    tv.tv_sec  = epoch + static_cast<time_t>(ageMs / 1000u);
    tv.tv_usec = static_cast<suseconds_t>((ageMs % 1000u) * 1000u);
    if (settimeofday(&tv, nullptr) != 0) {
        ESP_LOGW(TAG, "settimeofday() failed");
        return false;
    }

    ESP_LOGI(TAG, "Clock synchronized on the Daikin master clock: %04d-%02d-%02d %02d:%02d:%02d (sample age %lu ms)",
             clock.year, clock.month, clock.day, clock.hour, clock.minute, clock.second,
             static_cast<unsigned long>(ageMs));
    return true;
}

// Once a day: resync our RTC on the Daikin master clock (esp_timer task context)
void Main::onClockResync(void)
{
    if (!syncClockFromDaikin()) {
        ESP_LOGW(TAG, "Clock resync: no valid Daikin clock received yet");
    }
}

void Main::setup(void)
{
    ESP_LOGI(TAG,"---------- Starting App V0.3----------");

    // The device clock is synchronized on the Daikin clock, which is local time:
    // the timezone is needed to convert it to/from the epoch (mktime / localtime)
    setenv("TZ", CONFIG_TIMEZONE, 1);
    tzset();

    // Thread Network (mqtt iniitialized after thread connection is ok)
    
    _thread = new Thread();
    _thread->registerHandler(&Main::threadEvent, this);
    _thread->init();
    
    #ifdef CONFIG_ENABLE_DAIKIN
        // HBS communication
        _hbs = new DriverHomebus();
        _daikin = new DriverDaikin(&_deviceDatas, _hbs);

        _hbs->registerCallback(&DriverDaikin::onDataReceived, _daikin);

        // The first clock sync happens in run() as soon as the Daikin clock is valid,
        // then our RTC is resynchronized once a day
        new PeriodicSoftTask(&Main::onClockResync, this, CLOCK_RESYNC_PERIOD_MS, "clockResync");

        //_hbs->start();
    #endif

    #ifdef CONFIG_ENABLE_AHD20
        // Setup AHD communication 
        _ahd = new DriverAhd(&_deviceDatas);
    #endif

}

void  Main::threadEvent(esp_openthread_event_t eventId)
{
   if (eventId == OPENTHREAD_EVENT_GOT_IP6) {
        bool first = true;
        if(_mqtt)
            first = false;

        if(first)
            _mqtt = new MqttClient();
        
        
        _mqtt->stop();    
        _mqtt->start();

        if(first){
            _mqtt->registerConnectionHandler(&Main::onMqttConnection, this);
            _mqtt->registerDataHandler(&Main::onMqttData, this);
        }

        // Transmit ipv6 QoS = 2, retain = true
        _mqtt->enqueueData(std::string(CONFIG_TOPIC_BASE) + "status/ipv6", 
                    _thread->getIpv6(), 2, 1);

    }
   
}

void Main::onMqttConnection(bool connected, int res)
{
    if (connected) {

        static bool firstConnection = true; // one-shot per boot

    #ifdef CONFIG_ENABLE_DAIKIN
        _hbs->start();
    #endif

    #ifdef CONFIG_ENABLE_AHD20
        _ahd->start();
    #endif

        ESP_LOGI(TAG, "MQTT Connected. Session present: %d", res);

        // send config message
        // Construct std::string from the string_view
        std::string jsonData(JSON_DEVICE_CONFIG);

        ESP_LOGI(TAG, "Sending %zu bytes of JSON", jsonData.size());
        _mqtt->enqueueData("homeassistant/device/HeatPump/config", jsonData, 1, 1); // retain

        // Mark device as online
        _mqtt->enqueueData(CONFIG_TOPIC_BASE "status/online", "online", 1, 1); // retain

         // Transmit ipv6 QoS = 2, retain = true
        _mqtt->enqueueData(std::string(CONFIG_TOPIC_BASE) + "status/ipv6", 
                    _thread->getIpv6(), 2, 1);

        _mqtt->subscribeTopic(CONFIG_TOPIC_BASE "setpoint/set" , 2);
        _mqtt->subscribeTopic(CONFIG_TOPIC_BASE "mode/set" , 2);
        _mqtt->subscribeTopic(CONFIG_TOPIC_BASE "dhw_setpoint/set" , 2);
        _mqtt->subscribeTopic(CONFIG_TOPIC_BASE "dhw_mode/set" , 2);

        if (firstConnection) {
            // Seed the initial state before Homebus RX starts, so the broker and
            // Home Assistant get a state to work with at wake up
        #ifdef CONFIG_ENABLE_DAIKIN
            _daikin->defaultState();
        #endif

        #ifdef CONFIG_ENABLE_AHD20
            _ahd->defaultState();
        #endif
            // Some values can be missed at start up (Homebus RX vs. MQTT timing):
            // force one full report later, otherwise they stay wrong/empty until
            // the max reporting interval expires
        #if CONFIG_STARTUP_FORCE_REPORT_DELAY > 0
            new ScheduledTask(&Main::onStartupForceReport, this,
                              static_cast<uint64_t>(CONFIG_STARTUP_FORCE_REPORT_DELAY) * 1000ULL,
                              std::string("startupForceReport"));
         #endif
            firstConnection = false;
        } else {
            // Reconnect: republish the current values (no default reset)
            _deviceDatas.forceReportAll();
        }

    } else {
        ESP_LOGW(TAG, "MQTT Disconnected. Error type: %d", res);
        _led.on();
    }
}

void Main::onMqttData(int msg_id, const std::string& topic, const std::string& data)
{

    if (topic == (CONFIG_TOPIC_BASE "setpoint/set") ) {
        if(_daikin) 
            _daikin->setSetpointTemperature(std::stof(data)); 
    } else if (topic == (CONFIG_TOPIC_BASE "mode/set") ) {
        if(_daikin) 
            _daikin->setMode(data);
    } else if (topic == (CONFIG_TOPIC_BASE "dhw_setpoint/set") ) {
        // The DHW setpoint is a scheduled item on the heat pump: an auxiliary
        // controller cannot write it (no writable 0x36 / 0x35 parameter has been
        // identified, setDhwSetpointTemperature() is a log-only stub), so the
        // command is deliberately ignored to avoid disturbing the pump schedule.
        //if(_daikin)
        //    _daikin->setDhwSetpointTemperature(std::stof(data));
        ESP_LOGW(TAG, "DHW setpoint is read-only (scheduled on the pump) - \"%s\" ignored", data.c_str());

        static uint32_t rejected = 0;
        // 1) re-submit the real setpoint read from the pump (40 00 13)
        _mqtt->sendData(std::string(CONFIG_TOPIC_BASE) + "dhw_setpoint/state",
                        _deviceDatas.getByKey(DataKey::dhwSetpointTemperature), 0, 0);
        // 2) a changing attribute -> Home Assistant writes a new state
        //    (state_changed) so the dashboard re-renders with the real setpoint
        //    instead of keeping the value the user just dragged
        _mqtt->sendData(std::string(CONFIG_TOPIC_BASE) + "dhw_setpoint/info",
                        std::format(R"({{"setpoint_locked":true,"rejected_value":"{}","rejected_count":{}}})",
                                    data, ++rejected), 0, 0);
    } else if (topic == (CONFIG_TOPIC_BASE "dhw_mode/set") ) {
        if(_daikin)
            _daikin->setDhwMode(data);
    } else {
        ESP_LOGW(TAG, "MQTT Data received not catched. Message ID: %d, Topic: %s, Data: %s", 
                                                        msg_id, topic.c_str(), data.c_str());
    }
        
}

// One-shot scheduled task callback (esp_timer context): the start up sequence
// has settled, republish every populated value
void Main::onStartupForceReport(void)
{
    ESP_LOGI(TAG, "Start up settled - forcing the report of all the values");
    _deviceDatas.forceReportAll();
}

void Main::run(void)
{
    if (!_clockSynced) {
        // The Daikin master clock is the only time source: take it as soon as it is
        // valid (our RTC stays at 1970 until then)
        _clockSynced = syncClockFromDaikin();
    }

    if (!_mqtt || !_mqtt->isConnected()) {
        // to avoid triggering the timer before mqtt connect
        vTaskDelay(pdMS_TO_TICKS(2000));
        return;
    }

    size_t count = 0;
    // get all the data to be reported, locking the mutex
    _deviceDatas.forEach([&](DataKey key, IData& item) {
        if (item.isReportable()) {
            //ESP_LOGW("datas", "Key %zu is reportable", static_cast<size_t>(key));
            _messages[count++] = {item.getTopic(), item.getValue(), 
                                                item.getQos(), item.getRetain()};
        } 
    });

    // Send all data to mqtt
    for (size_t i = 0; i < count; ++i) {
        _mqtt->sendData(std::string(CONFIG_TOPIC_BASE) + _messages[i].topic, 
                    _messages[i].payload, _messages[i].qos, _messages[i].retain);
    }

    _led.off();
    vTaskDelay(pdMS_TO_TICKS(2000)); // let time to reset watchdog
}




extern "C" void app_main(void)
{
    App.setup();

    while (true)
    {
        App.run();
    }    

    //should not reach here
}


