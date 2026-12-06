#include "S_Relay.h"
#include "S_FS.h"

S_Relay::S_Relay() {
    numRelays = 0;
    for (int i = 0; i < MAX_RELAYS; i++) {
        relayOnSince[i] = 0;
        relayTimerMs[i] = 0;
        expired[i] = false;
    }
}

void S_Relay::initRelays(const JsonObject& configDoc) {
    for (JsonPair kv : configDoc) {
        JsonObject device = kv.value().as<JsonObject>();
        String type = device["type"] | "";
        if (type == "Relay" && numRelays < MAX_RELAYS) {
            relays[numRelays].pin = device["pin"] | "";
            relays[numRelays].name = device["name"] | "";
            relays[numRelays].description = device["description"] | "";
            relays[numRelays].on = device["on"] | "LOW";
            // max_on: секунды числом или строкой ("50", "30m", "4h")
            long maxOn = device["max_on"].isNull() ? 0 : parseDuration(device["max_on"].as<String>());
            if (maxOn < 0) {
                Serial.println("Relay " + relays[numRelays].name + ": wrong max_on, ignored");
                maxOn = 0;
            }
            relays[numRelays].maxOn = maxOn;

            int pin = S_Common::getPin(relays[numRelays].pin);
            Serial.println("initRelay " + String(numRelays) + " name: " + relays[numRelays].name + " pin: " + String(pin));
            int onValue = (relays[numRelays].on == "LOW") ? LOW : HIGH;
            int offValue = (onValue == LOW) ? HIGH : LOW;

            pinMode(pin, OUTPUT);
            digitalWrite(pin, offValue);
            Serial.println("Set " + String(pin) + " to " + String(digitalRead(pin)));
            numRelays++;
        }
    }
    Serial.println("Initialized " + String(numRelays) + " relays");
}

void S_Relay::changeRelay(int relay, const String& value, const String& caller) {
    if (relay < 0 || relay >= numRelays) {
        Serial.println("Invalid relay index: " + String(relay));
        return;
    }
    int pin = S_Common::getPin(relays[relay].pin);
    int onValue = (relays[relay].on == "LOW") ? LOW : HIGH;
    int offValue = (onValue == LOW) ? HIGH : LOW;
    bool wasOn = isOn(relay);
    digitalWrite(pin, (value == "on") ? onValue : offValue);
    if (value == "on") {
        expired[relay] = false;
        // Включили не командой (автоматика, тариф) — всё равно ограничиваем max_on.
        // Команда с временем работы перезапустит таймер сама (см. command()).
        if (!wasOn && relayTimerMs[relay] == 0) {
            startOffTimer(relay, 0);
        }
    } else {
        // Выключенному реле таймер не нужен, иначе старый таймер
        // мог бы выключить реле, которое потом включили автоматика или тариф.
        clearOffTimer(relay);
    }
    Serial.println("Set " + String(pin) + " to " + String(digitalRead(pin)) + " (" + caller + ")");
}

DynamicJsonDocument S_Relay::getJsonRelayValuesForPublish() {
    DynamicJsonDocument doc(512);
    JsonObject result = doc.to<JsonObject>();
    for (int i = 0; i < numRelays; i++) {
        int pin = S_Common::getPin(relays[i].pin);
        String value = (digitalRead(pin) == ((relays[i].on == "LOW") ? LOW : HIGH)) ? "on" : "off";
        result[relays[i].name] = value;
    }
    return doc;
}

int S_Relay::getRelayByPin(int pin) {
    for (int i = 0; i < numRelays; i++) {
        if (S_Common::getPin(relays[i].pin) == pin) return i;
    }
    return -1;
}

RelayConfig* S_Relay::getRelayByName(const String& name) {
    for (int i = 0; i < numRelays; i++) {
        if (relays[i].name == name) return &relays[i];
    }
    return nullptr;
}

// sec — запрошенное время работы (0 = «просто включить»).
// Итоговая длительность ограничивается max_on из конфига (0 = без ограничения).
void S_Relay::startOffTimer(int relay, unsigned long sec) {
    if (relay < 0 || relay >= numRelays) {
        Serial.println("Invalid relay index in startOffTimer: " + String(relay));
        return;
    }
    unsigned long maxOn = relays[relay].maxOn;
    unsigned long duration;
    if (sec == 0) {
        duration = maxOn;
    } else if (maxOn == 0) {
        duration = sec;
    } else {
        duration = min(sec, maxOn);
    }

    if (duration == 0) {
        clearOffTimer(relay);
        Serial.println("Relay " + String(relay) + ": no off timer");
        return;
    }
    relayOnSince[relay] = millis();
    relayTimerMs[relay] = duration * 1000UL;
    Serial.println("Relay " + String(relay) + ": turn off in " + String(duration) + " s");
}

void S_Relay::clearOffTimer(int relay) {
    if (relay < 0 || relay >= numRelays) return;
    relayTimerMs[relay] = 0;
}

int S_Relay::indexOf(const String& name) const {
    for (int i = 0; i < numRelays; i++) {
        if (relays[i].name == name) return i;
    }
    return -1;
}

bool S_Relay::isOn(int relay) {
    if (relay < 0 || relay >= numRelays) return false;
    int onValue = (relays[relay].on == "LOW") ? LOW : HIGH;
    return digitalRead(S_Common::getPin(relays[relay].pin)) == onValue;
}

