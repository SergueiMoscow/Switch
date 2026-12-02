#include "S_JsonSettings.h"

bool S_JsonSettings::setSettingsFile(const String& filePath) {
    settingsFile = filePath;
    return readSettings();
}

bool S_JsonSettings::readSettings() {
    settingsDoc.clear();
    if (!S_FS::exists(settingsFile.c_str())) {
        Serial.println("Settings file does not exist: " + settingsFile);
        return false;
    }
    File file = LittleFS.open(settingsFile, "r");
    if (!file) {
        Serial.println("Failed to open settings file " + settingsFile);
        return false;
    }
    DeserializationError error = deserializeJson(settingsDoc, file);
    file.close();
    if (error) {
        Serial.println("Failed to parse " + settingsFile + ": " + String(error.c_str()));
        settingsDoc.clear();
        return false;
    }
    return true;
}

bool S_JsonSettings::writeSettings() {
    Serial.println("Writing settings to " + settingsFile);
    File file = LittleFS.open(settingsFile, "w");
    if (!file) {
        Serial.println("Failed to open file for writing");
        return false;
    }
    serializeJson(settingsDoc, file);
    file.close();
    return true;
}

String S_JsonSettings::getSetting(const String& key, const String& defaultValue) {
    JsonVariantConst value = settingsDoc[key];
    if (value.isNull()) {
        return defaultValue;
    }
    return value.as<String>(); // строки — как есть, числа — в текстовом виде
}

void S_JsonSettings::setSetting(const String& key, const String& value) {
    settingsDoc[key] = value;
    if (settingsDoc.overflowed()) {
        Serial.println("Settings document overflowed, key " + key + " not saved");
    }
    Serial.println("Setting " + key + " changed");
}

// Экранирование значения для подстановки в HTML-атрибут value='...'
static String escapeHtml(const String& text) {
    String out;
    out.reserve(text.length() + 8);
    for (unsigned int i = 0; i < text.length(); i++) {
        char c = text[i];
        switch (c) {
            case '&': out += F("&amp;"); break;
            case '<': out += F("&lt;"); break;
            case '>': out += F("&gt;"); break;
            case '"': out += F("&quot;"); break;
            case '\'': out += F("&#39;"); break;
            default: out += c;
        }
    }
    return out;
}

String S_JsonSettings::stringReplace(const String& input) {
    struct Placeholder {
        const char* placeholder;
        const char* key;
        const char* defaultValue;
    };
    static const Placeholder placeholders[] = {
        {"%MQTT_SERVER%", "MQTT_Server", ""},
        {"%MQTT_PORT%", "MQTT_Port", ""},
        {"%MQTT_USER%", "MQTT_User", ""},
        {"%MQTT_PASS%", "MQTT_Pass", ""},
        {"%MQTT_OBJECT%", "MQTT_Object", ""},
        {"%MQTT_ROOM%", "MQTT_Room", ""},
        {"%MQTT_DEVICE%", "MQTT_Device", ""},
        {"%MQTT_PERIODFAST%", "MQTT_PeriodFast", ""},
        {"%MQTT_PERIODSLOW%", "MQTT_PeriodSlow", ""},
        {"%WIFI_SSID%", "Wifi_Ssid", ""},
        {"%WIFI_PASS%", "Wifi_Pass", ""},
        {"%WIFI_HOSTNAME%", "Wifi_HostName", ""},
        {"%CONFIG_USER%", "Config_User", "admin"},
        // Пустой по умолчанию: непустой Config_Pass включает авторизацию веб-интерфейса
        {"%CONFIG_PASS%", "Config_Pass", ""},
        {"%RELY1_NAME%", "Rely1_Name", ""},
        {"%RELY2_NAME%", "Rely2_Name", ""},
        {"%URL_EXEC_STRING%", "URL_Exec_String", ""},
        {"%URL_EXEC_PERIOD%", "URL_Exec_Period", ""},
    };

    String result = input;
    for (const Placeholder& p : placeholders) {
        if (result.indexOf(p.placeholder) >= 0) {
            result.replace(p.placeholder, escapeHtml(getSetting(p.key, p.defaultValue)));
        }
    }
    return result;
}
