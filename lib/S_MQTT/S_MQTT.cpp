#include "S_MQTT.h"

// Размер буфера PubSubClient (по умолчанию 256 байт — мало для JSON в топике state).
// #define MQTT_MAX_PACKET_SIZE в своём заголовке не работает: библиотека компилируется отдельно.
#define MQTT_BUFFER_SIZE 1024

// Статическая обёртка для передачи в processAutomation
static S_MQTT* mqttInstance = nullptr;
static void publishWrapper(const String& subtopic, const String& payload) {
    if (mqttInstance) {
        mqttInstance->publishSub(subtopic, payload);
    }
}

void S_MQTT::init(PubSubClient* client, S_Devices* devicesPtr) {
    mqttClient = client;
    devices = devicesPtr;
    mqttInstance = this; // Устанавливаем глобальный указатель
    Serial.println("S_MQTT.cpp: Initializing...");
    loadConfig();
}

void S_MQTT::loadConfig() {
    S_FS fs;
    Serial.println("S_MQTT.cpp: Reading MQTT settings from " MQTT_SETTINGS_FILE);

    if (!fs.exists(MQTT_SETTINGS_FILE)) {
        S_Mode::setConfigMQTTMode("No MQTT settings found");
        return;
    }

    DynamicJsonDocument doc = S_FS::readJsonFileDynamic(MQTT_SETTINGS_FILE);
    if (doc.isNull()) {
        Serial.println("Failed to load MQTT settings");
        return;
    }

    bool found = false;
    for (JsonPair kv : doc.as<JsonObject>()) {
        JsonObject settings = kv.value().as<JsonObject>();
        Serial.printf("Found MQTT config: %s\n", kv.key().c_str());
        if (loadActiveConfig(settings)) {
            found = true;
            break;
        }
    }

    if (found) {
        isConfigured = true; // конфиг есть — loop() будет переподключаться, даже если сейчас нет Wi-Fi
        setServer();
        setRootTopic();
        connect();
        Serial.println("MQTT settings loaded successfully");
    } else {
        Serial.println("No active MQTT configuration found");
    }
}

bool S_MQTT::loadActiveConfig(const JsonObject& obj) {
    Serial.println("loadActiveConfig: Raw JSON object: ");
    serializeJson(obj, Serial);
    Serial.println();
    Serial.print("Object Active: ");
    Serial.println(obj["Active"].as<String>());

    if (obj["Active"].as<int>() == 1) {
        activeConfig.server = obj["Server"] | "";
        activeConfig.port = obj["Port"] | 1883;
        activeConfig.user = obj["User"] | "";
        activeConfig.password = obj["Password"] | "";
        activeConfig.periodSec = obj["Period"] | 10;
        activeConfig.active = true;

        if (activeConfig.periodSec < 10) {
            activeConfig.periodSec = 10;
        }
        Serial.printf("Loaded active MQTT config: %s, Port: %d, Period: %d\n",
                      activeConfig.server.c_str(), activeConfig.port, activeConfig.periodSec);
        return true;
    }
    return false;
}

void sendFileToServer(const String& url, const String& secretKey, const String& topic, const String& filename) {
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("WiFi not connected, cannot send file");
        return;
    }

    HTTPClient http;
    WiFiClient client;

    // Настраиваем POST-запрос
    http.begin(client, url);
    http.addHeader("Content-Type", "multipart/form-data; boundary=----WebKitFormBoundary7MA4YWxkTrZu0gW");

    // Формируем тело multipart/form-data
    String boundary = "----WebKitFormBoundary7MA4YWxkTrZu0gW";
    String body = "";

    // Поле topic
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"topic\"\r\n\r\n";
    body += topic + "\r\n";

    // Поле secret_key
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"secret_key\"\r\n\r\n";
    body += secretKey + "\r\n";

    // Поле file
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"file\"; filename=\"" + filename + "\"\r\n";
    body += "Content-Type: application/json\r\n\r\n";

    // Читаем файл devices.json из SPIFFS
    // File file = SPIFFS.open("/" + filename, "r");
    // if (!file) {
    //     Serial.println("Failed to open file: " + filename);
    //     http.end();
    //     return;
    // }

    // Добавляем содержимое файла в тело запроса
    String fileContent = S_FS::readFile(filename.c_str());
    // file.close();
    body += fileContent + "\r\n";
    body += "--" + boundary + "--\r\n";

    // Отправляем запрос
    int httpCode = http.POST(body);
    if (httpCode > 0) {
        String response = http.getString();
        Serial.println("HTTP Response code: " + String(httpCode));
        Serial.println("Response: " + response);
    } else {
        Serial.println("HTTP POST failed, error: " + String(http.errorToString(httpCode)));
    }

    http.end();
}

