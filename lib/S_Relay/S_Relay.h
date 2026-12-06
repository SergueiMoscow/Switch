#ifndef _S_RELAY_
#define _S_RELAY_

#include <Arduino.h>
#include <ArduinoJson.h>
#include "S_Common.h"

#define MAX_RELAYS 4
// Изменённое из веба и MQTT максимальное время работы: {"Light": 14400, ...}
#define RELAY_STATE_FILE "/relay_state.json"

struct RelayConfig {
    String pin;
    String name;
    String description;
    String on; // "LOW" или "HIGH"
    unsigned long maxOn; // Максимальное время работы в секундах, 0 = без ограничения
};

class S_Relay {
private:
    int numRelays;
    RelayConfig relays[MAX_RELAYS];
    // Таймеры автоотключения считаются по millis(), а не по now():
    // now() прыгает при синхронизации времени, millis() — нет.
    unsigned long relayOnSince[MAX_RELAYS]; // millis() момента запуска таймера
    unsigned long relayTimerMs[MAX_RELAYS]; // длительность таймера, 0 = таймера нет
    bool expired[MAX_RELAYS];               // выключено по таймеру, ещё не забрано takeExpired()

    void startOffTimer(int relay, unsigned long sec);
    void clearOffTimer(int relay);
    void saveState();

public:
    S_Relay();
    int getRelayByPin(int pin);
    RelayConfig* getRelayByName(const String& name);
    void initRelays(const JsonObject& configDoc);
    void loadState();
    // Включение любым способом (команда, автоматика, тариф) запускает таймер max_on
    void changeRelay(int relay, const String& value, const String& caller);
    DynamicJsonDocument getJsonRelayValuesForPublish();
    void callback(const String& topic, const String& value, const String& (*getDeviceNameFromTopic)(const String&));
    // Таймеры автоотключения. Дёшево, можно вызывать часто (в том числе во время
    // долгих операций вроде подключения к Wi-Fi). Возвращает число выключенных реле
    int loop();

    int count() const { return numRelays; }
    const RelayConfig& get(int i) const { return relays[i]; }
    int indexOf(const String& name) const;
    bool isOn(int relay);
    // Команда реле: "on", "off" или время работы ("50", "30m", "4h").
    // false — нет реле или неверное значение
    bool command(const String& name, const String& value, const String& caller);
    // Реле выключилось по таймеру с прошлого вызова (флаг сбрасывается)
    bool takeExpired(int relay);
    // Сколько секунд осталось до автоотключения, 0 = таймера нет
    unsigned long remainingSec(int relay) const;
    // Изменить max_on (секунды, 0 = без ограничения) и сохранить в RELAY_STATE_FILE
    bool setMaxOn(const String& name, unsigned long sec);
    // {"Light": {"max_on": 14400, "left": 3600}, ...}
    void timersToJson(JsonObject out) const;

    // "50", "50s", "30m", "4h", "1h30m" -> секунды; -1 при ошибке
    static long parseDuration(const String& text);
    // 14400 -> "4h", 5400 -> "1h 30m", 50 -> "50s"
    static String formatDuration(unsigned long sec);
};

#endif
