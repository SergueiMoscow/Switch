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

struct MQTTConfig {
    String server;
    uint16_t port;
    String user;
    String password;
    uint16_t periodSec;
    bool active;
};

class S_MQTT {
private:
    PubSubClient* mqttClient;
    S_Devices* devices;
    MQTTConfig activeConfig;
    unsigned long lastPublished = 0;
    unsigned long lastTryConnect = 0;
    bool isConfigured = false;
    String rootTopic;
    String activeName; // имя активного конфига (ключ в mqtt.json)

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
