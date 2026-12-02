#ifndef _S_Common_
#define _S_Common_

#include <Arduino.h>
#include <time.h>
#include <buildTime.h>
#include <ArduinoJson.h>
#include "S_FS.h"

namespace S_Common
{
    class S_Common
    {
        public:
        // Запускает синхронизацию времени по SNTP с настройками из /time.json.
        // Не блокирует: SNTP сам получит время, когда появится сеть,
        // и дальше будет пересинхронизироваться периодически.
        static void startTimeSync();
        // Устанавливает время вручную (например, из MQTT /set/time).
        // Возвращает false, если значение неправдоподобно.
        static bool setUnixTime(time_t unixtime);
        // Текущее время UTC, секунды Unix
        static unsigned long getUTime();
        // Локальное время: type "D" — дата, "T" — время, иначе дата и время
        static String getTime(String type);
        static String getTime();
        // Локальное время в виде struct tm; false, если время ещё не получено
        static bool getLocalTime(struct tm& result);
        static volatile bool timeSynced;  // время хотя бы раз успешно получено
    };
    int getPin(const String& pinStr);
}
#endif
