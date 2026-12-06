#include "S_DS.h"

S_DS* S_DS::instance = nullptr;
bool S_DS::isInitialized = false;

S_DS::S_DS() {
    sensors_count = 0;
}

S_DS& S_DS::getInstance(int pin) {
    if (!isInitialized) {
        instance = new S_DS();
        if (pin != -1) {
            instance->init(pin);
        }
        isInitialized = true;
    }
    return *instance;
}

int S_DS::init(int pin) {
    oneWire = OneWire(pin);
    sensors = DallasTemperature(&oneWire);
    return scan();
}

int S_DS::scan() {
    sensors.begin();
    sensors_count = 0;
    int found = sensors.getDeviceCount();
    for (int i = 0; i < found && sensors_count < MAX_SENSORS; i++) {
        if (sensors.getAddress(addresses[sensors_count], i)) {
            sensors_count++;
        }
    }
    Serial.print("S_DS: found " + String(sensors_count) + " sensor(s):");
    for (int i = 0; i < sensors_count; i++) {
        Serial.print(" " + getAddress(i));
    }
    Serial.println();
    return sensors_count;
}

void S_DS::requestTemperatures() {
    if (sensors_count > 0) {
        sensors.requestTemperatures();
    }
}

float S_DS::validate(float value) {
    // DEVICE_DISCONNECTED_C (-127) — датчик не ответил или ошибка CRC
    if (value <= DEVICE_DISCONNECTED_C + 1 || value < -55 || value > 125) {
        return NAN;
    }
    return value;
}

float S_DS::getTempByIndex(int index) {
    if (index < 0 || index >= sensors_count) {
        return NAN;
    }
    return validate(sensors.getTempC(addresses[index]));
}

float S_DS::getTempByAddress(const String& address) {
    for (int i = 0; i < sensors_count; i++) {
        if (getAddress(i).equalsIgnoreCase(address)) {
            return getTempByIndex(i);
        }
    }
    return NAN;
}

int S_DS::getSensorsCount() {
    return sensors_count;
}

String S_DS::getAddress(int index) {
    if (index < 0 || index >= sensors_count) {
        return "";
    }
    char buf[17];
    for (int i = 0; i < 8; i++) {
        sprintf(buf + i * 2, "%02X", addresses[index][i]);
    }
    return String(buf);
}
