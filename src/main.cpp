// https://kotyara12.ru/sitemap/
#include <Arduino.h>
#include "S_FS.h"
#include "S_Mode.h"
#include "S_Web.h"
#include "S_WiFi.h"
#include "S_MQTT.h"
#include "S_Common.h"
#include "S_OTA.h"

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
  Serial.println("main.cpp. Trying to setup wifi");
  sWiFi.connect();
  Serial.println("main.cpp. Trying to setup web server");
  webServerSetup();
  // Модули (реле, датчики) инициализируются здесь, а не в конструкторе. Должно быть раньше MQTT.
  devices.setupModules();
  Serial.println("main.cpp. Trying to setup MQTT");
  sMQTT.init(&mqttClient, &devices);
  Serial.println("main.cpp. Trying to set setUTime");
  S_Common::S_Common::setUTime();
  Serial.println("main.cpp. Trying to load OTA settings");
  S_OTA::loadConfig();
  Serial.println("main.cpp. Setup complete");
}

void loop()
{
  webServerLoop();
  sWiFi.WiFiLoop();
  DeviceMode currentMode = S_Mode::getCurrentMode();

  static unsigned long lastStatusPrint = 0;
  if (millis() - lastStatusPrint >= STATUS_PRINT_INTERVAL_MS)
  {
    lastStatusPrint = millis();
    Serial.println("main.cpp. Current mode: " + String(currentMode));
  }

  // Реле, датчики, автоматика, тарифы — всегда, даже без Wi-Fi и MQTT
  int deviceChanges = devices.loop();

  if (currentMode > MODE_CONFIG_MQTT)
  {
    sMQTT.loop();
    if (deviceChanges > 0)
      sMQTT.publish(false); // сразу сообщаем о переключении реле
  }
  if (currentMode == MODE_NORMAL)
    S_OTA::loop();
  if (currentMode > MODE_CONFIG_WIFI)
    S_Common::commonLoop();

  // Короткая пауза вместо delay(500): веб и MQTT отвечают без задержки,
  // а Wi-Fi стек успевает отработать
  delay(10);
}
