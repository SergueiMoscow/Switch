#ifndef _S_AUTO_
#define _S_AUTO_

#include <Arduino.h>
#include <ArduinoJson.h>
#include "S_Relay.h"
#include "S_FS.h"

// Автоматика на устройстве: термостат с гистерезисом для реле.
// Работает без Wi-Fi, MQTT и Home Assistant.
//
// Конфиг — необязательный блок "auto" у реле в devices.json:
//   "auto": {
//     "sensor": "FloorSensors/Bedroom",   устройство/параметр из показаний датчиков
//     "on_below": 20, "off_above": 25,    нагрев (или насос: включить при низком давлении)
//     или "on_above": 28, "off_below": 24 охлаждение / вентиляция
//     "fail": "off",                      что делать при отказе датчика: off | on | keep
//     "mode": "auto",                     режим по умолчанию: auto | manual | backup
//     "backup_delay": 60                  backup: через сколько секунд без MQTT включаться
//   }
//
// Режимы:
//   auto   — реле управляет термостат; команды on/off из веба и MQTT игнорируются
//   manual — только команды, термостат не вмешивается
//   backup — пока есть связь с MQTT, управляет сервер (HA); пропала связь — термостат
//
// Если у реле задан max_on и термостат держит его включённым дольше, реле выключается,
// а термостат блокируется (см. Thermostat::locked).
//
// Режим и пороги меняются из веба и MQTT (<root>set/<реле>/mode, .../on_below и т.д.)
// и сохраняются в /state.json, поэтому переживают перезагрузку.
class S_Auto {
public:
    enum Mode { MANUAL, AUTO, BACKUP };
    static const int MAX_THERMOSTATS = 4;

    struct Thermostat {
        String relay;
        String device;     // "FloorSensors"
        String parameter;  // "Bedroom"
        bool heat;         // true: on_below/off_above, false: on_above/off_below
        float onAt;
        float offAt;
        String fail;       // off | on | keep
        Mode mode;
        unsigned long backupDelayMs;
        // Состояние
        float value = NAN;
        int badReadings = 0;
        // Реле выключилось по max_on, пока им управлял термостат (насос работает слишком
        // долго — сухой ход, утечка). Снова включать нельзя, пока показание не дойдёт до
        // порога выключения или пользователь не изменит режим/пороги.
        bool locked = false;
        String status;
    };

    // Блок "auto" реле. false — конфиг неверный
    bool add(const String& relay, JsonObjectConst config);
    // Старые триггеры: пара «ниже X → on» и «выше Y → off» по одному датчику (или наоборот)
    // превращается в термостат. Возвращает true, если пара найдена.
    bool addFromTriggers(const String& relay, JsonArrayConst triggers);
    void loadState();

    // Вызывается после каждого опроса датчиков. Возвращает число переключений реле
    int loop(const JsonDocument& sensors, S_Relay* relays, bool mqttOnline);

    // Управляет ли сейчас реле термостат (тогда ручные команды игнорируются)
    bool isControlling(const String& relay) const;
    // Реле выключено таймером max_on
    void maxOnReached(const String& relay);
    bool setMode(const String& relay, const String& mode);
    // key: on_below | off_above | on_above | off_below (или on / off)
    bool setThreshold(const String& relay, const String& key, float value);
    // Оба порога сразу (иначе промежуточное состояние может нарушить гистерезис)
    bool setThresholds(const String& relay, float onAt, float offAt);

    int count() const { return thermostatCount; }
    const Thermostat& get(int i) const { return thermostats[i]; }
    const Thermostat* find(const String& relay) const;
    static String modeName(Mode mode);
    static String onKey(const Thermostat& t) { return t.heat ? "on_below" : "on_above"; }
    static String offKey(const Thermostat& t) { return t.heat ? "off_above" : "off_below"; }
    // {"Bedroom": {"mode": "auto", "sensor": ..., "value": ..., "on_below": ..., "status": ...}}
    void toJson(JsonObject out) const;

private:
    Thermostat thermostats[MAX_THERMOSTATS];
    int thermostatCount = 0;
    unsigned long lastMqttOnline = 0;
    // Сколько опросов подряд датчик может не отвечать, прежде чем сработает "fail"
    static const int MAX_BAD_READINGS = 3;

    Thermostat* findMutable(const String& relay);
    bool controlling(const Thermostat& t) const;
    void saveState() const;
    static bool parseMode(const String& name, Mode& mode);
    static bool validate(Thermostat& t);
    bool mqttOffline = false;
};

#endif