void callback(char* topic, byte* msg, unsigned int len) {
    extern S_Devices devices;
    extern S_MQTT sMQTT;

    String topicStr = String(topic);
    Serial.println("Callback: " + topicStr + ": ");

    if (!msg || len == 0) {
        Serial.println("Invalid message received");
        return;
    }

    // payload не заканчивается нулём — копируем ровно len байт
    String message;
    message.reserve(len);
    for (unsigned int i = 0; i < len; i++) {
        message += (char)msg[i];
    }
    Serial.println("Callback: " + topicStr + ": " + message);

    if (topicStr.endsWith("/set/time")) {
        DynamicJsonDocument doc(1024);
        DeserializationError error = deserializeJson(doc, message);
        if (!error && doc.containsKey("unixtime")) {
            time_t unixTime = doc["unixtime"].as<long>();
            setTime(unixTime);
            S_Common::S_Common::timeSynced = true;
            Serial.println("Time set to: " + String(unixTime));
        } else {
            Serial.println("Failed to parse time JSON or no unixtime field");
        }
    } else if (topicStr.endsWith("/set/sendFile")) {
        DynamicJsonDocument doc(1024);
        DeserializationError error = deserializeJson(doc, message);
        if (error) {
            Serial.println("Failed to parse sendFile JSON: " + String(error.c_str()));
            return;
        }

        String filename = doc["filename"] | "";
        String url = doc["url"] | "";
        String secretKey = doc["secret_key"] | "";

        if (filename.isEmpty() || url.isEmpty() || secretKey.isEmpty()) {
            Serial.println("Invalid sendFile message: missing filename, url, or secret_key");
            return;
        }

        Serial.println("Sending file " + filename + " to " + url + " with secret_key: " + secretKey);
        sendFileToServer(url, secretKey, topicStr.substring(0, topicStr.lastIndexOf("/set/sendFile")), filename);
    } else {
        devices.callback(topicStr, message);
        sMQTT.publish(false);
    }
}

void S_MQTT::setServer() {
    if (activeConfig.server.isEmpty()) {
        Serial.println("MQTT Server is not configured");
        return;
    }
    Serial.printf("Setting MQTT server: %s, Port: %d\n", activeConfig.server.c_str(), activeConfig.port);
    mqttClient->setServer(activeConfig.server.c_str(), activeConfig.port);
    mqttClient->setKeepAlive(60);
    if (!mqttClient->setBufferSize(MQTT_BUFFER_SIZE)) {
        Serial.println("Failed to allocate MQTT buffer");
    }
    mqttClient->setCallback(callback);
}

void S_MQTT::connect() {
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("WiFi not connected, skipping MQTT connect");
        return;
    }

    String clientId = WiFi.macAddress();
    String user = activeConfig.user.isEmpty() ? "user" : activeConfig.user;
    String password = activeConfig.password.isEmpty() ? "pass" : activeConfig.password;

    Serial.printf("Connecting to MQTT with ID: %s, User: %s\n", clientId.c_str(), user.c_str());
    if (lastTryConnect == 0 || millis() - lastTryConnect > 10000UL) {
        if (mqttClient->connect(clientId.c_str(), user.c_str(), password.c_str())) {
            publish(false);
            String subscribeString = getSubscribeString();
            Serial.println("Subscribing to: " + subscribeString);
            mqttClient->subscribe(subscribeString.c_str());
            publishStartupInfo();
        } else {
            Serial.printf("Failed to connect to MQTT, state: %d\n", mqttClient->state());
        }
        lastTryConnect = millis();
    }
}

String S_MQTT::getSubscribeString() {
    return rootTopic + SUBSCRIBE_POSTFIX + "/#";
}

void S_MQTT::setRootTopic() {
    globalSettings.setSettingsFile(GLOBAL_SETTINGS_FILE);
    String object = globalSettings.getSetting("object", "default");
    String room = globalSettings.getSetting("room", "default");
    String device = globalSettings.getSetting("device", "default");
    rootTopic = object + "/" + room + "/" + device + "/";
    Serial.println("Root topic set to: " + rootTopic);
}

void S_MQTT::publish(const String& topic, const String& payload) {
    if (!mqttClient->connected()) return;
    if (!mqttClient->publish(topic.c_str(), payload.c_str(), true)) {
        Serial.println("MQTT publish failed: " + topic);
    }
}

void S_MQTT::publishSub(const String& subtopic, const String& payload) {
    publish(rootTopic + subtopic, payload);
}

