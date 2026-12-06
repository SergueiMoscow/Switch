#include "S_Auto.h"

#define AUTO_STATE_FILE "/state.json"

String S_Auto::modeName(Mode mode) {
    switch (mode) {
        case AUTO: return "auto";
        case BACKUP: return "backup";
        default: return "manual";
    }
}

bool S_Auto::parseMode(const String& name, Mode& mode) {
    if (name == "auto") mode = AUTO;
    else if (name == "manual") mode = MANUAL;
    else if (name == "backup") mode = BACKUP;
    else return false;
    return true;
}

// Пороги должны давать гистерезис: для нагрева выключение выше включения, для охлаждения — ниже
bool S_Auto::validate(Thermostat& t) {
    if (isnan(t.onAt) || isnan(t.offAt)) return false;
    if (t.heat ? t.offAt <= t.onAt : t.offAt >= t.onAt) {
        Serial.println("S_Auto: " + t.relay + ": wrong thresholds (no hysteresis)");
        return false;
    }
    return true;
}

bool S_Auto::add(const String& relay, JsonObjectConst config) {
    if (thermostatCount >= MAX_THERMOSTATS) {
        Serial.println("S_Auto: too many thermostats, " + relay + " skipped");
        return false;
    }
    Thermostat t;
    t.relay = relay;
    String sensor = config["sensor"] | "";
    int slash = sensor.indexOf('/');
    if (slash <= 0) {
        Serial.println("S_Auto: " + relay + ": sensor must be \"device/parameter\"");
        return false;
    }
    t.device = sensor.substring(0, slash);
    t.parameter = sensor.substring(slash + 1);
    if (config.containsKey("on_below")) {
        t.heat = true;
        t.onAt = config["on_below"] | NAN;
        t.offAt = config["off_above"] | NAN;
    } else {
        t.heat = false;
        t.onAt = config["on_above"] | NAN;
        t.offAt = config["off_below"] | NAN;
    }
    t.fail = config["fail"] | "off";
    if (!parseMode(config["mode"] | "auto", t.mode)) t.mode = AUTO;
    t.backupDelayMs = (unsigned long)(config["backup_delay"] | 60) * 1000UL;
    if (!validate(t)) return false;

    thermostats[thermostatCount++] = t;
    Serial.printf("S_Auto: %s <- %s/%s, %s %.2f / %.2f, mode %s\n", relay.c_str(), t.device.c_str(),
                  t.parameter.c_str(), t.heat ? "on below/off above" : "on above/off below", t.onAt, t.offAt,
                  modeName(t.mode).c_str());
    return true;
}

bool S_Auto::addFromTriggers(const String& relay, JsonArrayConst triggers) {
    // Ищем пару активных триггеров по одному датчику: один включает, другой выключает
    for (JsonObjectConst onT : triggers) {
        if (!(onT["active"] | 1) || String(onT["action"] | "") != "on") continue;
        for (JsonObjectConst offT : triggers) {
            if (!(offT["active"] | 1) || String(offT["action"] | "") != "off") continue;
            if (String(onT["device"] | "") != String(offT["device"] | "") ||
                String(onT["parameter"] | "") != String(offT["parameter"] | "")) continue;
            String onCond = onT["condition"] | "";
            String offCond = offT["condition"] | "";
            if (onCond == offCond) continue;

            StaticJsonDocument<256> cfg;
            cfg["sensor"] = String(onT["device"] | "") + "/" + String(onT["parameter"] | "");
            bool heat = onCond == "below";
            cfg[heat ? "on_below" : "on_above"] = onT["threshold"];
            cfg[heat ? "off_above" : "off_below"] = offT["threshold"];
            Serial.println("S_Auto: " + relay + ": converting triggers to thermostat");
            return add(relay, cfg.as<JsonObjectConst>());
        }
    }
    return false;
}

S_Auto::Thermostat* S_Auto::findMutable(const String& relay) {
    for (int i = 0; i < thermostatCount; i++) {
        if (thermostats[i].relay == relay) return &thermostats[i];
    }
    return nullptr;
}

const S_Auto::Thermostat* S_Auto::find(const String& relay) const {
    for (int i = 0; i < thermostatCount; i++) {
        if (thermostats[i].relay == relay) return &thermostats[i];
    }
    return nullptr;
}

bool S_Auto::controlling(const Thermostat& t) const {
    if (t.mode == AUTO) return true;
    if (t.mode == BACKUP) return mqttOffline && millis() - lastMqttOnline >= t.backupDelayMs;
    return false;
}

bool S_Auto::isControlling(const String& relay) const {
    const Thermostat* t = find(relay);
    return t != nullptr && controlling(*t);
}

