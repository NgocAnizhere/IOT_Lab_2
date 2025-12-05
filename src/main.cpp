#define LED_PIN 48
#define SDA_PIN GPIO_NUM_11
#define SCL_PIN GPIO_NUM_12

#include <WiFi.h>
#include <Arduino_MQTT_Client.h>
#include <ThingsBoard.h>
#include "DHT20.h"
#include "Wire.h"
#include <ArduinoOTA.h>

constexpr char WIFI_SSID[] = "TinhHoaAnHan Tret";
constexpr char WIFI_PASSWORD[] = "tinhhoaan";

constexpr char TOKEN[] = "dWCYyDhnJAHEIdlnDjRm";

constexpr char THINGSBOARD_SERVER[] = "app.coreiot.io";
constexpr uint16_t THINGSBOARD_PORT = 1883U;

constexpr uint32_t MAX_MESSAGE_SIZE = 1024U;
constexpr uint32_t SERIAL_DEBUG_BAUD = 115200U;

constexpr char BLINKING_INTERVAL_ATTR[] = "blinkingInterval";
constexpr char LED_MODE_ATTR[] = "ledMode";
constexpr char LED_STATE_ATTR[] = "ledState";

volatile bool attributesChanged = false;
volatile int ledMode = 0;
volatile bool ledState = false;

constexpr uint16_t BLINKING_INTERVAL_MS_MIN = 10U;
constexpr uint16_t BLINKING_INTERVAL_MS_MAX = 60000U;
volatile uint16_t blinkingInterval = 1000U;

uint32_t previousStateChange;

constexpr int16_t telemetrySendInterval = 10000U;
uint32_t previousDataSend;

constexpr uint32_t WIFI_CHECK_INTERVAL = 5000U;        
constexpr uint32_t COREIOT_CHECK_INTERVAL = 5000U;     
constexpr uint32_t TELEMETRY_SEND_INTERVAL = 10000U;   
constexpr uint32_t ATTRIBUTE_SEND_INTERVAL = 30000U;   
constexpr uint32_t TB_LOOP_INTERVAL = 100U;            
TaskHandle_t wifiTaskHandle = NULL;
TaskHandle_t coreIoTTaskHandle = NULL;
TaskHandle_t telemetryTaskHandle = NULL;
TaskHandle_t attributeTaskHandle = NULL;
TaskHandle_t tbLoopTaskHandle = NULL;

constexpr std::array<const char *, 2U> SHARED_ATTRIBUTES_LIST = {
  LED_STATE_ATTR,
  BLINKING_INTERVAL_ATTR
};

WiFiClient wifiClient;
Arduino_MQTT_Client mqttClient(wifiClient);
ThingsBoard tb(mqttClient, MAX_MESSAGE_SIZE);

DHT20 dht20;

RPC_Response setLedSwitchState(const RPC_Data &data) {
    Serial.println("Received Switch state");
    bool newState = data;
    Serial.print("Switch state change: ");
    Serial.println(newState);
    digitalWrite(LED_PIN, newState);
    attributesChanged = true;
    return RPC_Response("setLedSwitchValue", newState);
}

const std::array<RPC_Callback, 1U> callbacks = {
  RPC_Callback{ "setLedSwitchValue", setLedSwitchState }
};

void processSharedAttributes(const Shared_Attribute_Data &data) {
  for (auto it = data.begin(); it != data.end(); ++it) {
    if (strcmp(it->key().c_str(), BLINKING_INTERVAL_ATTR) == 0) {
      const uint16_t new_interval = it->value().as<uint16_t>();
      if (new_interval >= BLINKING_INTERVAL_MS_MIN && new_interval <= BLINKING_INTERVAL_MS_MAX) {
        blinkingInterval = new_interval;
        Serial.print("Blinking interval is set to: ");
        Serial.println(new_interval);
      }
    } else if (strcmp(it->key().c_str(), LED_STATE_ATTR) == 0) {
      ledState = it->value().as<bool>();
      digitalWrite(LED_PIN, ledState);
      Serial.print("LED state is set to: ");
      Serial.println(ledState);
    }
  }
  attributesChanged = true;
}

const Shared_Attribute_Callback attributes_callback(&processSharedAttributes, SHARED_ATTRIBUTES_LIST.cbegin(), SHARED_ATTRIBUTES_LIST.cend());
const Attribute_Request_Callback attribute_shared_request_callback(&processSharedAttributes, SHARED_ATTRIBUTES_LIST.cbegin(), SHARED_ATTRIBUTES_LIST.cend());

void InitWiFi() {
  Serial.println("Connecting to AP ...");
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("Connected to AP");
}

