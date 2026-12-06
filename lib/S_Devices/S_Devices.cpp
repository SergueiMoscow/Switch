#include "S_Devices.h"

// Команды приходят в <root>set/... (см. SUBSCRIBE_POSTFIX в S_MQTT.h)
#define SET_TOPIC "set"

S_Devices::S_Devices() {
    dsInstance = nullptr;
    relayInstance = new S_Relay();
    dhtInstance = nullptr;
    mqInstance = nullptr;
    buzzerInstance = nullptr;
    dsInitialized = false;
    dhtInitialized = false;
    mqInitialized = false;
    buzzerInitialized = false;
    tariffInstance = new S_Tariff(relayInstance);
    triggerCount = 0;
    modulesInitialized = false;
    // setupModules() здесь НЕ вызывается: объект глобальный, конструктор
    // выполняется до setup() — до Serial.begin(), S_Mode::begin() и т.п.
    // Инициализация железа и чтение файлов — только из setup().
}

void S_Devices::setupModules() {
    if (modulesInitialized) {
        Serial.println("S_Devices::setupModules: already initialized, skipped");
        return;
    }
    modulesInitialized = true;
    S_FS fs;
    if (fs.exists("/devices.json")) {

        DynamicJsonDocument doc = S_FS::readJsonFileDynamic("/devices.json");
        if (doc.isNull()) {
            Serial.println("Error: Failed to parse devices.json");
            return;
        }

        Serial.println("Devices config parsed:");
        serializeJson(doc, Serial);
        Serial.println();

        JsonObject configObj = doc.as<JsonObject>();
        relayInstance->initRelays(configObj);
        relayInstance->loadState();

        for (JsonPair kv : configObj) {
            JsonObject device = kv.value().as<JsonObject>();
            String type = device["type"] | "";
            if (type == "DS18B20" && !dsInitialized) {
                initDS18B20(device);
                dsInitialized = true;
            } else if (type == "DHT" && !dhtInitialized) {
                initDHT(device);
                dhtInitialized = true;
            } else if (type == "MQ" && !mqInitialized) {
                if (analogInUse) {
                    Serial.println("MQ skipped: A0 is already used");
                    continue;
                }
                analogInUse = true;
                initMQ(device);
                mqInitialized = true;
            } else if (type == "Buzzer" && !buzzerInitialized) {
                initBuzzer(device);
                buzzerInitialized = true;
            } else if (type == "Button") {
                S_Button::Config b;
                String pin = device["pin"] | "";
                b.pin = pin.length() ? S_Common::getPin(pin) : -1;
                b.name = device["name"] | "Button";
                b.relay = device["relay"] | "";
                b.pressedLow = String(device["pressed"] | "LOW") != "HIGH";
                b.toggle = String(device["mode"] | "toggle") != "switch";
                if (relayInstance->indexOf(b.relay) < 0 || !buttons.add(b)) {
                    Serial.println("Button " + b.name + ": wrong pin or relay '" + b.relay + "', skipped");
                }
            } else if (type == "Pressure" && pressureInstance == nullptr) {
                initPressure(device);
            } else if (type == "Relay") {
                String relayName = device["name"] | "";
                if (device.containsKey("auto")) {
                    autoCtl.add(relayName, device["auto"].as<JsonObjectConst>());
                    continue;
                }
                if (autoCtl.addFromTriggers(relayName, device["triggers"].as<JsonArrayConst>())) {
                    continue;
                }
                JsonArray triggersArray = device["triggers"];
                for (JsonVariant v : triggersArray) {
                    if (triggerCount >= 8) break;
                    triggers[triggerCount].relayName = device["name"] | "";
                    triggers[triggerCount].device = v["device"] | "";
                    triggers[triggerCount].parameter = v["parameter"] | "";
                    triggers[triggerCount].condition = v["condition"] | "";
                    triggers[triggerCount].threshold = v["threshold"] | 0.0;
                    triggers[triggerCount].action = v["action"] | "";
                    triggers[triggerCount].active = v["active"] | true;
                    triggerCount++;
                }
            }
        }
        autoCtl.loadState();
        Serial.println("Initialized " + String(autoCtl.count()) + " thermostats, " + String(triggerCount) +
                       " other automation triggers");
    } else {
        S_Mode::setConfigMQTTMode("No devices.json found");
        return;
    }
    if (fs.exists("/tariffs.json")) {
        DynamicJsonDocument tariffDoc = S_FS::readJsonFileDynamic("/tariffs.json");
        if (!tariffDoc.isNull()) {
            Serial.println("Tariffs config parsed:");
            serializeJson(tariffDoc, Serial);
            Serial.println();
            tariffInstance->setup(tariffDoc.as<JsonObject>());
        } else {
            Serial.println("Error: Failed to parse tariffs.json");
        }
    }

}

