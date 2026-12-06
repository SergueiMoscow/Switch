#ifndef _S_BUTTON_
#define _S_BUTTON_

#include <Arduino.h>

// Кнопки и выключатели, подключённые к GPIO. В devices.json:
//   {"type": "Button", "pin": "14", "name": "SW1", "relay": "Light", "pressed": "LOW", "mode": "toggle"}
//   pressed — уровень на входе при нажатии: "LOW" (замыкает на GND, включается подтяжка) или "HIGH";
//   mode: "toggle" — кнопка, каждое нажатие переключает реле;
//         "switch" — выключатель с фиксацией: замкнут — реле включено, разомкнут — выключено.
class S_Button {
public:
    static const int MAX_BUTTONS = 6;

    struct Config {
        int pin = -1;
        String name;
        String relay;
        bool pressedLow = true;
        bool toggle = true;
    };

    // false — нет места или неверный пин
    bool add(const Config& config);
    int count() const { return numButtons; }

    // Опрос с подавлением дребезга. Для каждого события вызывает
    // action(реле, "on" | "off" | "toggle", имя кнопки)
    void loop(void (*action)(void* ctx, const String& relay, const String& value, const String& source), void* ctx);

private:
    static const unsigned long DEBOUNCE_MS = 50;

    Config buttons[MAX_BUTTONS];
    bool stable[MAX_BUTTONS];          // устоявшееся состояние: true — нажата
    bool lastRaw[MAX_BUTTONS];
    unsigned long changedAt[MAX_BUTTONS];
    int numButtons = 0;

    bool readPressed(int i) const;
};

#endif
