#include "S_Relay.h"

S_Relay::S_Relay() {
    numRelays = 0;
    for (int i = 0; i < MAX_RELAYS; i++) {
        relayOnSince[i] = 0;
        relayTimerMs[i] = 0;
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
            relays[numRelays].maxOn = device["max_on"] | 0;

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
    digitalWrite(pin, (value == "on") ? onValue : offValue);
    if (value != "on") {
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
    unsigned long maxOn = relays[relay].maxOn > 0 ? (unsigned long)relays[relay].maxOn : 0;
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

void S_Relay::callback(const String& topic, const String& value, const String& (*getDeviceNameFromTopic)(const String&)) {
// void S_Relay::callback(const String& topic, const String& value, const String& name) {
    Serial.println("S_Relay::callback");
    String name = getDeviceNameFromTopic(topic);
    Serial.println("Relay callback: topic = " + topic + ", value = " + value + ", name = " + name);
    RelayConfig* relay = getRelayByName(name);
    if (relay == nullptr) {
        Serial.println("Relay not found: " + name);
        return;
    }

    int relayIdx = getRelayByPin(S_Common::getPin(relay->pin));
    Serial.println("Relay index: " + String(relayIdx));
    if (relayIdx == -1) {
        Serial.println("Relay pin not found: " + String(S_Common::getPin(relay->pin)));
        return;
    }

    String upperValue = value;
    upperValue.toUpperCase();

    if (upperValue == "ON") {
        changeRelay(relayIdx, "on", "callback");
        startOffTimer(relayIdx, 0);
    } else if (upperValue == "OFF") {
        changeRelay(relayIdx, "off", "callback"); // таймер сбрасывается в changeRelay
    } else if (value.toInt() > 0) {
        changeRelay(relayIdx, "on", "callback");
        startOffTimer(relayIdx, (unsigned long)value.toInt());
    }
}

int S_Relay::loop() {
    unsigned long nowMs = millis();
    int result = 0;
    for (int relay = 0; relay < numRelays; relay++) {
        // Вычитание unsigned корректно и при переполнении millis() (~49 дней)
        if (relayTimerMs[relay] != 0 && nowMs - relayOnSince[relay] >= relayTimerMs[relay]) {
            Serial.println("Turning off by timer relay " + String(relay));
            changeRelay(relay, "off", "loop timer");
            result++;
        }
    }
    return result;
}