void S_Devices::initDS18B20(const JsonObject& device) {
    Serial.println("S_Devices::initDS18B20 starting for device:");
    serializeJson(device, Serial);
    Serial.println();

    dsConfig.pin = device["pin"] | "";
    dsConfig.name = device["name"] | "DS18B20_Default";
    int pin = S_Common::getPin(dsConfig.pin);
    dsInstance = &S_DS::getInstance(pin);

    JsonArray sensors = device["sensors"].as<JsonArray>();
    dsConfig.sensorCount = min(int(sensors.size()), S_DS::MAX_SENSORS);
    for (int i = 0; i < dsConfig.sensorCount; i++) {
        dsConfig.sensors[i].name = sensors[i]["name"] | "";
        dsConfig.sensors[i].description = sensors[i]["description"] | "";
        dsConfig.sensors[i].address = sensors[i]["address"] | "";
    }

    Serial.println("S_Devices::initDS18B20 completed, dsInstance: " + String((unsigned long)dsInstance, HEX));
}

void S_Devices::initDHT(const JsonObject& device) {
    Serial.println("S_Devices::initDHT starting for device:");
    serializeJson(device, Serial);
    Serial.println();

    dhtConfig.pin = device["pin"] | "";
    dhtConfig.name = device["name"] | "DHT_Default";
    dhtConfig.description = device["description"] | "";
    int pin = S_Common::getPin(dhtConfig.pin);
    dhtInstance = new S_DHT(pin, DHT22);
    dhtInstance->begin();

    Serial.println("S_Devices::initDHT completed on pin " + String(pin));
}

void S_Devices::initMQ(const JsonObject& device) {
    Serial.println("S_Devices::initMQ starting for device:");
    serializeJson(device, Serial);
    Serial.println();

    mqConfig.pin = device["pin"] | "";
    mqConfig.name = device["name"] | "MQ_Default";
    mqConfig.description = device["description"] | "";
    int pin = S_Common::getPin(mqConfig.pin);
    mqInstance = new S_MQ(pin);
    mqInstance->begin();
    mqInstance->calibrate();

    Serial.println("S_Devices::initMQ completed on pin " + String(pin));
}

void S_Devices::initBuzzer(const JsonObject& device) {
    Serial.println("S_Devices::initBuzzer starting for device:");
    serializeJson(device, Serial);
    Serial.println();

    buzzerConfig.pin = device["pin"] | "";
    buzzerConfig.name = device["name"] | "Buzzer_Default";
    int pin = S_Common::getPin(buzzerConfig.pin);
    buzzerInstance = new S_Buzzer(pin);
    buzzerInstance->begin();

    JsonArray triggers = device["triggers"].as<JsonArray>();
    buzzerConfig.triggerCount = min(int(triggers.size()), 3);
    for (int i = 0; i < buzzerConfig.triggerCount; i++) {
        buzzerConfig.triggers[i].device = triggers[i]["device"] | "";
        buzzerConfig.triggers[i].parameter = triggers[i]["parameter"] | "";
        buzzerConfig.triggers[i].condition = triggers[i]["condition"] | "";
        buzzerConfig.triggers[i].threshold = triggers[i]["threshold"] | 0.0;
    }

    Serial.println("S_Devices::initBuzzer completed on pin " + String(pin));
}

void S_Devices::initPressure(const JsonObject& device) {
    if (analogInUse) {
        Serial.println("Pressure sensor skipped: A0 is already used");
        return;
    }
    analogInUse = true;
    pressureName = device["name"] | "Pressure";
    pressureInstance = new S_Pressure(S_Common::getPin(device["pin"] | "A0"), device);
}