void S_MQTT::publish(bool force) {
    if (!mqttClient->connected() && !force) return;

    String publishTopic = rootTopic + "state";
    DynamicJsonDocument devicesDoc = devices->getJsonAllValuesForPublish();
    JsonObject devicesValues = devicesDoc.as<JsonObject>();
    String payload;
    serializeJson(devicesValues, payload);
    Serial.println("Publishing: " + publishTopic + " " + payload);
    if (!mqttClient->publish(publishTopic.c_str(), payload.c_str(), true)) {
        Serial.println("MQTT publish failed (payload " + String(payload.length()) + " bytes)");
    }

    DynamicJsonDocument relaysDoc = devices->getJsonRelayValuesForPublish();
    JsonObject relayValues = relaysDoc.as<JsonObject>();
    for (JsonPair kv : relayValues) {
        String topic = rootTopic + kv.key().c_str();
        String value = kv.value().as<String>();
        mqttClient->publish(topic.c_str(), value.c_str(), true);
    }

    DynamicJsonDocument sensorsDoc = devices->getJsonSensorValuesForPublish();
    JsonObject sensorValues = sensorsDoc.as<JsonObject>();
    if (!sensorValues.isNull()) {
        for (JsonPair deviceKv : sensorValues) {
            String deviceName = deviceKv.key().c_str();
            JsonObject sensors = deviceKv.value().as<JsonObject>();
            for (JsonPair sensorKv : sensors) {
                String sensorName = sensorKv.key().c_str();
                String topic = rootTopic + deviceName + "/" + sensorName;
                String value = sensorKv.value().as<String>();
                mqttClient->publish(topic.c_str(), value.c_str(), true);
            }
        }
    } else {
        Serial.println("S_MQTT.cpp: No sensor data available");
    }
}

void S_MQTT::loop() {
    unsigned long curMillis = millis();
    if (max(curMillis, lastPublished) - min(curMillis, lastPublished) >= activeConfig.periodSec * 1000UL)
    {
        if (isConfigured && !mqttClient->connected()) {
            Serial.println("MQTT not connected, attempting to reconnect");
            connect();
        }
        S_Common::S_Common::getUTime();
        if (mqttClient->connected()) {
            Serial.println("S_MQTT.cpp loop publishing: " + S_Common::S_Common::getTime());
            DynamicJsonDocument sensorValues = devices->getJsonSensorValuesForPublish();
            DynamicJsonDocument relayValues = devices->getJsonRelayValuesForPublish();
            int automationResult = devices->processAutomation(sensorValues, relayValues, publishWrapper);
            if (automationResult > 0) {
                Serial.println("Automation triggered " + String(automationResult) + " changes");
            }
            publish(false);
            lastPublished = curMillis;
        }
    }
    mqttClient->loop();
    if (devices->loop() > 0) {
        publish(false);
    }
}

bool S_MQTT::sendTimeRequest() {
    String publishTopic = rootTopic + "gettime";
    mqttClient->publish(publishTopic.c_str(), "", false);
    return now() > getBuildUnixTime();
}

void S_MQTT::publishStartupInfo() {
    if (!mqttClient->connected()) {
        Serial.println("MQTT not connected, skipping publishStartupInfo");
        return;
    }
    String devicesFile = "/devices.json";
    // Отправляем базовую информацию
    DynamicJsonDocument basicDoc(256); // Маленький буфер для базовых данных
    JsonObject basicRoot = basicDoc.to<JsonObject>();
    basicRoot["IP"] = WiFi.localIP().toString();
    basicRoot["topic"] = rootTopic;
    basicRoot["online"] = millis() % 1000;

    String basicPayload;
    serializeJson(basicRoot, basicPayload);
    String startupTopic = rootTopic + "startup";
    Serial.println("Publishing basic info to: " + startupTopic);
    Serial.println("Payload: " + basicPayload);
    mqttClient->publish(startupTopic.c_str(), basicPayload.c_str(), true);

    S_FS fs;
    // Отправляем devices отдельно
    // Не отправляем, т.к. может быть слишком большой для MQTT, будем отправлять по HTTP
    // Но могут быть проблемы, если плата за NAT.
    // if (fs.exists(devicesFile.c_str())) {
    //     File file = LittleFS.open(devicesFile, "r");
    //     if (file) {
    //         size_t devicesFileSize = file.size();
    //         file.close();

    //         DynamicJsonDocument devicesDoc = S_FS::readJsonFileDynamic(devicesFile.c_str());
    //         if (!devicesDoc.isNull()) {
    //             String devicesPayload;
    //             serializeJson(devicesDoc, devicesPayload);
    //             String devicesTopic = rootTopic + "startup/devices";
    //             Serial.println("Publishing devices to: " + devicesTopic);
    //             Serial.println("Payload: " + devicesPayload);
    //             mqttClient->publish(devicesTopic.c_str(), devicesPayload.c_str(), true);
    //         }
    //     }
    // }
}
