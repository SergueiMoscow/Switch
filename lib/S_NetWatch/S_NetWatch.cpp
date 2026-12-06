#include "S_NetWatch.h"
#include <ArduinoJson.h>
#include <ESP8266WiFi.h>
#include "S_FS.h"
#include "S_Common.h"

extern "C" {
#include <ping.h>
}

#define NETWATCH_CONFIG_FILE "/netwatch.json"
#define LAST_RESTART_FILE "/last_restart.json"

static const unsigned long PROBE_TIMEOUT_MS = 15000; // на случай, если SDK не вызовет колбэк
static const uint32_t PROBE_PINGS = 3;

static IPAddress probeHost;           // пусто — пингуем шлюз
static unsigned long checkAfterMs = 120000;
static int restartAfter = 3;

static unsigned long lastOk = 0;
static unsigned long probeStarted = 0;
static bool probeRunning = false;
static int failures = 0;              // неудачных проверок подряд
static int wifiReconnects = 0;        // с момента загрузки
static bool hostEverAnswered = false; // перезагружаемся, только если хост раньше отвечал
static String lastResult = "no checks yet";

// Колбэки ping вызываются из SDK — только выставляем флаги, обработка в loop()
static struct ping_option pingOpt;
static volatile uint32_t pingReplies = 0;
static volatile bool pingDone = false;

static void pingRecv(void*, void* pdata) {
    struct ping_resp* resp = (struct ping_resp*)pdata;
    if (resp->ping_err != -1) pingReplies++;
}

static void pingSent(void*, void*) {
    pingDone = true;
}

void S_NetWatch::begin() {
    lastOk = millis();
    StaticJsonDocument<256> doc;
    if (S_FS::exists(NETWATCH_CONFIG_FILE) && S_FS::readJsonFile(NETWATCH_CONFIG_FILE, doc)) {
        String host = doc["host"] | "";
        if (host.length() && !probeHost.fromString(host)) {
            Serial.println("NetWatch: wrong host " + host + ", using gateway");
        }
        checkAfterMs = (unsigned long)max(30, (int)(doc["check_after"] | 120)) * 1000UL;
        restartAfter = doc["restart_after"] | 3;
    }
    Serial.printf("NetWatch: check after %lu s without traffic, restart after %d failed checks\n",
                  checkAfterMs / 1000, restartAfter);
}

void S_NetWatch::noteOk() {
    lastOk = millis();
    if (failures > 0) {
        Serial.println("NetWatch: network is alive again");
        failures = 0;
    }
}

void S_NetWatch::loop(bool wifiConnected) {
    unsigned long now = millis();
    if (!wifiConnected) {
        // Нет Wi-Fi — этим занимается S_WiFi. Отсчёт начнём заново после подключения
        lastOk = now;
        probeRunning = false;
        return;
    }

    if (probeRunning) {
        if (pingDone || now - probeStarted >= PROBE_TIMEOUT_MS) {
            probeRunning = false;
            onProbeDone(pingReplies > 0);
        }
        return;
    }

    if (now - lastOk >= checkAfterMs) {
        startProbe();
    }
}

void S_NetWatch::startProbe() {
    IPAddress host = probeHost.isSet() ? probeHost : WiFi.gatewayIP();
    if (!host.isSet()) {
        lastOk = millis(); // некого пинговать — проверим позже
        return;
    }
    Serial.println("NetWatch: no network traffic for " + String((millis() - lastOk) / 1000) + " s, ping " +
                   host.toString());
    memset(&pingOpt, 0, sizeof(pingOpt));
    pingOpt.count = PROBE_PINGS;
    pingOpt.ip = (uint32_t)host;
    pingOpt.coarse_time = 1;
    pingReplies = 0;
    pingDone = false;
    ping_regist_recv(&pingOpt, pingRecv);
    ping_regist_sent(&pingOpt, pingSent);
    probeStarted = millis();
    probeRunning = ping_start(&pingOpt);
    if (!probeRunning) {
        onProbeDone(false);
    }
}

void S_NetWatch::onProbeDone(bool ok) {
    String when = S_Common::S_Common::getTime();
    if (ok) {
        hostEverAnswered = true;
        failures = 0;
        lastOk = millis();
        lastResult = "ok, " + String((uint32_t)pingReplies) + "/" + String(PROBE_PINGS) + " replies at " + when;
        Serial.println("NetWatch: " + lastResult);
        return;
    }

    failures++;
    lastOk = millis(); // следующая проверка — через check_after
    lastResult = "no reply at " + when + " (" + String(failures) + " in a row)";
    Serial.println("NetWatch: " + lastResult);

    if (restartAfter > 0 && failures >= restartAfter && hostEverAnswered) {
        restart("network not responding after " + String(failures - 1) + " Wi-Fi reconnects");
        return;
    }
    // Связь «зависла» — переподключаемся. S_WiFi увидит потерю связи и поможет, если надо
    Serial.println("NetWatch: reconnecting Wi-Fi");
    wifiReconnects++;
    WiFi.reconnect();
}

void S_NetWatch::restart(const String& reason) {
    Serial.println("NetWatch: restart: " + reason);
    StaticJsonDocument<256> doc;
    doc["reason"] = reason;
    doc["time"] = S_Common::S_Common::getTime();
    doc["uptime"] = millis() / 1000;
    S_FS::writeJsonFile(LAST_RESTART_FILE, doc);
    delay(100);
    ESP.restart();
}

String S_NetWatch::statusText() {
    String s = lastResult;
    if (wifiReconnects > 0) s += "; Wi-Fi reconnects since boot: " + String(wifiReconnects);
    return s;
}

String S_NetWatch::lastRestart() {
    if (!S_FS::exists(LAST_RESTART_FILE)) return "";
    StaticJsonDocument<256> doc;
    if (!S_FS::readJsonFile(LAST_RESTART_FILE, doc)) return "";
    return String(doc["time"] | "") + ": " + String(doc["reason"] | "");
}
