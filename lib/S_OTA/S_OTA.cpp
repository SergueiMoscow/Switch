#include "S_OTA.h"

void S_OTA::loadConfig()
{
  StaticJsonDocument<512> doc;
  if (!S_FS::exists(OTA_JSON) || !S_FS::readJsonFile(OTA_JSON, doc))
  {
    S_Mode::setConfigOTAMode("No valid ota.json found");
    return;
  }
  checkPeriod = doc["period"] | 86400UL;
  module_type = doc["type"] | "";
  urlUpdate = doc["url_update"] | "";
  if (module_type.isEmpty() || urlUpdate.isEmpty())
  {
    S_Mode::setConfigOTAMode("ota.json: 'type' or 'url_update' is empty");
    return;
  }
  configLoaded = true;
  Serial.println("OTA: check updates every " + String(checkPeriod) + " seconds (module " + module_type + ")");
}

//------------------------------autoUpdate-------------
void S_OTA::autoUpdate()
{
  Serial.println("Begin autoupdate");
  lastCheckUpdate = S_Common::S_Common::getUTime();
  if (!configLoaded)
  {
    S_Mode::setConfigOTAMode("No ota.json found (autoUpdate)");
    return;
  }
  String serverVersion = getServerVersion("");
  String buildVersion = getBuildVersion();
  Serial.println("Server " + serverVersion + " local: " + buildVersion);
  // Версии вида YYMMDD_HHMM сравниваются как строки (старый формат YYMMDD_HH
  // сравнивается с новым корректно, кроме сборок одного и того же дня)
  if (serverVersion == "0" || serverVersion <= buildVersion)
    return;

  String url_new_version = urlUpdate + "/get_bin/" + module_type;
  Serial.println("Executing update: " + url_new_version);

  ESPhttpUpdate.onStart(update_started);
  ESPhttpUpdate.onEnd(update_finished);
  ESPhttpUpdate.onProgress(update_progress);
  ESPhttpUpdate.onError(update_error);

  WiFiClient wifiClient;
  t_httpUpdate_return ret = ESPhttpUpdate.update(wifiClient, url_new_version);
  switch (ret) {
    case HTTP_UPDATE_FAILED:
      Serial.printf("HTTP_UPDATE_FAILED Error (%d): %s\n", ESPhttpUpdate.getLastError(), ESPhttpUpdate.getLastErrorString().c_str());
      break;
    case HTTP_UPDATE_NO_UPDATES:
      Serial.println("HTTP_UPDATE_NO_UPDATES");
      break;
    case HTTP_UPDATE_OK:
      Serial.println("HTTP_UPDATE_OK"); // обычно сюда не доходим: устройство перезагружается
      break;
  }
}

//------------------------------getServerVersion-------------
// Возвращает версию с сервера или "0" при ошибке
String S_OTA::getServerVersion(const String& get_parameter)
{
  if (!configLoaded)
    return "0";
  WiFiClient wifiClient;
  HTTPClient http;
  String url_string = urlUpdate + "/get_info/" + module_type + get_parameter;
  Serial.println("GetServerVersion from " + url_string);
  if (!http.begin(wifiClient, url_string))
    return "0";

  String version = "0";
  int httpCode = http.GET();
  if (httpCode == HTTP_CODE_OK)
  {
    StaticJsonDocument<256> response;
    DeserializationError error = deserializeJson(response, http.getString());
    if (!error && !response["version"].isNull())
      version = response["version"].as<String>();
    else
      Serial.println("OTA: invalid version response");
  }
  else
  {
    Serial.println("HTTP ERROR: " + String(httpCode));
  }
  http.end();
  return version;
}

String S_OTA::getBuildVersion()
{
  String file_build_version = S_FS::exists("/version") ? S_FS::readFile("/version") : "";
#ifdef FW_BUILD_VERSION
  // Задаётся скриптом scripts/fw_version.py при каждой сборке
  String build_version = FW_BUILD_VERSION;
#else
  // Запасной вариант: время компиляции этого файла
  String build_version = String(BUILD_YEAR - 2000);
  if (BUILD_MONTH < 10) build_version += "0";
  build_version += String(BUILD_MONTH);
  if (BUILD_DAY < 10) build_version += "0";
  build_version += String(BUILD_DAY);
  build_version += "_";
  if (BUILD_HOUR < 10) build_version += "0";
  build_version += String(BUILD_HOUR);
#endif
  if (file_build_version != build_version) {
      File file = LittleFS.open("/version", "w");
      file.print(build_version);
      file.close();
  }
  return build_version;
}

void S_OTA::loop()
{
  // До синхронизации времени интервал считать не от чего
  if (!S_Common::S_Common::timeSynced)
    return;
  unsigned long currentTime = S_Common::S_Common::getUTime();
  if (currentTime - lastCheckUpdate > checkPeriod) {
    autoUpdate();
  }
}

void update_started() {
  Serial.println("CALLBACK:  HTTP update process started");
}

void update_finished() {
  Serial.println("CALLBACK:  HTTP update process finished");
}

void update_progress(int cur, int total) {
  Serial.printf("CALLBACK:  HTTP update process at %d of %d bytes...\n", cur, total);
}

void update_error(int err) {
  Serial.printf("CALLBACK:  HTTP update fatal error code %d\n", err);
}
