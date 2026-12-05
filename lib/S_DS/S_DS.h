#ifndef _S_DS_
#define _S_DS_

#include <Arduino.h>
#include <OneWire.h>
#include <DallasTemperature.h>

// Датчики DS18B20 на одной шине 1-Wire.
// Неисправный или отключённый датчик даёт NAN (библиотека возвращает -127 °C —
// для автоматики это «очень холодно», и нагрев включился бы навсегда).
class S_DS {
public:
    static const int MAX_SENSORS = 8;

    static S_DS& getInstance(int pin = -1);
    int init(int pin);
    // Повторный поиск датчиков на шине (если какой-то пропал или добавился)
    int scan();
    // Запускает измерение на всех датчиках (блокирует ~750 мс)
    void requestTemperatures();
    // Температура по номеру на шине (порядок — по адресам) или NAN
    float getTempByIndex(int index);
    // Температура по адресу вида "28FF6A1C61160383" или NAN
    float getTempByAddress(const String& address);
    int getSensorsCount();
    String getAddress(int index);

private:
    S_DS();
    static S_DS* instance;
    static bool isInitialized;
    int sensors_count;
    DeviceAddress addresses[MAX_SENSORS];
    OneWire oneWire;
    DallasTemperature sensors;
    static float validate(float value);
};

#endif
