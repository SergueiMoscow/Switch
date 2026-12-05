#ifndef _S_MODE_H_
#define _S_MODE_H_

#include <ArduinoJson.h>
#include <Arduino.h>
#include "S_FS.h"

// Перечисление режимов устройства
enum DeviceMode {
    MODE_CONFIG_WIFI,
    MODE_CONFIG_MQTT,
    MODE_CONFIG_OTA,
    MODE_NORMAL
};

// Режим вычисляется по набору «проблем»: каждая проблема — отдельный флаг,
// текущий режим — самая серьёзная из них. Так восстановление Wi-Fi
// не стирает, например, отсутствие конфигурации MQTT.
// Состояние хранится в памяти; /mode.json пишется только при изменении — для диагностики.
class S_Mode {
private:
    static const uint8_t PROBLEM_WIFI = 1 << 0;
    static const uint8_t PROBLEM_MQTT = 1 << 1;
    static const uint8_t PROBLEM_OTA  = 1 << 2;

    static uint8_t problems;
    static String cause;
    static const char* modeFile;

    static void setProblem(uint8_t flag, const String& cause);
    static void clearProblem(uint8_t flag, const String& cause);
    static void saveModeToFile();

public:
    static void begin();

    static DeviceMode getCurrentMode();
    static String getCause();
    static void setConfigWifiMode(const String& cause);
    static void setConfigMQTTMode(const String& cause);
    static void setConfigOTAMode(const String& cause);
    // Сбрасывает все проблемы
    static void setNormalMode(const String& cause);
    // Снимает только проблему Wi-Fi (Wi-Fi восстановлен)
    static void clearConfigWifiMode(const String& cause);
    // Снимает только проблему MQTT (конфигурация появилась)
    static void clearConfigMQTTMode(const String& cause);
};

#endif // _S_MODE_H_