const bool reconnect() {
  const wl_status_t status = WiFi.status();
  if (status == WL_CONNECTED) {
    return true;
  }
  InitWiFi();
  return true;
}

void wifiTask(void *parameter) {
  TickType_t xLastWakeTime = xTaskGetTickCount();
  
  for (;;) {
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("WiFi disconnected. Reconnecting...");
      reconnect();
    }
    

    vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(WIFI_CHECK_INTERVAL));
  }
}

void coreIoTTask(void *parameter) {
  TickType_t xLastWakeTime = xTaskGetTickCount();
  
  for (;;) {
    if (WiFi.status() == WL_CONNECTED && !tb.connected()) {
      Serial.print("Connecting to: ");
      Serial.print(THINGSBOARD_SERVER);
      Serial.print(" with token ");
      Serial.println(TOKEN);
      
      if (tb.connect(THINGSBOARD_SERVER, TOKEN, THINGSBOARD_PORT)) {
        tb.sendAttributeData("macAddress", WiFi.macAddress().c_str());

        Serial.println("Subscribing for RPC...");
        if (!tb.RPC_Subscribe(callbacks.cbegin(), callbacks.cend())) {
          Serial.println("Failed to subscribe for RPC");
        }

        if (!tb.Shared_Attributes_Subscribe(attributes_callback)) {
          Serial.println("Failed to subscribe for shared attribute updates");
        }

        Serial.println("Subscribe done");

        if (!tb.Shared_Attributes_Request(attribute_shared_request_callback)) {
          Serial.println("Failed to request for shared attributes");
        }
      } else {
        Serial.println("Failed to connect to CoreIoT");
      }
    }
    

    vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(COREIOT_CHECK_INTERVAL));
  }
}

void telemetryTask(void *parameter) {
  TickType_t xLastWakeTime = xTaskGetTickCount();
  
  for (;;) {
    if (tb.connected()) {
      dht20.read();
      
      float temperature = dht20.getTemperature();
      float humidity = dht20.getHumidity();

      if (isnan(temperature) || isnan(humidity)) {
        Serial.println("Failed to read from DHT20 sensor!");
      } else {
        Serial.print("Temperature: ");
        Serial.print(temperature);
        Serial.print(" °C, Humidity: ");
        Serial.print(humidity);
        Serial.println(" %");

        tb.sendTelemetryData("temperature", temperature);
        tb.sendTelemetryData("humidity", humidity);
      }
    }
    
   
    vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(TELEMETRY_SEND_INTERVAL));
  }
}

void attributeTask(void *parameter) {
  TickType_t xLastWakeTime = xTaskGetTickCount();
  
  for (;;) {
    if (tb.connected()) {
      if (attributesChanged) {
        attributesChanged = false;
        tb.sendAttributeData(LED_STATE_ATTR, digitalRead(LED_PIN));
      }
      
      tb.sendAttributeData("rssi", WiFi.RSSI());
      tb.sendAttributeData("channel", WiFi.channel());
      tb.sendAttributeData("bssid", WiFi.BSSIDstr().c_str());
      tb.sendAttributeData("localIp", WiFi.localIP().toString().c_str());
      tb.sendAttributeData("ssid", WiFi.SSID().c_str());
    }
    
    vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(ATTRIBUTE_SEND_INTERVAL));
  }
}

void tbLoopTask(void *parameter) {
  TickType_t xLastWakeTime = xTaskGetTickCount();
  
  for (;;) {
    if (tb.connected()) {
      tb.loop();
    }
    
    vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(TB_LOOP_INTERVAL));
  }
}

void setup() {
  Serial.begin(SERIAL_DEBUG_BAUD);
  pinMode(LED_PIN, OUTPUT);
  delay(1000);
  
  InitWiFi();
  Wire.begin(SDA_PIN, SCL_PIN);
  dht20.begin();
  
  Serial.println("Creating RTOS tasks...");
  
  xTaskCreate(wifiTask, "WiFi_Task", 4096, NULL, 2, &wifiTaskHandle);
  xTaskCreate(coreIoTTask, "CoreIoT_Task", 4096, NULL, 2, &coreIoTTaskHandle);
  xTaskCreate(telemetryTask, "Telemetry_Task", 4096, NULL, 1, &telemetryTaskHandle);
  xTaskCreate(attributeTask, "Attribute_Task", 4096, NULL, 1, &attributeTaskHandle);
  xTaskCreate(tbLoopTask, "TB_Loop_Task", 4096, NULL, 3, &tbLoopTaskHandle);
  
  Serial.println("All RTOS tasks created successfully!");
}

void loop() {
  vTaskDelay(pdMS_TO_TICKS(1000));
}