float S_Devices::getTemperature(const String& deviceName, const String& sensorName) {
    JsonVariantConst value = sensorCache[deviceName][sensorName];
    if (value.isNull()) {
        Serial.println("Device " + deviceName + " / sensor " + sensorName + " not found");
        return NAN;
    }
    return value.as<float>();
}

DynamicJsonDocument S_Devices::getJsonRelayValuesForPublish() {
    return relayInstance->getJsonRelayValuesForPublish();
}

// Опрос железа. DS18B20 блокирует ~750 мс, поэтому вызывается только из loop() по таймеру.
void S_Devices::readSensors() {
    sensorCache.clear();
    JsonObject result = sensorCache.to<JsonObject>();

    if (dsInitialized && dsInstance != nullptr) {
        dsInstance->requestTemperatures();
        JsonObject sensorValues = result.createNestedObject(dsConfig.name);
        bool missing = false;
        for (int i = 0; i < dsConfig.sensorCount; i++) {
            const String& address = dsConfig.sensors[i].address;
            float t = address.isEmpty() ? dsInstance->getTempByIndex(i) : dsInstance->getTempByAddress(address);
            if (isnan(t)) missing = true;
            sensorValues[dsConfig.sensors[i].name] = t;
        }
        // Датчик пропал или подключён после старта — ищем заново к следующему опросу
        if (missing || dsInstance->getSensorsCount() < dsConfig.sensorCount) {
            dsInstance->scan();
        }
    }

    if (dhtInitialized && dhtInstance != nullptr) {
        dhtInstance->read();
        // Последнее удачное чтение старше минуты — показания устарели
        bool fresh = dhtInstance->isFresh(60000);
        JsonObject dhtValues = result.createNestedObject(dhtConfig.name);
        dhtValues["temperature"] = fresh ? dhtInstance->getTemperature() : NAN;
        dhtValues["humidity"] = fresh ? dhtInstance->getHumidity() : NAN;
    }

    if (pressureInstance != nullptr) {
        pressureInstance->read();
        JsonObject values = result.createNestedObject(pressureName);
        float p = pressureInstance->getPressure();
        values["pressure"] = isnan(p) ? NAN : roundf(p * 100) / 100;
        values["voltage"] = roundf(pressureInstance->getVoltage() * 100) / 100;
    }

    if (mqInitialized && mqInstance != nullptr) {
        mqInstance->read();
        JsonObject mqValues = result.createNestedObject(mqConfig.name);
        mqValues["gas_raw"] = mqInstance->getRawValue();
        mqValues["gas_ppm"] = mqInstance->getPPM();
    }

    if (sensorCache.overflowed()) {
        Serial.println("S_Devices: sensorCache overflowed, increase its size");
    }
}

DynamicJsonDocument S_Devices::getJsonSensorValuesForPublish() {
    return sensorCache; // копия последних показаний, железо не трогаем
}

String S_Devices::getUnit(const String& deviceName, const String& parameter) const {
    if (dsInitialized && deviceName == dsConfig.name) return "°C"; // DS18B20: параметр = имя датчика
    if (parameter == "temperature") return "°C";
    if (parameter == "humidity") return "%";
    if (parameter == "gas_ppm") return "ppm";
    if (pressureInstance != nullptr && deviceName == pressureName) {
        if (parameter == "pressure") return pressureInstance->getUnit();
        if (parameter == "voltage") return "V";
    }
    return "";
}

void S_Devices::callback(const String& topic, const String& value) {
    // Всё, что после "/set/": "<реле>" или "<реле>/<параметр>"
    int setPos = topic.indexOf("/" SET_TOPIC "/");
    String rest = setPos >= 0 ? topic.substring(setPos + strlen(SET_TOPIC) + 2) : getDeviceNameFromTopic(topic);
    int slash = rest.indexOf('/');
    if (slash < 0) {
        relayCommand(rest, value, "mqtt");
        return;
    }
    String relay = rest.substring(0, slash);
    String param = rest.substring(slash + 1);
    bool ok = param == "mode"     ? setAutoMode(relay, value)
              : param == "max_on" ? setMaxOn(relay, value)
                                  : setAutoThreshold(relay, param, value.toFloat());
    if (!ok) {
        Serial.println("Automation command rejected: " + rest + " = " + value);
    }
}

