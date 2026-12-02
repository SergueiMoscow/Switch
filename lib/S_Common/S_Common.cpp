#include "S_Common.h"
#include <ESP8266WiFi.h>

namespace S_Common
{
    static long parseUtcOffset(const String& offsetStr);

    long S_Common::utcOffset = 0; // Инициализация utc_offset

    bool S_Common::timeSynced = false;

    bool S_Common::setUTime()
    {
        S_Settings timeSettings = S_Settings();
        timeSettings.setSettingsFile("/time.json");
        String local = timeSettings.getSetting("local", "");
        String remote = timeSettings.getSetting("remote", "");
        String utcOffsetStr = timeSettings.getSetting("utc_offset", "+03:00"); // По умолчанию Moscow
        // Устанавливаем utcOffset из time.json
        utcOffset = parseUtcOffset(utcOffsetStr);

        if (WiFi.status() != WL_CONNECTED)
        {
            Serial.println("Common: WiFi not connected, skip time sync");
            return false;
        }

        const String servers[] = {remote, local};
        for (const String& url : servers)
        {
            if (url.isEmpty())
                continue;
            Serial.println("Common: Time server: " + url);
            if (checkTime(url))
            {
                timeSynced = true;
                return true;
            }
            Serial.println("Common: Can't set time from " + url);
        }
        return false;
    }

    unsigned long S_Common::getUTime()
    {
        bool debug = false;
        if (debug) Serial.println("GETTING TIME:");
        unsigned long uTime = now();
        // if (debug) Serial.println(uTime);
        return uTime;
    }

    //===================================
    // getTime (common)
    //===================================
    // Возвращает текущее время
    String S_Common::getTime(String type)
    {
        String cYear = String(year());
        String cMonth = String(month());
        if (cMonth.toInt() < 10)
            cMonth = "0" + cMonth;
        String cDay = String(day());
        if (cDay.toInt() < 10)
            cDay = "0" + cDay;
        String cHour = String(hour());
        if (cHour.toInt() < 10)
            cHour = "0" + cHour;
        String cMinute = String(minute());
        if (cMinute.toInt() < 10)
            cMinute = "0" + cMinute;
        String cSecond = String(second());
        if (cSecond.toInt() < 10)
            cSecond = "0" + cSecond;
        if (type == "D")
            return cYear + "-" + cMonth + "-" + cDay;
        else if (type == "T")
            return cHour + ":" + cMinute + ":" + cSecond;
        else
            return cYear + "-" + cMonth + "-" + cDay + " " + cHour + ":" + cMinute + ":" + cSecond;
    }

    String S_Common::getTime()
    {
        return getTime("A");
    }

    // Возвращает содержимое страницы или пустую строку при ошибке.
    String S_Common::getURL(String url)
    {
        WiFiClient espClient;
        HTTPClient http;

        if (!http.begin(espClient, url)) {
            Serial.println("HTTPClient: Не удалось инициализировать соединение");
            return "";
        }
        // Host HTTPClient ставит сам, а addHeader("Host"/"User-Agent") он молча игнорирует
        http.setUserAgent("X-Device");

        String payload = "";
        Serial.print("GetUrl: " + url + ": ");
        int httpCode = http.GET();
        Serial.println("HTTP code: " + String(httpCode));

        if (httpCode == HTTP_CODE_OK)
        {
            payload = http.getString();
            Serial.println("S_Common: payload: " + payload);
        }

        http.end();
        return payload;
    }

    bool S_Common::checkTime(const String& url)
    {
        if (url.isEmpty())
            return false;

        String response = getURL(url);
        if (response.isEmpty())
            return false;

        DynamicJsonDocument doc(1024);
        DeserializationError error = deserializeJson(doc, response);
        if (error) {
            Serial.println("Common: Failed to parse time JSON: " + String(error.c_str()));
            return false;
        }

        // Ответ должен быть объектом с числовым unixtime.
        // Важно: строка "0" — валидный JSON, поэтому проверять только error недостаточно.
        if (!doc["unixtime"].is<long>()) {
            Serial.println("Common: No numeric 'unixtime' in response");
            return false;
        }
        time_t unixtime = doc["unixtime"].as<long>();

        // Время не может быть раньше сборки прошивки (с запасом в сутки на часовые пояса)
        if (unixtime < getBuildUnixTime() - 86400) {
            Serial.println("Common: Implausible unixtime " + String((long)unixtime) + ", ignored");
            return false;
        }

        setTime(unixtime);
        Serial.println("Common: Time set to " + getTime());
        return true;
    }

    String S_Common::deleteQuotes(String str)
    {
        str.replace("\"", "");
        return str;
    }


    String S_Common::extractHost(const String& url) {
        String host = "unknown";
        
        int scheme_end = url.indexOf("://");
        int host_start;

        if (scheme_end != -1) {
            host_start = scheme_end + 3; // Пропустить "://"
        } else {
            host_start = 0; // Отсутствие схемы
        }

        int host_end = url.indexOf('/', host_start);
        if (host_end == -1) {
            host_end = url.length();
        }

        if (host_start < host_end) {
            host = url.substring(host_start, host_end);
            
            int port_pos = host.indexOf(':');
            if (port_pos != -1) {
                host = host.substring(0, port_pos);
            }
        }

        return host;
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
    
    static long parseUtcOffset(const String& offsetStr) {
        if (offsetStr.length() < 6) { // Минимальная длина "+00:00"
            Serial.println("Error: Invalid utc_offset format: " + offsetStr);
            return 0;
        }
    
        // Извлекаем знак, часы и минуты
        char sign = offsetStr[0]; // '+' или '-'
        int hours = offsetStr.substring(1, 3).toInt();
        int minutes = offsetStr.substring(4, 6).toInt();
    
        // Преобразуем в секунды
        long seconds = (hours * 3600) + (minutes * 60);
        if (sign == '-') {
            seconds = -seconds;
        }
    
        Serial.println("Parsed utc_offset: " + offsetStr + " -> " + String(seconds) + " seconds");
        return seconds;
    }

    void commonLoop() {
        const unsigned long syncInterval = 24UL * 60 * 60 * 1000;   // штатная синхронизация раз в сутки
        const unsigned long retryInterval = 1UL * 60 * 60 * 1000;   // после неудачи — через час
        const unsigned long initialRetryInterval = 5UL * 60 * 1000; // если время ни разу не получали — каждые 5 минут

        // Первая синхронизация делается в setup(), отсчёт начинаем с первого вызова loop.
        static unsigned long lastAttempt = millis();
        static bool lastAttemptOk = S_Common::timeSynced;

        unsigned long interval;
        if (!S_Common::timeSynced)
            interval = initialRetryInterval;
        else if (!lastAttemptOk)
            interval = retryInterval;
        else
            interval = syncInterval;

        if (millis() - lastAttempt < interval)
            return;

        Serial.println("commonLoop: Attempting to sync time");
        lastAttempt = millis();
        lastAttemptOk = S_Common::setUTime();
        Serial.println(lastAttemptOk ? "commonLoop: Time synced successfully"
                                     : "commonLoop: Time sync failed, will retry later");
    }
}