int S_Auto::loop(const JsonDocument& sensors, S_Relay* relays, bool mqttOnline) {
    if (mqttOnline || lastMqttOnline == 0) {
        lastMqttOnline = millis(); // после старта тоже даём время на подключение
    }
    mqttOffline = !mqttOnline;

    int changes = 0;
    for (int i = 0; i < thermostatCount; i++) {
        Thermostat& t = thermostats[i];
        JsonVariantConst v = sensors[t.device][t.parameter];
        t.value = v.isNull() ? NAN : v.as<float>();
        if (isnan(t.value)) {
            t.badReadings++;
        } else {
            t.badReadings = 0;
        }

        if (!controlling(t)) {
            t.status = t.mode == BACKUP ? "waiting: MQTT online" : "manual";
            continue;
        }

        int idx = relays->indexOf(t.relay);
        if (idx == -1) {
            t.status = "relay not found";
            continue;
        }
        bool isOn = relays->isOn(idx);
        bool wantOn = isOn; // в зоне гистерезиса состояние не меняем

        if (t.badReadings > 0) {
            if (t.badReadings < MAX_BAD_READINGS || t.fail == "keep") {
                t.status = "sensor error";
                continue;
            }
            wantOn = t.fail == "on";
            t.status = "sensor error: " + t.fail;
        } else {
            bool offZone = t.heat ? t.value > t.offAt : t.value < t.offAt;
            if (t.heat) {
                if (t.value < t.onAt) wantOn = true;
                else if (offZone) wantOn = false;
            } else {
                if (t.value > t.onAt) wantOn = true;
                else if (offZone) wantOn = false;
            }
            if (t.locked && offZone) {
                t.locked = false; // цель достигнута — блокировку снимаем
                Serial.println("S_Auto: " + t.relay + ": unlocked, value reached off threshold");
            }
            t.status = wantOn ? "on" : "idle";
        }
        if (t.locked) {
            wantOn = false;
            t.status = "locked: max on time reached";
        }

        if (wantOn != isOn) {
            relays->changeRelay(idx, wantOn ? "on" : "off", "auto");
            changes++;
        }
    }
    return changes;
}

void S_Auto::maxOnReached(const String& relay) {
    Thermostat* t = findMutable(relay);
    if (t == nullptr || !controlling(*t)) return;
    t->locked = true;
    t->status = "locked: max on time reached";
    Serial.println("S_Auto: " + relay + ": max on time reached, locked");
}

bool S_Auto::setMode(const String& relay, const String& modeName_) {
    Thermostat* t = findMutable(relay);
    Mode mode;
    if (t == nullptr || !parseMode(modeName_, mode)) return false;
    t->mode = mode;
    t->locked = false; // пользователь вмешался — снимаем блокировку
    Serial.println("S_Auto: " + relay + " mode " + modeName_);
    saveState();
    return true;
}

bool S_Auto::setThreshold(const String& relay, const String& key, float value) {
    Thermostat* t = findMutable(relay);
    if (t == nullptr || isnan(value)) return false;
    Thermostat changed = *t;
    if (key == "on" || key == onKey(*t)) changed.onAt = value;
    else if (key == "off" || key == offKey(*t)) changed.offAt = value;
    else return false;
    if (!validate(changed)) return false;
    t->onAt = changed.onAt;
    t->offAt = changed.offAt;
    t->locked = false;
    Serial.printf("S_Auto: %s %s = %.2f\n", relay.c_str(), key.c_str(), value);
    saveState();
    return true;
}

bool S_Auto::setThresholds(const String& relay, float onAt, float offAt) {
    Thermostat* t = findMutable(relay);
    if (t == nullptr) return false;
    Thermostat changed = *t;
    changed.onAt = onAt;
    changed.offAt = offAt;
    if (!validate(changed)) return false;
    t->onAt = onAt;
    t->offAt = offAt;
    t->locked = false;
    saveState();
    return true;
}

void S_Auto::toJson(JsonObject out) const {
    for (int i = 0; i < thermostatCount; i++) {
        const Thermostat& t = thermostats[i];
        JsonObject o = out.createNestedObject(t.relay);
        o["mode"] = modeName(t.mode);
        o["sensor"] = t.device + "/" + t.parameter;
        if (!isnan(t.value)) o["value"] = t.value;
        o[onKey(t)] = t.onAt;
        o[offKey(t)] = t.offAt;
        o["active"] = controlling(t);
        o["locked"] = t.locked;
        o["status"] = t.status;
    }
}

// /state.json: {"Bedroom": {"mode": "auto", "on": 20, "off": 25}, ...}
// Пороги из state.json перекрывают devices.json, поэтому правки из веба и HA не теряются.
void S_Auto::loadState() {
    if (thermostatCount == 0 || !S_FS::exists(AUTO_STATE_FILE)) return;
    DynamicJsonDocument doc(1024);
    if (!S_FS::readJsonFile(AUTO_STATE_FILE, doc)) return;
    for (int i = 0; i < thermostatCount; i++) {
        Thermostat& t = thermostats[i];
        JsonObject s = doc[t.relay];
        if (s.isNull()) continue;
        Mode mode;
        if (parseMode(s["mode"] | "", mode)) t.mode = mode;
        Thermostat changed = t;
        changed.onAt = s["on"] | t.onAt;
        changed.offAt = s["off"] | t.offAt;
        if (validate(changed)) {
            t.onAt = changed.onAt;
            t.offAt = changed.offAt;
        }
        Serial.printf("S_Auto: %s state loaded: %s %.2f / %.2f\n", t.relay.c_str(), modeName(t.mode).c_str(),
                      t.onAt, t.offAt);
    }
}

void S_Auto::saveState() const {
    DynamicJsonDocument doc(1024);
    for (int i = 0; i < thermostatCount; i++) {
        const Thermostat& t = thermostats[i];
        JsonObject s = doc.createNestedObject(t.relay);
        s["mode"] = modeName(t.mode);
        s["on"] = t.onAt;
        s["off"] = t.offAt;
    }
    S_FS::writeJsonFile(AUTO_STATE_FILE, doc);
}
