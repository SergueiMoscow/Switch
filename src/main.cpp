// https://kotyara12.ru/sitemap/
#include <Arduino.h>
#include "S_FS.h"
#include "S_Mode.h"
#include "S_Web.h"
#include "S_WiFi.h"
#include "S_MQTT.h"
#include "S_Common.h"
#include "S_OTA.h"
#include "S_NetWatch.h"

S_WiFi sWiFi;
S_MQTT sMQTT;

WiFiClient espClient;
PubSubClient mqttClient(espClient);
S_Devices devices;

static const unsigned long STATUS_PRINT_INTERVAL_MS = 60000;

void setup()
{
  Serial.begin(74880);
  if (!S_FS::begin())
  {
    Serial.println("main.cpp. Failed to mount LittleFS");
  }
  S_Mode::begin();
  S_NetWatch::begin();
  // SNTP запускаем до Wi-Fi: время придёт само, как только появится сеть
  S_Common::S_Common::startTimeSync();
  Serial.println("main.cpp. Trying to setup wifi");
  sWiFi.setIdleCallback([]() { devices.relayTimersLoop(); });
  sWiFi.connect();
  Serial.println("main.cpp. Trying to setup web server");
  webServerSetup();
  // Модули (реле, датчики) инициализируются здесь, а не в конструкторе. Должно быть раньше MQTT.
  devices.setupModules();
  Serial.println("main.cpp. Trying to setup MQTT");
  espClient.setTimeout(MQTT_CONNECT_TIMEOUT_MS); // TCP-подключение к брокеру: 2 с вместо 5
  sMQTT.init(&mqttClient, &devices);
  Serial.println("main.cpp. Trying to load OTA settings");
  S_OTA::loadConfig();
  Serial.println("main.cpp. Setup complete");
}

void loop()
{
  webServerLoop();
  sWiFi.WiFiLoop();
  // Сеть «зависла» при подключённом Wi-Fi — переподключение, в крайнем случае перезагрузка
  S_NetWatch::loop((WiFi.getMode() & WIFI_STA) && WiFi.status() == WL_CONNECTED);
  DeviceMode currentMode = S_Mode::getCurrentMode();

  static unsigned long lastStatusPrint = 0;
  if (millis() - lastStatusPrint >= STATUS_PRINT_INTERVAL_MS)
  {
    lastStatusPrint = millis();
    Serial.println("main.cpp. Current mode: " + String(currentMode));
  }

  // Реле, датчики, автоматика, тарифы — всегда, даже без Wi-Fi и MQTT
  devices.setMqttOnline(sMQTT.connected()); // для режима backup автоматики
  int deviceChanges = devices.loop();

  if (currentMode > MODE_CONFIG_MQTT)
  {
    sMQTT.loop();
    if (deviceChanges > 0)
      sMQTT.publish(false); // сразу сообщаем о переключении реле
  }
  if (currentMode == MODE_NORMAL)
    S_OTA::loop();

  // Короткая пауза вместо delay(500): веб и MQTT отвечают без задержки,
  // а Wi-Fi стек успевает отработать
  delay(10);
}