bool S_Devices::relayCommand(const String& relay, const String& value, const String& source) {
    if (autoCtl.isControlling(relay)) {
        Serial.println("Relay " + relay + " is controlled by automation, command '" + value + "' from " + source +
                       " ignored");
        return false;
    }
    return relayInstance->command(relay, value, source);
}

bool S_Devices::setMaxOn(const String& relay, const String& value) {
    long sec = S_Relay::parseDuration(value);
    return sec >= 0 && relayInstance->setMaxOn(relay, (unsigned long)sec);
}

void S_Devices::sensorList(JsonArray out) const {
    auto add = [&](const String& device, const String& parameter) {
        JsonObject o = out.createNestedObject();
        o["device"] = device;
        o["parameter"] = parameter;
        o["unit"] = getUnit(device, parameter);
    };
    if (dsInitialized) {
        for (int i = 0; i < dsConfig.sensorCount; i++) add(dsConfig.name, dsConfig.sensors[i].name);
    }
    if (dhtInitialized) {
        add(dhtConfig.name, "temperature");
        add(dhtConfig.name, "humidity");
    }
    if (pressureInstance != nullptr) {
        add(pressureName, "pressure");
        add(pressureName, "voltage");
    }
    if (mqInitialized) {
        add(mqConfig.name, "gas_ppm");
        add(mqConfig.name, "gas_raw");
    }
}

bool S_Devices::setAutoMode(const String& relay, const String& mode) {
    if (!autoCtl.setMode(relay, mode)) return false;
    autoCtl.loop(sensorCache, relayInstance, mqttOnline); // применяем сразу, не ждём опроса
    return true;
}

bool S_Devices::setAutoThreshold(const String& relay, const String& key, float value) {
    if (!autoCtl.setThreshold(relay, key, value)) return false;
    autoCtl.loop(sensorCache, relayInstance, mqttOnline);
    return true;
}

bool S_Devices::setAuto(const String& relay, const String& mode, float onAt, float offAt) {
    if (!autoCtl.setThresholds(relay, onAt, offAt) || !autoCtl.setMode(relay, mode)) return false;
    autoCtl.loop(sensorCache, relayInstance, mqttOnline);
    return true;
}

DynamicJsonDocument S_Devices::getJsonAutoForPublish() {
    DynamicJsonDocument doc(1024);
    autoCtl.toJson(doc.to<JsonObject>());
    return doc;
}

String S_Devices::getDsInfo() {
    if (!dsInitialized || dsInstance == nullptr) return "";
    String info;
    for (int i = 0; i < dsInstance->getSensorsCount(); i++) {
        if (i > 0) info += ", ";
        info += dsInstance->getAddress(i);
    }
    return info.isEmpty() ? String("none found") : info;
}

const String& S_Devices::getDeviceNameFromTopic(const String& topic) {
    Serial.println("S_Devices.cpp: getDeviceNameFromTopic");
    static String result;
    int lastSlash = topic.lastIndexOf("/");
    result = topic.substring(lastSlash + 1);
    Serial.println("getDeviceNameFromTopic result: " + result);
    return result;
}

void S_Devices::buzzerLoop() {
    if (buzzerInitialized && buzzerInstance != nullptr) {
        bool shouldBeActive = false;
        for (int i = 0; i < buzzerConfig.triggerCount; i++) {
            BuzzerTrigger& trigger = buzzerConfig.triggers[i];
            float value = 0.0;

            if (trigger.device == mqConfig.name && mqInstance != nullptr) {
                if (trigger.parameter == "gas_ppm") value = mqInstance->getPPM();
                else if (trigger.parameter == "gas_raw") value = mqInstance->getRawValue();
            } else if (trigger.device == dhtConfig.name && dhtInstance != nullptr) {
                if (trigger.parameter == "temperature") value = dhtInstance->getTemperature();
                else if (trigger.parameter == "humidity") value = dhtInstance->getHumidity();
            }

            bool conditionMet = (trigger.condition == "above" && value > trigger.threshold) ||
                                (trigger.condition == "below" && value < trigger.threshold);
            if (conditionMet) {
                shouldBeActive = true;
                if (!buzzerInstance->isActive()) {
                    Serial.println("Buzzer trigger met: " + trigger.device + " " + trigger.parameter + " = " + String(value));
                }
                break;
            }
        }

        if (shouldBeActive && !buzzerInstance->isActive()) {
            buzzerInstance->on();
        } else if (!shouldBeActive && buzzerInstance->isActive()) {
            buzzerInstance->off();
        }
    }
}

