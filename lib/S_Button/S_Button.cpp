#include "S_Button.h"

bool S_Button::add(const Config& config) {
    if (numButtons >= MAX_BUTTONS || config.pin < 0 || config.pin > 16) return false;
    int i = numButtons++;
    buttons[i] = config;
    // У GPIO16 нет встроенной подтяжки к питанию, у остальных есть
    pinMode(config.pin, config.pressedLow && config.pin != 16 ? INPUT_PULLUP : INPUT);
    delay(1); // подтяжке нужно время, иначе первое чтение — случайное
    lastRaw[i] = stable[i] = readPressed(i);
    changedAt[i] = millis();
    Serial.println("Button " + config.name + " on GPIO" + String(config.pin) + " -> relay " + config.relay +
                   (config.toggle ? " (toggle)" : " (switch)") + ", now " + (stable[i] ? "pressed" : "released"));
    return true;
}

bool S_Button::readPressed(int i) const {
    return (digitalRead(buttons[i].pin) == LOW) == buttons[i].pressedLow;
}

void S_Button::loop(void (*action)(void*, const String&, const String&, const String&), void* ctx) {
    unsigned long now = millis();
    for (int i = 0; i < numButtons; i++) {
        bool raw = readPressed(i);
        if (raw != lastRaw[i]) {
            lastRaw[i] = raw;
            changedAt[i] = now;
            continue;
        }
        if (raw == stable[i] || now - changedAt[i] < DEBOUNCE_MS) continue;

        stable[i] = raw;
        const Config& b = buttons[i];
        Serial.println("Button " + b.name + (raw ? " pressed" : " released"));
        if (b.toggle) {
            if (raw) action(ctx, b.relay, "toggle", "button " + b.name);
        } else {
            action(ctx, b.relay, raw ? "on" : "off", "button " + b.name);
        }
    }
}
