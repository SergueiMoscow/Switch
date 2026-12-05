#ifndef _S_PRESSURE_
#define _S_PRESSURE_

#include <Arduino.h>
#include <ArduinoJson.h>

// Аналоговый датчик давления с выходом по напряжению (обычно 0.5–4.5 В при питании 5 В).
// Подключается к A0. У ESP8266 на ножке A0 максимум 1.0 В, на платах D1 R2 / D1 mini /
// NodeMCU стоит делитель до ~3.2 В — 4.5 В от датчика всё равно много, поэтому нужен
// внешний делитель (например, 10 кОм сверху и 20 кОм снизу: коэффициент 1.5).
//
// Конфиг (devices.json):
//   "type": "Pressure", "pin": "A0", "name": "Heating",
//   "p_max": 12,      давление при v_max (верхний предел датчика)
//   "unit": "bar",
//   "v_min": 0.5,     выход датчика при нулевом давлении, В
//   "v_max": 4.5,     выход датчика при p_max, В
//   "adc_v": 3.2,     напряжение на входе A0 платы, при котором АЦП = 1023
//   "divider": 1.5,   коэффициент внешнего делителя (1 — без делителя)
//   "offset": 0       поправка, прибавляется к результату
// Выход ниже v_min - 0.2 В (обрыв) или выше v_max + 0.3 В (замыкание) — неисправность, NAN.
class S_Pressure {
public:
    S_Pressure(int pin, const JsonObject& config);
    void read();
    float getPressure() const { return pressure; }
    float getVoltage() const { return voltage; }
    const String& getUnit() const { return unit; }

private:
    int pin;
    float pMax, vMin, vMax, adcV, divider, offset;
    String unit;
    float pressure = NAN;
    float voltage = NAN;
};

#endif
