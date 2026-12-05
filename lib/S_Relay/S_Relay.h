#ifndef _S_RELAY_
#define _S_RELAY_

#include <Arduino.h>
#include <ArduinoJson.h>
#include "S_Common.h"

#define MAX_RELAYS 4

struct RelayConfig {
    String pin;
    String name;
    String description;
    String on; // "LOW" или "HIGH"
    int maxOn; // Максимальное время работы в секундах, 0 = без ограничения
};

class S_Relay {
private:
    int numRelays;
    RelayConfig relays[MAX_RELAYS];
    // Таймеры автоотключения считаются по millis(), а не по now():
    // now() прыгает при синхронизации времени, millis() — нет.
    unsigned long relayOnSince[MAX_RELAYS]; // millis() момента запуска таймера
    unsigned long relayTimerMs[MAX_RELAYS]; // длительность таймера, 0 = таймера нет

    void startOffTimer(int relay, unsigned long sec);
    void clearOffTimer(int relay);

public:
    S_Relay();
    int getRelayByPin(int pin);
    RelayConfig* getRelayByName(const String& name);
    void initRelays(const JsonObject& configDoc);
    void changeRelay(int relay, const String& value, const String& caller);
    DynamicJsonDocument getJsonRelayValuesForPublish();
    void callback(const String& topic, const String& value, const String& (*getDeviceNameFromTopic)(const String&));
    int loop();

    int indexOf(const String& name);
    bool isOn(int relay);
    // Команда реле: "on", "off" или число секунд работы. false — нет реле или неверное значение
    bool command(const String& name, const String& value, const String& caller);
};

#endif
