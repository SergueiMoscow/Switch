#include "S_MQTT.h"
#include "S_NetWatch.h"

// Размер буфера PubSubClient (по умолчанию 256 байт — мало для JSON в топике state).
// #define MQTT_MAX_PACKET_SIZE в своём заголовке не работает: библиотека компилируется отдельно.
#define MQTT_BUFFER_SIZE 1024

void S_MQTT::init(PubSubClient* client, S_Devices* devicesPtr) {
    mqttClient = client;
    devices = devicesPtr;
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
            activeName = kv.key().c_str();
            found = true;
            break;
        }
    }

    if (found) {
        isConfigured = true; // конфиг есть — loop() будет переподключаться, даже если сейчас нет Wi-Fi
        setServer();
        setRootTopic();
        connect();
        S_Mode::clearConfigMQTTMode("MQTT config loaded");
        Serial.println("MQTT settings loaded successfully");
    } else {
        Serial.println("No active MQTT configuration found");
    }
}

bool S_MQTT::loadActiveConfig(const JsonObject& obj) {
    // Объект целиком не печатаем: в нём пароль
    if (obj["Active"].as<int>() == 1) {
        activeConfig.server = obj["Server"] | "";
        activeConfig.port = obj["Port"] | 1883;
        activeConfig.user = obj["User"] | "";
        activeConfig.password = obj["Password"] | "";
        activeConfig.periodSec = obj["Period"] | 10;
        activeConfig.active = true;
        activeConfig.discovery = obj["Discovery"] | true;
        activeConfig.discoveryPrefix = obj["DiscoveryPrefix"] | "homeassistant";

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
    S_NetWatch::noteOk(); // пришло сообщение — сеть жива

    if (topicStr.endsWith("/set/time")) {
        DynamicJsonDocument doc(1024);
        DeserializationError error = deserializeJson(doc, message);
        if (!error && doc.containsKey("unixtime")) {
            time_t unixTime = doc["unixtime"].as<long>();
            // Ручная установка; SNTP при следующей синхронизации её поправит
            if (S_Common::S_Common::setUnixTime(unixTime)) {
                Serial.println("Time set to: " + S_Common::S_Common::getTime());
            }
        } else {
            Serial.println("Failed to parse time JSON or no unixtime field");
        }
    } else if (!topicStr.startsWith(sMQTT.getRootTopic())) {
        sMQTT.onHomeAssistantStatus(topicStr, message);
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
    mqttClient->setSocketTimeout(MQTT_SOCKET_TIMEOUT_SEC);
    if (!mqttClient->setBufferSize(MQTT_BUFFER_SIZE)) {
        Serial.println("Failed to allocate MQTT buffer");
    }
    mqttClient->setCallback(callback);
}

void S_MQTT::reload() {
    Serial.println("S_MQTT.cpp: reloading config");
    if (mqttClient->connected()) {
        // При штатном отключении брокер LWT не публикует — сообщаем сами
        mqttClient->publish(getStatusTopic().c_str(), "offline", true);
        mqttClient->disconnect();
    }
    isConfigured = false;
    activeName = "";
    activeConfig = MQTTConfig();
    activeConfig.periodSec = 10;
    lastTryConnect = millis() - RETRY_MIN_MS; // подключаемся сразу
    retryDelay = RETRY_MIN_MS;
    lastPublished = 0;
    loadConfig();
}

void S_MQTT::connect() {
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("WiFi not connected, skipping MQTT connect");
        return;
    }
    lastTryConnect = millis();

    // Имя сервера разрешаем сами с коротким таймаутом и подключаемся по IP:
    // иначе PubSubClient ждал бы DNS со стандартным таймаутом
    IPAddress ip;
    if (!ip.fromString(activeConfig.server) &&
        !WiFi.hostByName(activeConfig.server.c_str(), ip, MQTT_CONNECT_TIMEOUT_MS)) {
        Serial.println("MQTT: can't resolve " + activeConfig.server);
        retryDelay = min(retryDelay * 2, RETRY_MAX_MS);
        return;
    }
    mqttClient->setServer(ip, activeConfig.port);

    String clientId = WiFi.macAddress();
    String user = activeConfig.user.isEmpty() ? "user" : activeConfig.user;
    String password = activeConfig.password.isEmpty() ? "pass" : activeConfig.password;

    Serial.printf("Connecting to MQTT %s (%s) with ID: %s, User: %s\n", activeConfig.server.c_str(),
                  ip.toString().c_str(), clientId.c_str(), user.c_str());
    String statusTopic = getStatusTopic();
    if (mqttClient->connect(clientId.c_str(), user.c_str(), password.c_str(), statusTopic.c_str(), 0, true,
                            "offline")) {
        retryDelay = RETRY_MIN_MS;
        mqttClient->publish(statusTopic.c_str(), "online", true);
        if (activeConfig.discovery) {
            publishDiscovery();
            // HA после перезапуска публикует сюда "online" — тогда повторим discovery
            mqttClient->subscribe((activeConfig.discoveryPrefix + "/status").c_str());
        }
        publish(false);
        String subscribeString = getSubscribeString();
        Serial.println("Subscribing to: " + subscribeString);
        mqttClient->subscribe(subscribeString.c_str());
        publishStartupInfo();
    } else {
        retryDelay = min(retryDelay * 2, RETRY_MAX_MS);
        Serial.printf("Failed to connect to MQTT, state: %d, next try in %lu s\n", mqttClient->state(),
                      retryDelay / 1000);
    }
}

String S_MQTT::getSubscribeString() {
    return rootTopic + SUBSCRIBE_POSTFIX + "/#";
}

void S_MQTT::setRootTopic() {
    S_JsonSettings globalSettings;
    if (!globalSettings.setSettingsFile(GLOBAL_SETTINGS_FILE)) {
        // Как и раньше: без global.json топик не настроен
        S_Mode::setConfigMQTTMode("No valid global.json");
    }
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


void S_MQTT::publish(bool force) {
    if (!mqttClient->connected() && !force) return;

    // Подтверждаем доступность каждый раз: при переподключении с тем же ID брокер может
    // опубликовать LWT "offline" старой сессии уже после нашего "online"
    mqttClient->publish(getStatusTopic().c_str(), "online", true);

    String publishTopic = rootTopic + "state";
    DynamicJsonDocument devicesDoc = devices->getJsonAllValuesForPublish();
    JsonObject devicesValues = devicesDoc.as<JsonObject>();
    String payload;
    serializeJson(devicesValues, payload);
    Serial.println("Publishing: " + publishTopic + " " + payload);
    if (mqttClient->publish(publishTopic.c_str(), payload.c_str(), true)) {
        publishFailures = 0;
        S_NetWatch::noteOk();
    } else {
        Serial.println("MQTT publish failed (payload " + String(payload.length()) + " bytes)");
        if (mqttClient->connected() && ++publishFailures >= MAX_PUBLISH_FAILURES) {
            Serial.println("MQTT: connection seems stuck, reconnecting");
            publishFailures = 0;
            mqttClient->disconnect();
            lastTryConnect = millis() - retryDelay; // переподключиться в следующем loop()
            return;
        }
    }

    DynamicJsonDocument relaysDoc = devices->getJsonRelayValuesForPublish();
    JsonObject relayValues = relaysDoc.as<JsonObject>();
    for (JsonPair kv : relayValues) {
        String topic = rootTopic + kv.key().c_str();
        String value = kv.value().as<String>();
        mqttClient->publish(topic.c_str(), value.c_str(), true);
    }

    // Автоматика: <root><реле>/mode и <root><реле>/auto (JSON с порогами и состоянием)
    DynamicJsonDocument autoDoc = devices->getJsonAutoForPublish();
    for (JsonPair kv : autoDoc.as<JsonObject>()) {
        String base = rootTopic + kv.key().c_str();
        String mode = kv.value()["mode"].as<String>();
        mqttClient->publish((base + "/mode").c_str(), mode.c_str(), true);
        String autoPayload;
        serializeJson(kv.value(), autoPayload);
        mqttClient->publish((base + "/auto").c_str(), autoPayload.c_str(), true);
    }

    // Таймеры: <root><реле>/max_on (секунды, 0 = без ограничения), <root><реле>/timer (осталось секунд)
    DynamicJsonDocument timersDoc(384);
    devices->getRelays().timersToJson(timersDoc.to<JsonObject>());
    for (JsonPair kv : timersDoc.as<JsonObject>()) {
        String base = rootTopic + kv.key().c_str();
        mqttClient->publish((base + "/max_on").c_str(), kv.value()["max_on"].as<String>().c_str(), true);
        mqttClient->publish((base + "/timer").c_str(), kv.value()["left"].as<String>().c_str(), true);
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

// Только связь с брокером и периодическая публикация.
// Опрос датчиков и автоматика — в S_Devices::loop(), они работают и без MQTT.
void S_MQTT::loop() {
    unsigned long curMillis = millis();
    if (isConfigured && !mqttClient->connected() && curMillis - lastTryConnect >= retryDelay) {
        connect();
    }
    if (discoveryPending && mqttClient->connected()) {
        discoveryPending = false;
        publishDiscovery();
        publish(false); // HA только что подписался — сразу отдаём состояние
    }
    if (mqttClient->connected() && curMillis - lastPublished >= activeConfig.periodSec * 1000UL) {
        Serial.println("S_MQTT.cpp loop publishing: " + S_Common::S_Common::getTime());
        publish(false);
        lastPublished = curMillis;
    }
    mqttClient->loop();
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
