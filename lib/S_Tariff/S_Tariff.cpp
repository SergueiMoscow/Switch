#include "S_Tariff.h"

S_Tariff::S_Tariff(S_Relay* relayInst) {
    relayInstance = relayInst;
    tariffCount = 0;
    currentTariffIdx = -1;
    relaysInitialized = false;
}

void S_Tariff::setup(const JsonObject& config) {
    Serial.println("S_Tariff::setup starting");

    JsonArray tariffArray = config["Tariffs"].as<JsonArray>();
    tariffCount = min((int)tariffArray.size(), 3);
    for (int i = 0; i < tariffCount; i++) {
        JsonObject tariffObj = tariffArray[i];
        tariffs[i].name = tariffObj["Name"] | "";
        tariffs[i].periodCount = 0;

        JsonArray periods = tariffObj["periods"].as<JsonArray>();
        for (int j = 0; j < min((int)periods.size(), 4); j++) {
            tariffs[i].periods[j] = periods[j].as<String>();
            tariffs[i].periodCount++;
        }
    }

    initRelays(config);
    relaysInitialized = true;
    Serial.println("S_Tariff::setup completed, initialized " + String(tariffCount) + " tariffs");
}

void S_Tariff::initRelays(const JsonObject& config) {
    Serial.println("S_Tariff::initRelays: Relays managed by S_Relay");
}

bool S_Tariff::isTimeInPeriod(const String& period, unsigned long currentTime) {
    int startHour, endHour;
    if (sscanf(period.c_str(), "%d-%d", &startHour, &endHour) != 2) {
        Serial.println("S_Tariff: invalid period '" + period + "', expected e.g. 23-7");
        return false;
    }

    // Сдвигаем UTC на смещение пояса целиком (с минутами, например +05:30)
    time_t localTime = (time_t)currentTime + S_Common::S_Common::utcOffset;
    struct tm* timeinfo = gmtime(&localTime);
    int localHour = timeinfo->tm_hour;

    bool inPeriod;
    if (endHour <= startHour) {
        // Период переходит через полночь (например, 23-7)
        inPeriod = (localHour >= startHour || localHour < endHour);
    } else {
        // Обычный период (например, 7-10)
        inPeriod = (localHour >= startHour && localHour < endHour);
    }

    // Serial.print("UTC Hour: ");
    // Serial.print(utcHour);
    // Serial.print(", Offset: ");
    // Serial.print(utcOffsetSeconds / 3600);
    // Serial.print("h, Local Hour: ");
    // Serial.print(localHour);
    // Serial.print(", Period: ");
    // Serial.print(period);
    // Serial.print(", In Period: ");
    // Serial.println(inPeriod ? "1" : "0");
    return inPeriod;
}

int S_Tariff::loop() {
    if (!relaysInitialized) return 0;
    // Пока время не получено, часы показывают 1970 год — тариф определился бы неверно
    if (!S_Common::S_Common::timeSynced) return 0;

    unsigned long currentTime = S_Common::S_Common::getUTime();
    int newTariffIdx = -1;

    for (int i = 0; i < tariffCount; i++) {
        for (int j = 0; j < tariffs[i].periodCount; j++) {
            if (isTimeInPeriod(tariffs[i].periods[j], currentTime)) {
                newTariffIdx = i;
                break;
            }
        }
        if (newTariffIdx != -1) break;
    }

    if (newTariffIdx != currentTariffIdx && newTariffIdx != -1) {
        Serial.println("Switching to tariff: " + tariffs[newTariffIdx].name);

        RelayConfig* newRelay = relayInstance->getRelayByName(tariffs[newTariffIdx].name);
        if (newRelay != nullptr) {
            int newRelayIdx = relayInstance->getRelayByPin(S_Common::getPin(newRelay->pin));
            if (newRelayIdx != -1) {
                relayInstance->changeRelay(newRelayIdx, "on", "tariff");
            } else {
                Serial.println("Error: Relay pin " + newRelay->pin + " not found");
            }
        } else {
            Serial.println("Error: Relay " + tariffs[newTariffIdx].name + " not found");
        }

        for (int i = 0; i < tariffCount; i++) {
            if (i != newTariffIdx) {
                RelayConfig* relay = relayInstance->getRelayByName(tariffs[i].name);
                if (relay != nullptr) {
                    int relayIdx = relayInstance->getRelayByPin(S_Common::getPin(relay->pin));
                    if (relayIdx != -1) {
                        relayInstance->changeRelay(relayIdx, "off", "tariff");
                    }
                }
            }
        }

        currentTariffIdx = newTariffIdx;
        return 1;
    }
    return 0;
}

DynamicJsonDocument S_Tariff::getJsonTariffValuesForPublish() {
    DynamicJsonDocument doc(256);
    JsonObject result = doc.to<JsonObject>();
    for (int i = 0; i < tariffCount; i++) {
        result[tariffs[i].name] = (i == currentTariffIdx) ? "on" : "off";
    }
    return doc;
}