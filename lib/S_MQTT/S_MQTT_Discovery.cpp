// Home Assistant MQTT Discovery: при подключении к брокеру плата публикует описания
// своих сущностей в <prefix>/<component>/<node>/<object>/config (retained),
// и HA сам создаёт устройство с реле, датчиками и настройками автоматики.
// https://www.home-assistant.io/integrations/mqtt/#mqtt-discovery
//
// Используются сокращённые ключи HA: "~" — базовый топик, stat_t — state_topic,
// cmd_t — command_topic, uniq_id — unique_id, avty_t — availability_topic, dev — device и т.д.
#include "S_MQTT.h"
#include "S_OTA.h"

// Описание сущности ~400–700 байт, больше буфера PubSubClient не бывает, но публикуем
// потоком (beginPublish), чтобы не зависеть от его размера
#define DISCOVERY_DOC_SIZE 1280

static String nodeId() {
    return "esp_" + String(ESP.getChipId(), HEX);
}

// В object_id HA допускает только [a-zA-Z0-9_-]
static String sanitize(const String& s) {
    String out;
    for (unsigned int i = 0; i < s.length(); i++) {
        char c = s[i];
        out += (isalnum(c) || c == '_' || c == '-') ? c : '_';
    }
    return out;
}

static bool isPressureUnit(const String& unit) {
    static const char* const units[] = {"Pa", "hPa", "kPa", "MPa", "bar", "cbar", "mbar", "mmHg", "inHg", "psi"};
    for (const char* u : units) {
        if (unit == u) return true;
    }
    return false;
}

bool S_MQTT::publishConfig(const String& component, const String& objectId, JsonDocument& doc) {
    String id = sanitize(objectId);
    String node = nodeId();
    String base = rootTopic.endsWith("/") ? rootTopic.substring(0, rootTopic.length() - 1) : rootTopic;

    doc["~"] = base;
    doc["uniq_id"] = node + "_" + id;
    doc["avty_t"] = "~/status";

    JsonObject dev = doc.createNestedObject("dev");
    dev.createNestedArray("ids").add(node);
    S_JsonSettings global;
    global.setSettingsFile(GLOBAL_SETTINGS_FILE);
    String name = global.getSetting("name", "");
    if (name.isEmpty()) name = global.getSetting("room", "") + " " + global.getSetting("device", "");
    dev["name"] = name;
    dev["mf"] = "ESP-Switch";
    dev["mdl"] = "ESP8266";
    dev["sw"] = S_OTA::getBuildVersion();
    dev["cu"] = "http://" + WiFi.localIP().toString() + "/";

    if (doc.overflowed()) {
        Serial.println("Discovery: " + id + " config too big, skipped");
        return false;
    }
    String topic = activeConfig.discoveryPrefix + "/" + component + "/" + node + "/" + id + "/config";
    String payload;
    serializeJson(doc, payload);
    bool ok = mqttClient->beginPublish(topic.c_str(), payload.length(), true) &&
              mqttClient->write((const uint8_t*)payload.c_str(), payload.length()) == payload.length() &&
              mqttClient->endPublish();
    if (!ok) Serial.println("Discovery publish failed: " + topic);
    mqttClient->loop(); // не даём брокеру решить, что мы зависли
    return ok;
}

