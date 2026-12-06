#ifndef _S_MQTT_
#define _S_MQTT_

#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESP8266WiFi.h>
#include <PubSubClient.h>
#include "S_JsonSettings.h"
#include "S_FS.h"
#include "S_Devices.h"
#include "S_Common.h"
#include <ESP8266HTTPClient.h>

#define MQTT_SETTINGS_FILE "/mqtt.json"
#define GLOBAL_SETTINGS_FILE "/global.json"
#define SUBSCRIBE_POSTFIX "set"
// Таймауты соединения с брокером (по умолчанию 5 с на TCP и 15 с на ответ брокера)
#define MQTT_CONNECT_TIMEOUT_MS 2000
#define MQTT_SOCKET_TIMEOUT_SEC 2

struct MQTTConfig {
    String server;
    uint16_t port;
    String user;
    String password;
    uint16_t periodSec;
    bool active;
    bool discovery = true;                   // Home Assistant MQTT Discovery
    String discoveryPrefix = "homeassistant";
};

class S_MQTT {
private:
    PubSubClient* mqttClient;
    S_Devices* devices;
    MQTTConfig activeConfig;
    unsigned long lastPublished = 0;
    unsigned long lastTryConnect = 0;
    // Пауза между попытками подключения: растёт от MIN до MAX, пока сервер недоступен.
    // Каждая попытка блокирует loop (до ~2 с), поэтому частые попытки тормозили бы веб.
    static const unsigned long RETRY_MIN_MS = 5000;
    static const unsigned long RETRY_MAX_MS = 120000;
    unsigned long retryDelay = RETRY_MIN_MS;
    bool isConfigured = false;
    String rootTopic;
    String activeName; // имя активного конфига (ключ в mqtt.json)
    bool discoveryPending = false;
    // Публикации подряд не проходят при «живом» соединении — сокет завис, рвём его
    int publishFailures = 0;
    static const int MAX_PUBLISH_FAILURES = 2;

    // Home Assistant MQTT Discovery (S_MQTT_Discovery.cpp)
    void publishDiscovery();
    bool publishConfig(const String& component, const String& objectId, JsonDocument& doc);

    void loadConfig();
    void setRootTopic();
    void setServer();
    bool loadActiveConfig(const JsonObject& obj);

public:
    void init(PubSubClient* client, S_Devices* devices);
    void publish(bool force = false);
    void publish(const String& topic, const String& payload); // Новая перегрузка
    void loop();
    String getSubscribeString();
    void connect();
    void publishStartupInfo();
    // Топик доступности: "online", а при обрыве брокер публикует "offline" (LWT)
    String getStatusTopic() const { return rootTopic + "status"; }
    // HA перезапустился (<prefix>/status = online) — заново отправить описания сущностей
    void onHomeAssistantStatus(const String& topic, const String& payload);
    void requestDiscovery() { discoveryPending = true; }

    // Перечитать mqtt.json и global.json и переподключиться (после правки из веба)
    void reload();
    // Для веб-интерфейса
    bool configured() const { return isConfigured; }
    bool connected() { return mqttClient && mqttClient->connected(); }
    int state() { return mqttClient ? mqttClient->state() : -1; }
    const String& getActiveName() const { return activeName; }
    const MQTTConfig& getActiveConfig() const { return activeConfig; }
    const String& getRootTopic() const { return rootTopic; }
};

#endif
