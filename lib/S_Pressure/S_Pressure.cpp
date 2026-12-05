#include "S_Pressure.h"

S_Pressure::S_Pressure(int pin, const JsonObject& config) {
    this->pin = pin;
    pMax = config["p_max"] | 12.0;
    unit = config["unit"] | "bar";
    vMin = config["v_min"] | 0.5;
    vMax = config["v_max"] | 4.5;
    adcV = config["adc_v"] | 3.2;
    divider = config["divider"] | 1.0;
    offset = config["offset"] | 0.0;
    if (vMax <= vMin) {
        Serial.println("S_Pressure: v_max must be greater than v_min, using 0.5..4.5 V");
        vMin = 0.5;
        vMax = 4.5;
    }
    pinMode(pin, INPUT);
    Serial.printf("S_Pressure: pin %d, %.2f..%.2f V -> 0..%.2f %s, adc %.2f V, divider %.2f\n",
                  pin, vMin, vMax, pMax, unit.c_str(), adcV, divider);
}

void S_Pressure::read() {
    // Среднее нескольких измерений: АЦП ESP8266 заметно шумит
    const int samples = 16;
    long sum = 0;
    for (int i = 0; i < samples; i++) {
        sum += analogRead(pin);
        delay(1);
    }
    float raw = sum / (float)samples;
    voltage = raw / 1023.0f * adcV * divider;

    if (voltage < vMin - 0.2f || voltage > vMax + 0.3f) {
        pressure = NAN; // обрыв или замыкание
        return;
    }
    float p = (voltage - vMin) / (vMax - vMin) * pMax + offset;
    pressure = p < 0 ? 0 : p;
}