void S_MQTT::publishDiscovery() {
    if (!mqttClient->connected()) return;
    Serial.println("Publishing Home Assistant discovery, node " + nodeId());
    DynamicJsonDocument doc(DISCOVERY_DOC_SIZE);
    int count = 0;

    // Реле
    const S_Relay& relays = devices->getRelays();
    const S_Auto& automation = devices->getAuto();
    for (int i = 0; i < relays.count(); i++) {
        const String& r = relays.get(i).name;

        doc.clear();
        doc["name"] = r;
        doc["stat_t"] = "~/" + r;
        doc["cmd_t"] = "~/set/" + r;
        doc["pl_on"] = "on";
        doc["pl_off"] = "off";
        doc["stat_on"] = "on";
        doc["stat_off"] = "off";
        count += publishConfig("switch", r, doc);

        doc.clear();
        doc["name"] = r + " max on time";
        doc["stat_t"] = "~/" + r + "/max_on";
        doc["cmd_t"] = "~/set/" + r + "/max_on";
        doc["min"] = 0;
        doc["max"] = 86400;
        doc["step"] = 1;
        doc["unit_of_meas"] = "s";
        doc["mode"] = "box";
        doc["ent_cat"] = "config";
        doc["ic"] = "mdi:timer-cog-outline";
        count += publishConfig("number", r + "_max_on", doc);

        doc.clear();
        doc["name"] = r + " off in";
        doc["stat_t"] = "~/" + r + "/timer";
        doc["unit_of_meas"] = "s";
        doc["dev_cla"] = "duration";
        doc["ic"] = "mdi:timer-outline";
        count += publishConfig("sensor", r + "_timer", doc);

        // Термостат
        const S_Auto::Thermostat* t = automation.find(r);
        if (t == nullptr) continue;
        String unit = devices->getUnit(t->device, t->parameter);

        doc.clear();
        doc["name"] = r + " mode";
        doc["stat_t"] = "~/" + r + "/mode";
        doc["cmd_t"] = "~/set/" + r + "/mode";
        JsonArray options = doc.createNestedArray("options");
        options.add("auto");
        options.add("backup");
        options.add("manual");
        doc["ic"] = "mdi:thermostat-auto";
        count += publishConfig("select", r + "_mode", doc);

        for (int k = 0; k < 2; k++) {
            String key = k == 0 ? S_Auto::onKey(*t) : S_Auto::offKey(*t);
            String label = key;
            label.replace("_", " ");
            doc.clear();
            doc["name"] = r + " " + label;
            doc["stat_t"] = "~/" + r + "/auto";
            doc["val_tpl"] = "{{ value_json." + key + " }}";
            doc["cmd_t"] = "~/set/" + r + "/" + key;
            doc["min"] = -100;
            doc["max"] = 1000;
            doc["step"] = 0.1;
            if (unit.length()) doc["unit_of_meas"] = unit;
            doc["mode"] = "box";
            doc["ent_cat"] = "config";
            count += publishConfig("number", r + "_" + key, doc);
        }

        doc.clear();
        doc["name"] = r + " automation";
        doc["stat_t"] = "~/" + r + "/auto";
        doc["val_tpl"] = "{{ value_json.status }}";
        doc["ent_cat"] = "diagnostic";
        doc["ic"] = "mdi:state-machine";
        count += publishConfig("sensor", r + "_status", doc);
    }

    // Датчики
    DynamicJsonDocument list(1024);
    devices->sensorList(list.to<JsonArray>());
    for (JsonObject s : list.as<JsonArray>()) {
        String device = s["device"].as<String>();
        String parameter = s["parameter"].as<String>();
        String unit = s["unit"].as<String>();

        doc.clear();
        doc["name"] = device + " " + parameter;
        doc["stat_t"] = "~/" + device + "/" + parameter;
        // Нет данных (датчик отключён) публикуется не числом — показываем «неизвестно»
        doc["val_tpl"] = "{{ value | float(None) }}";
        doc["stat_cla"] = "measurement";
        if (unit.length()) doc["unit_of_meas"] = unit;
        if (unit == "°C") doc["dev_cla"] = "temperature";
        else if (parameter == "humidity") doc["dev_cla"] = "humidity";
        else if (isPressureUnit(unit)) doc["dev_cla"] = "pressure";
        else if (unit == "V") {
            doc["dev_cla"] = "voltage";
            doc["ent_cat"] = "diagnostic";
        } else if (parameter == "gas_raw") {
            doc["ent_cat"] = "diagnostic";
        }
        count += publishConfig("sensor", device + "_" + parameter, doc);
    }

    // IP-адрес (из топика startup)
    doc.clear();
    doc["name"] = "IP";
    doc["stat_t"] = "~/startup";
    doc["val_tpl"] = "{{ value_json.IP }}";
    doc["ent_cat"] = "diagnostic";
    doc["ic"] = "mdi:ip-network";
    count += publishConfig("sensor", "ip", doc);

    Serial.println("Discovery: " + String(count) + " entities published");
}

void S_MQTT::onHomeAssistantStatus(const String& topic, const String& payload) {
    if (activeConfig.discovery && topic == activeConfig.discoveryPrefix + "/status" && payload == "online") {
        Serial.println("Home Assistant is online, repeating discovery");
        requestDiscovery();
    }
}
