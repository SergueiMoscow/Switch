#ifndef _SJSONSETTINGS_
#define _SJSONSETTINGS_
#include <Arduino.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include "S_FS.h"

// Плоский JSON-файл настроек {"key": value, ...}.
// Отсутствие файла — не ошибка: getSetting() вернёт значения по умолчанию.
// Обязательные файлы проверяет тот, кто их читает.
class S_JsonSettings {
private:
    DynamicJsonDocument settingsDoc{1024};
    String settingsFile;

public:
    S_JsonSettings() = default;
    bool setSettingsFile(const String& filePath); // задаёт файл и читает его
    bool readSettings();
    bool writeSettings();
    String getSetting(const String& key, const String& defaultValue = "");
    void setSetting(const String& key, const String& value);
    // Подставляет значения настроек вместо %PLACEHOLDER% в HTML-шаблоне
    String stringReplace(const String& input);
};

#endif
