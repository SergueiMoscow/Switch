#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESP8266WiFi.h>
#include <vector>
#include "S_WiFi.h"
#include "S_FS.h"

// Резервные («заводские») сети: подходит любая сеть, имя которой НАЧИНАЕТСЯ с префикса.
#define MY_PASS "MyPass"
static const char* const MY_SSID_PREFIXES[] = {"Test1", "Test2", "Test3"};

#define AP_SSID "ESPsoftAP_01"
#define AP_PASS_DEFAULT "pass-to-soft-AP" // переопределяется ключом AP_Pass в /settings.json

static const unsigned long CONNECT_TIMEOUT_MS = 15000;        // ожидание подключения к одной сети
static const unsigned long STA_RESCAN_INTERVAL_MS = 60000;    // без связи: полный пересканирование раз в минуту
static const unsigned long STA_TO_AP_TIMEOUT_MS = 5UL * 60000; // без связи 5 минут — поднимаем точку доступа
static const unsigned long AP_RESCAN_INTERVAL_MS = 2UL * 60000; // из AP ищем известные сети раз в 2 минуты

//------------------- connect -------------------
void S_WiFi::connect()
{
  // Не писать настройки Wi-Fi во флеш при каждом WiFi.begin()
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);

  lastAttempt = millis();
  if (tryKnownNetworks())
  {
    return;
  }
  startAccessPoint();
}

//------------------- tryKnownNetworks -------------------
// Один скан, затем попытка подключиться к известным сетям, которые есть в эфире:
// сначала из /wifi.json (в порядке файла), затем резервные.
// Точку доступа трогает, только если нашлась сеть, к которой стоит подключаться.
bool S_WiFi::tryKnownNetworks()
{
  Serial.println("WiFi: scanning...");
  int n = WiFi.scanNetworks();
  if (n <= 0)
  {
    Serial.println("WiFi: no networks found");
    WiFi.scanDelete();
    return false;
  }

  // Копируем результаты скана: WiFi.begin() может их сбросить.
  std::vector<String> visible;
  visible.reserve(n);
  for (int i = 0; i < n; i++)
  {
    visible.push_back(WiFi.SSID(i));
  }
  WiFi.scanDelete();
  Serial.println("WiFi: " + String(n) + " networks found");

  // 1. Сети из /wifi.json: {"SSID": "password", ...}
  StaticJsonDocument<1024> doc;
  if (S_FS::readJsonFile("/wifi.json", doc) && doc.is<JsonObject>())
  {
    for (JsonPair kv : doc.as<JsonObject>())
    {
      String ssid = kv.key().c_str();
      String pass = kv.value().as<String>();
      for (const String& v : visible)
      {
        if (v == ssid)
        {
          if (connectTo(ssid, pass))
            return true;
          break;
        }
      }
    }
  }
  else
  {
    Serial.println("WiFi: /wifi.json not found or invalid");
  }

  // 2. Резервные сети по префиксу имени
  for (const String& v : visible)
  {
    for (const char* prefix : MY_SSID_PREFIXES)
    {
      if (v.startsWith(prefix))
      {
        if (connectTo(v, MY_PASS))
          return true;
        break;
      }
    }
  }
  return false;
}

//------------------- connectTo -------------------
bool S_WiFi::connectTo(const String& ssid, const String& pass)
{
  Serial.print("WiFi: connecting to " + ssid);
  WiFi.mode(WIFI_STA); // заодно выключает точку доступа
  WiFi.begin(ssid.c_str(), pass.c_str());

  unsigned long start = millis();
  unsigned long lastDot = start;
  while (WiFi.status() != WL_CONNECTED && millis() - start < CONNECT_TIMEOUT_MS)
  {
    delay(50);
    if (idleCallback)
      idleCallback();
    if (millis() - lastDot >= 500)
    {
      lastDot = millis();
      Serial.print(".");
    }
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED)
  {
    onConnected();
    return true;
  }
  Serial.println("WiFi: failed to connect to " + ssid);
  return false;
}

//------------------- onConnected -------------------
void S_WiFi::onConnected()
{
  bool wasAP = (mode == MODE_AP);
  mode = MODE_STA;
  wasConnected = true;
  disconnectedSince = 0;
  Serial.print("WiFi: connected to " + WiFi.SSID() + ", IP: ");
  Serial.println(WiFi.localIP());
  if (wasAP)
  {
    S_Mode::clearConfigWifiMode("WiFi connected to " + WiFi.SSID());
  }
}

//------------------- WiFiLoop -------------------
void S_WiFi::WiFiLoop()
{
  unsigned long nowMs = millis();

  if (mode == MODE_AP)
  {
    if (nowMs - lastAttempt < AP_RESCAN_INTERVAL_MS)
      return;
    lastAttempt = nowMs;

    // Кто-то подключён к точке доступа (например, настраивает устройство) — не мешаем.
    if (WiFi.softAPgetStationNum() > 0)
      return;

    if (tryKnownNetworks())
      return;

    // Неудачная попытка подключения выключает AP — поднимаем обратно.
    if (!(WiFi.getMode() & WIFI_AP))
      startAccessPoint();
    return;
  }

  // Режим STA
  if (WiFi.status() == WL_CONNECTED)
  {
    if (!wasConnected)
      onConnected();
    return;
  }

  if (wasConnected)
  {
    Serial.println("WiFi: connection lost");
    wasConnected = false;
    disconnectedSince = nowMs;
    lastAttempt = nowMs; // первую минуту даём SDK переподключиться самому
    return;
  }

  if (disconnectedSince == 0)
    disconnectedSince = nowMs;

  if (nowMs - disconnectedSince >= STA_TO_AP_TIMEOUT_MS)
  {
    Serial.println("WiFi: no connection for too long, starting access point");
    startAccessPoint();
    return;
  }

  if (nowMs - lastAttempt >= STA_RESCAN_INTERVAL_MS)
  {
    lastAttempt = nowMs;
    tryKnownNetworks();
  }
}

//------------------- startAccessPoint -------------------
bool S_WiFi::startAccessPoint()
{
  Serial.println("WiFi: starting access point");
  WiFi.mode(WIFI_AP);
  mode = MODE_AP;
  wasConnected = false;
  lastAttempt = millis();
  // Пароль по умолчанию лежит в открытом репозитории — лучше задать свой в /settings.json
  String apPass = AP_PASS_DEFAULT;
  StaticJsonDocument<1024> settings;
  if (S_FS::exists("/settings.json") && S_FS::readJsonFile("/settings.json", settings))
  {
    String custom = settings["AP_Pass"] | "";
    if (custom.length() >= 8) // WPA2 требует минимум 8 символов
      apPass = custom;
    else if (custom.length() > 0)
      Serial.println("WiFi: AP_Pass shorter than 8 chars, using default");
  }
  bool result = WiFi.softAP(AP_SSID, apPass.c_str());
  if (result)
  {
    Serial.print("WiFi: AP created: ");
    Serial.print(WiFi.softAPSSID());
    Serial.print(" IP: ");
    Serial.println(WiFi.softAPIP());
    S_Mode::setConfigWifiMode("AP created " + WiFi.softAPSSID());
  }
  else
  {
    Serial.println("WiFi: failed to create AP");
  }
  return result;
}

bool S_WiFi::isConnected() const
{
  return mode == MODE_STA && WiFi.status() == WL_CONNECTED;
}
