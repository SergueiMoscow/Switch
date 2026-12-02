#ifndef _S_OTA_
#define _S_OTA_

#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFiClient.h>
#include <ESP8266HTTPClient.h>
#include <ESP8266httpUpdate.h>
#include "S_FS.h"
#include "S_Mode.h"
#include "buildTime.h"
#include "S_Common.h"

#define OTA_JSON "/ota.json"

class S_OTA
{
    public:
        static void loadConfig();
        static void loop();
        static void autoUpdate();
        static String getBuildVersion();
        static String getServerVersion(const String& add_parameter);

        // Значения из /ota.json
        static inline bool configLoaded = false;
        static inline unsigned long checkPeriod = 86400; // секунды
        static inline String module_type;
        static inline String urlUpdate;
    private:
        static inline unsigned long lastCheckUpdate = 0;
};

void update_started();
void update_finished();
void update_progress(int cur, int total);
void update_error(int err);
#endif
