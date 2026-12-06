#include "S_Common.h"
#include <coredecls.h> // settimeofday_cb
#include <sys/time.h>

#define TIME_JSON "/time.json"
#define DEFAULT_TZ "MSK-3"
#define DEFAULT_NTP1 "pool.ntp.org"
#define DEFAULT_NTP2 "time.google.com"

namespace S_Common
{
    volatile bool S_Common::timeSynced = false;

    // lwIP SNTP хранит указатели на имена серверов, а не копии строк,
    // поэтому строки должны жить всё время работы программы.
    static String ntpServers[3];
    static String timeZone;

    // Время раньше сборки прошивки (минус сутки на часовые пояса) — заведомо неверное
    static bool isPlausible(time_t t)
    {
        return t >= getBuildUnixTime() - 86400;
    }

    // "+03:00" -> "UTC-03:00" (в POSIX TZ знак смещения обратный)
    static String utcOffsetToTz(const String& offset)
    {
        if (offset.length() < 3 || (offset[0] != '+' && offset[0] != '-'))
            return "";
        return String("UTC") + (offset[0] == '+' ? "-" : "+") + offset.substring(1);
    }

    // Вызывается ядром после каждой установки часов (SNTP или settimeofday)
    static void onTimeSet(bool fromSntp)
    {
        if (!isPlausible(time(nullptr)))
            return;
        bool first = !S_Common::timeSynced;
        S_Common::timeSynced = true;
        if (first)
        {
            Serial.println(String("Common: time set ") + (fromSntp ? "by SNTP" : "manually") +
                           ": " + S_Common::getTime());
        }
    }

    void S_Common::startTimeSync()
    {
        // Формат /time.json:
        // {
        //   "ntp": ["pool.ntp.org", "time.google.com"],  // до 3 серверов, можно строкой
        //   "tz": "MSK-3"                                // POSIX TZ
        // }
        // Для совместимости понимается и старый "utc_offset": "+03:00".
        StaticJsonDocument<512> doc;
        int count = 0;
        if (S_FS::exists(TIME_JSON) && S_FS::readJsonFile(TIME_JSON, doc))
        {
            JsonVariant ntp = doc["ntp"];
            if (ntp.is<JsonArray>())
            {
                for (JsonVariant v : ntp.as<JsonArray>())
                {
                    if (count >= 3) break;
                    String server = v | "";
                    if (!server.isEmpty()) ntpServers[count++] = server;
                }
            }
            else if (ntp.is<const char*>())
            {
                ntpServers[count++] = ntp.as<String>();
            }
        }
        if (count == 0)
        {
            ntpServers[0] = DEFAULT_NTP1;
            ntpServers[1] = DEFAULT_NTP2;
        }

        timeZone = doc["tz"] | "";
        if (timeZone.isEmpty())
            timeZone = utcOffsetToTz(doc["utc_offset"] | "");
        if (timeZone.isEmpty())
            timeZone = DEFAULT_TZ;

        settimeofday_cb(onTimeSet);
        configTime(timeZone.c_str(),
                   ntpServers[0].isEmpty() ? nullptr : ntpServers[0].c_str(),
                   ntpServers[1].isEmpty() ? nullptr : ntpServers[1].c_str(),
                   ntpServers[2].isEmpty() ? nullptr : ntpServers[2].c_str());

        Serial.println("Common: SNTP started, TZ=" + timeZone + ", servers: " +
                       ntpServers[0] + " " + ntpServers[1] + " " + ntpServers[2]);
    }

    bool S_Common::setUnixTime(time_t unixtime)
    {
        if (!isPlausible(unixtime))
        {
            Serial.println("Common: implausible unixtime " + String((long)unixtime) + ", ignored");
            return false;
        }
        timeval tv = {unixtime, 0};
        settimeofday(&tv, nullptr); // вызовет onTimeSet
        return true;
    }

    unsigned long S_Common::getUTime()
    {
        return (unsigned long)time(nullptr);
    }

    bool S_Common::getLocalTime(struct tm& result)
    {
        if (!timeSynced)
            return false;
        time_t now = time(nullptr);
        localtime_r(&now, &result);
        return true;
    }

    //===================================
    // getTime (common)
    //===================================
    // Возвращает текущее локальное время строкой
    String S_Common::getTime(String type)
    {
        time_t now = time(nullptr);
        struct tm t;
        localtime_r(&now, &t);
        const char* format;
        if (type == "D")
            format = "%Y-%m-%d";
        else if (type == "T")
            format = "%H:%M:%S";
        else
            format = "%Y-%m-%d %H:%M:%S";
        char buf[24];
        strftime(buf, sizeof(buf), format, &t);
        return String(buf);
    }

    String S_Common::getTime()
    {
        return getTime("A");
    }

    int getPin(const String& pinStr) {
        // Подписи выводов Wemos D1 (вариант d1). Таблица своя, а не D0..D15 из ядра:
        // у других плат (ESP8285) этих констант нет, а devices.json должен значить одно и то же
        static const uint8_t wemosD1[] = {3, 1, 16, 5, 4, 14, 12, 13, 0, 2, 15, 13, 12, 14, 4, 5};
        if (pinStr.startsWith("D")) {
            int n = pinStr.substring(1).toInt();
            if (n >= 0 && n < (int)sizeof(wemosD1) && pinStr.length() > 1) return wemosD1[n];
        } else if (pinStr == "A0") {
            return A0;
        } else if (pinStr.startsWith("GPIO")) {
            return pinStr.substring(4).toInt();
        }
        return atoi(pinStr.c_str());
    }
}