bool S_Relay::command(const String& name, const String& value, const String& caller) {
    int relayIdx = indexOf(name);
    if (relayIdx == -1) {
        Serial.println("Relay not found: " + name);
        return false;
    }
    String upperValue = value;
    upperValue.toUpperCase();

    if (upperValue == "ON") {
        changeRelay(relayIdx, "on", caller);
        startOffTimer(relayIdx, 0);
    } else if (upperValue == "OFF") {
        changeRelay(relayIdx, "off", caller); // таймер сбрасывается в changeRelay
    } else if (parseDuration(value) > 0) {
        changeRelay(relayIdx, "on", caller);
        startOffTimer(relayIdx, (unsigned long)parseDuration(value));
    } else {
        return false;
    }
    return true;
}

void S_Relay::callback(const String& topic, const String& value, const String& (*getDeviceNameFromTopic)(const String&)) {
    command(getDeviceNameFromTopic(topic), value, "callback");
}

int S_Relay::loop() {
    unsigned long nowMs = millis();
    int result = 0;
    for (int relay = 0; relay < numRelays; relay++) {
        // Вычитание unsigned корректно и при переполнении millis() (~49 дней)
        if (relayTimerMs[relay] != 0 && nowMs - relayOnSince[relay] >= relayTimerMs[relay]) {
            Serial.println("Turning off by timer relay " + String(relay));
            changeRelay(relay, "off", "loop timer");
            expired[relay] = true;
            result++;
        }
    }
    return result;
}

bool S_Relay::takeExpired(int relay) {
    if (relay < 0 || relay >= numRelays || !expired[relay]) return false;
    expired[relay] = false;
    return true;
}

unsigned long S_Relay::remainingSec(int relay) const {
    if (relay < 0 || relay >= numRelays || relayTimerMs[relay] == 0) return 0;
    unsigned long elapsed = millis() - relayOnSince[relay];
    if (elapsed >= relayTimerMs[relay]) return 0;
    return (relayTimerMs[relay] - elapsed + 999) / 1000;
}

bool S_Relay::setMaxOn(const String& name, unsigned long sec) {
    int relay = indexOf(name);
    if (relay == -1) return false;
    relays[relay].maxOn = sec;
    // Реле уже включено: новый предел отсчитывается от момента включения
    if (isOn(relay)) {
        if (sec == 0) {
            clearOffTimer(relay);
        } else {
            if (relayTimerMs[relay] == 0) relayOnSince[relay] = millis();
            relayTimerMs[relay] = sec * 1000UL;
        }
    }
    Serial.println("Relay " + name + ": max_on = " + String(sec) + " s");
    saveState();
    return true;
}

void S_Relay::timersToJson(JsonObject out) const {
    for (int i = 0; i < numRelays; i++) {
        JsonObject o = out.createNestedObject(relays[i].name);
        o["max_on"] = relays[i].maxOn;
        o["left"] = remainingSec(i);
    }
}

// Значения из RELAY_STATE_FILE перекрывают max_on из devices.json
void S_Relay::loadState() {
    if (numRelays == 0 || !S_FS::exists(RELAY_STATE_FILE)) return;
    StaticJsonDocument<256> doc;
    if (!S_FS::readJsonFile(RELAY_STATE_FILE, doc)) return;
    for (int i = 0; i < numRelays; i++) {
        JsonVariant v = doc[relays[i].name];
        if (v.isNull()) continue;
        relays[i].maxOn = v.as<unsigned long>();
        Serial.println("Relay " + relays[i].name + ": max_on = " + String(relays[i].maxOn) + " s (saved)");
    }
}

void S_Relay::saveState() {
    StaticJsonDocument<256> doc;
    for (int i = 0; i < numRelays; i++) {
        doc[relays[i].name] = relays[i].maxOn;
    }
    S_FS::writeJsonFile(RELAY_STATE_FILE, doc);
}

long S_Relay::parseDuration(const String& text) {
    String s = text;
    s.trim();
    s.toLowerCase();
    if (s.isEmpty()) return -1;
    long total = 0;
    long number = -1;
    for (unsigned int i = 0; i < s.length(); i++) {
        char c = s[i];
        if (c >= '0' && c <= '9') {
            number = (number < 0 ? 0 : number) * 10 + (c - '0');
            if (number > 100000000L) return -1;
        } else if (c == ' ') {
            continue;
        } else {
            long mult = c == 'h' ? 3600 : c == 'm' ? 60 : c == 's' ? 1 : 0;
            if (mult == 0 || number < 0) return -1;
            total += number * mult;
            number = -1;
        }
    }
    if (number >= 0) total += number; // число без единиц — секунды
    // millis() переполняется через ~49 дней; больше 30 дней не нужно
    return total <= 30L * 86400 ? total : -1;
}

String S_Relay::formatDuration(unsigned long sec) {
    unsigned long h = sec / 3600, m = sec % 3600 / 60, s = sec % 60;
    String out;
    if (h) out += String(h) + "h";
    if (m) out += (out.length() ? " " : "") + String(m) + "m";
    if (s || out.isEmpty()) out += (out.length() ? " " : "") + String(s) + "s";
    return out;
}