void S_Devices::onButton(void* ctx, const String& relay, const String& value, const String& source) {
    S_Devices* self = static_cast<S_Devices*>(ctx);
    String command = value;
    if (command == "toggle") {
        int i = self->relayInstance->indexOf(relay);
        if (i < 0) return;
        command = self->relayInstance->isOn(i) ? "off" : "on";
    }
    if (self->relayCommand(relay, command, source)) self->buttonChanges++;
}

int S_Devices::loop() {
    relayInstance->loop();
    buttonChanges = 0;
    buttons.loop(onButton, this);
    // Выключения по таймеру (в том числе сработавшие внутри relayTimersLoop())
    int changes = 0;
    for (int i = 0; i < relayInstance->count(); i++) {
        if (relayInstance->takeExpired(i)) {
            autoCtl.maxOnReached(relayInstance->get(i).name);
            changes++;
        }
    }

    unsigned long nowMs = millis();
    if (!sensorsEverRead || nowMs - lastSensorRead >= SENSOR_READ_INTERVAL_MS) {
        lastSensorRead = nowMs;
        sensorsEverRead = true;
        readSensors();
        changes += autoCtl.loop(sensorCache, relayInstance, mqttOnline);
        DynamicJsonDocument relayValues = getJsonRelayValuesForPublish();
        int automationChanges = processAutomation(sensorCache, relayValues);
        if (automationChanges > 0) {
            Serial.println("Automation triggered " + String(automationChanges) + " changes");
            changes += automationChanges;
        }
    }

    buzzerLoop();
    changes += buttonChanges;
    changes += tariffInstance->loop();
    return changes;
}

DynamicJsonDocument S_Devices::getJsonAllValuesForPublish() {
    DynamicJsonDocument doc(1024);
    JsonObject result = doc.to<JsonObject>();

    DynamicJsonDocument relaysDoc = getJsonRelayValuesForPublish();
    for (JsonPair kv : relaysDoc.as<JsonObject>()) {
        result[kv.key()] = kv.value();
    }

    DynamicJsonDocument sensorsDoc = getJsonSensorValuesForPublish();
    for (JsonPair kv : sensorsDoc.as<JsonObject>()) {
        result[kv.key()] = kv.value();
    }

    result["time"] = S_Common::S_Common::getUTime();
    Serial.print("getJsonAllValuesForPublish: ");
    serializeJson(result, Serial);
    Serial.println();
    return doc;
}

int S_Devices::processAutomation(const JsonDocument& sensorValues, const JsonDocument& relayValues) {
    int result = 0;
    for (int i = 0; i < triggerCount; i++) {
        if (!triggers[i].active) continue;

        float value = sensorValues[triggers[i].device][triggers[i].parameter].as<float>();
        if (isnan(value)) continue;

        bool conditionMet = (triggers[i].condition == "above" && value > triggers[i].threshold) ||
                            (triggers[i].condition == "below" && value < triggers[i].threshold);
        if (!conditionMet) continue;

        String currentState = relayValues[triggers[i].relayName].as<String>();
        if (currentState == triggers[i].action) continue;

        RelayConfig* relay = relayInstance->getRelayByName(triggers[i].relayName);
        if (relay) {
            int relayIdx = relayInstance->getRelayByPin(S_Common::getPin(relay->pin));
            if (relayIdx != -1) {
                // Публикация нового состояния — забота вызывающего (main → MQTT)
                relayInstance->changeRelay(relayIdx, triggers[i].action, "automation");
                result++;
            }
        }
    }
    return result;
}