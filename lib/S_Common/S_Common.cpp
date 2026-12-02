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
        if (pinStr.startsWith("D")) {
            if (pinStr == "D0") return D0;
            if (pinStr == "D1") return D1;
            if (pinStr == "D2") return D2;
            if (pinStr == "D3") return D3;
            if (pinStr == "D4") return D4;
            if (pinStr == "D5") return D5;
            if (pinStr == "D6") return D6;
            if (pinStr == "D7") return D7;
            if (pinStr == "D8") return D8;
            if (pinStr == "D9") return D9;
            if (pinStr == "D10") return D10;
            if (pinStr == "D11") return D11;
            if (pinStr == "D12") return D12;
            if (pinStr == "D13") return D13;
            if (pinStr == "D14") return D14;
            if (pinStr == "D15") return D15;
        } else if (pinStr == "A0") {
            return A0;
        }
        return atoi(pinStr.c_str());
    }
}
