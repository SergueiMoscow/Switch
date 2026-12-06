#include "S_Mode.h"

uint8_t S_Mode::problems = 0;
String S_Mode::cause = "";
const char* S_Mode::modeFile = "/mode.json";

// Файловая система должна быть уже смонтирована (S_FS::begin() в setup)
void S_Mode::begin() {
    setNormalMode("Ok");
}

DeviceMode S_Mode::getCurrentMode() {
    if (problems & PROBLEM_WIFI) return MODE_CONFIG_WIFI;
    if (problems & PROBLEM_MQTT) return MODE_CONFIG_MQTT;
    if (problems & PROBLEM_OTA)  return MODE_CONFIG_OTA;
    return MODE_NORMAL;
}

String S_Mode::getCause() {
    return cause;
}

void S_Mode::setProblem(uint8_t flag, const String& newCause) {
    if (problems & flag) return; // уже отмечено — не пишем во флеш повторно
    problems |= flag;
    cause = newCause;
    Serial.println("S_Mode: mode " + String(getCurrentMode()) + ", cause: " + cause);
    saveModeToFile();
}

void S_Mode::clearProblem(uint8_t flag, const String& newCause) {
    if (!(problems & flag)) return;
    problems &= ~flag;
    cause = newCause;
    Serial.println("S_Mode: mode " + String(getCurrentMode()) + ", cause: " + cause);
    saveModeToFile();
}

void S_Mode::setConfigWifiMode(const String& newCause) {
    setProblem(PROBLEM_WIFI, newCause);
}

void S_Mode::setConfigMQTTMode(const String& newCause) {
    setProblem(PROBLEM_MQTT, newCause);
}

void S_Mode::setConfigOTAMode(const String& newCause) {
    setProblem(PROBLEM_OTA, newCause);
}

void S_Mode::setNormalMode(const String& newCause) {
    problems = 0;
    cause = newCause;
    saveModeToFile();
}

void S_Mode::clearConfigWifiMode(const String& newCause) {
    clearProblem(PROBLEM_WIFI, newCause);
}

void S_Mode::clearConfigMQTTMode(const String& newCause) {
    clearProblem(PROBLEM_MQTT, newCause);
}

void S_Mode::saveModeToFile() {
    StaticJsonDocument<256> doc;
    doc["mode"] = static_cast<int>(getCurrentMode());
    doc["problems"] = problems;
    doc["cause"] = cause;

    String output;
    serializeJson(doc, output);
    if (!S_FS::writeFile(modeFile, output.c_str())) {
        Serial.println("Ошибка записи в файл режима");
    }
}
