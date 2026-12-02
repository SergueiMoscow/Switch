#include "S_Web.h"

ESP8266WebServer server(80);
File fsUploadFile;
#define WIFI_JSON "/wifi.json"         // формат: {"SSID": "password", ...}
#define SETTINGS_JSON "/settings.json" // прочие настройки со страницы /settings

#define SECRET_FILE "/secret.txt"       // секрет для заголовка 'secret' (для сервера)
#define AUTH_REALM "ESP-Switch"

//------------------------- Авторизация -------------------------
// Доступ разрешён, если выполнено одно из условий:
//  - защита не настроена: нет ни Config_Pass в /settings.json, ни /secret.txt (как раньше);
//  - заголовок 'secret' совпадает с содержимым /secret.txt (для сервера);
//  - Basic auth: Config_User / Config_Pass из /settings.json (для браузера).
// Функция ничего не отправляет клиенту — её можно звать и из загрузчика файлов.
static bool isAuthorized()
{
  String secret = S_FS::exists(SECRET_FILE) ? S_FS::readFile(SECRET_FILE) : "";
  secret.trim();

  S_Settings settings;
  settings.setSettingsFile(SETTINGS_JSON);
  String user = settings.getSetting("Config_User", "admin");
  String pass = settings.getSetting("Config_Pass", "");

  if (secret.isEmpty() && pass.isEmpty())
    return true; // защита не настроена

  if (!secret.isEmpty() && server.hasHeader("secret") && server.header("secret") == secret)
    return true;

  if (!pass.isEmpty() && server.authenticate(user.c_str(), pass.c_str()))
    return true;

  return false;
}

// Проверяет доступ; если его нет — отвечает 401 и возвращает false.
static bool requireAuth()
{
  if (isAuthorized())
    return true;
  Serial.println("Web: unauthorized request to " + server.uri());
  server.requestAuthentication(BASIC_AUTH, AUTH_REALM);
  return false;
}

// Обёртка для server.on(): обработчик вызывается только после авторизации
static std::function<void(void)> withAuth(void (*handler)())
{
  return [handler]() {
    if (requireAuth())
      handler();
  };
}

// Экранирование для вставки текста в HTML (имена и содержимое файлов)
static String htmlEscape(const String& text)
{
  String out;
  out.reserve(text.length() + 16);
  for (unsigned int i = 0; i < text.length(); i++)
  {
    char c = text[i];
    switch (c)
    {
      case '&': out += F("&amp;"); break;
      case '<': out += F("&lt;"); break;
      case '>': out += F("&gt;"); break;
      case '"': out += F("&quot;"); break;
      case '\'': out += F("&#39;"); break;
      default: out += c;
    }
  }
  return out;
}

// Финальный обработчик /upload (вызывается после handleFileUpload)
static void uploadDone()
{
  if (!requireAuth())
    return;
  server.sendHeader("Location", "/spiffs");
  server.send(303);
}

void handleFileUpload() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    // Файл пишется ДО вызова uploadDone, поэтому доступ проверяем и здесь
    if (!isAuthorized()) {
      Serial.println("Upload rejected: unauthorized");
      return; // fsUploadFile остаётся закрытым, данные не пишутся
    }
    String filename = upload.filename;
    if (!filename.startsWith("/")) filename = "/" + filename;
    Serial.println("Upload file start " + filename);
    fsUploadFile = LittleFS.open(filename, "w");
    if (!fsUploadFile) {
      Serial.println("Error creating file " + filename);
    }
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (fsUploadFile) {
      fsUploadFile.write(upload.buf, upload.currentSize);
    }
  } else if (upload.status == UPLOAD_FILE_END || upload.status == UPLOAD_FILE_ABORTED) {
    if (fsUploadFile) {
      fsUploadFile.close();
    }
    Serial.println("Upload end, size: " + String(upload.totalSize));
    // Ответ отправляет uploadDone(). Раньше здесь тоже отправлялся ответ — получалось два.
  }
}


//-------------------------------------------
void webServerSetup()
//-------------------------------------------
{
  Serial.println("WebServerSetup begin");
  // Без этого server.hasHeader("secret") всегда false
  server.collectHeaders("secret");

  server.on("/", withAuth(test));
  server.on("/settings", withAuth(webSettings));
  server.on("/reset", withAuth(webReset));
  server.on("/wifi", withAuth(webWifi));
  server.on("/spiffs", withAuth(webFSBrowser));
  server.on("/style.css", webStyle); // стиль отдаём без авторизации
  server.on("/update", withAuth(webUpdate));
  server.on("/upload", HTTP_POST, uploadDone, handleFileUpload);
  server.on("/file", withAuth(handleFileRead));
  server.begin();
  Serial.println("Web server started");
}

void webServerLoop()
{
  server.handleClient();
}

void test()
{
  S_FS fs = S_FS();
  // listDir уже возвращает JSON-строку. Раньше она ещё раз оборачивалась
  // через JSONVar/JSON.stringify и приходила как строка в кавычках.
  server.send(200, "application/json", fs.listDir("/"));
}

//---------------------webMenu--------------
String webMenu(String current)
//-------------------------------------------
{
  static const String menuItems[] = {"Wifi", "Operate", "Settings", "Servers", "Automation", "System", "Update"};
  static const String menuLinks[] = {"/wifi", "/operate", "/settings", "/servers", "/automation", "/system", "/update"};
  int menuCount = 7;
  String output = "<div class=\"page_top\"><div class='page_tabs'><table class='menu'><tr>";
  for (int i = 0; i < menuCount; i++)
  {
    output += "<td>";
    if (current != menuLinks[i])
    {
      output += "<a href='";
      output += menuLinks[i];
      output += "'>";
    }
    output += "<span>";
    output += menuItems[i];
    output += "</span>";
    if (current != menuLinks[i])
      output += "</a>";
    output += "</td>";
  }
  output += "</table></div></div>";
  return output;
}

//--------------------webSettings---------------
void webSettings()
//-------------------------------------------
{
  // S_FS fs = S_FS();
  S_Settings settings = S_Settings();
  // Не wifi.json! Там словарь SSID -> пароль, и лишние ключи S_WiFi принял бы за сети.
  settings.setSettingsFile(SETTINGS_JSON);
  String output = "";
  if (server.hasArg("ssid") && server.hasArg("wifi_pass") && server.hasArg("hostname"))
  {
    // write settings to file /settings.json
    settings.setSetting("Wifi_Ssid", server.arg("ssid"));
    settings.setSetting("Wifi_Pass", server.arg("wifi_pass"));
    settings.setSetting("Wifi_HostName", server.arg("hostname"));
    settings.setSetting("Config_User", server.arg("config_user"));
    settings.setSetting("Config_Pass", server.arg("config_pass"));
    settings.setSetting("Rely1_Name", server.arg("rely1"));
    settings.setSetting("Rely2_Name", server.arg("rely2"));
    settings.setSetting("Manage_Buttons", (server.hasArg("manageButtons") ? "on" : "off"));

    settings.writeSettings();
    // fs.writeFile(WIFI_JSON, JSON.stringify(settings).c_str());
    // writeSettings();
  }
  // web page
  //output += fs.readFile("header.htm");
  output += S_FS::readFile("header.htm");
  output += webMenu("/settings");
//  output += settings.stringReplace(fs.readFile("settings.htm"));
  output += settings.stringReplace(S_FS::readFile("settings.htm"));
  //output += fs.readFile("footer.htm");
  output += S_FS::readFile("footer.htm");
  // String output2 = settings.stringReplace(output);
  server.send(200, "text/html", output);
}

//------------------------------------ webFSBrowser -------
void webFSBrowser()
//-------------------------------------------
{
  String page_content = "";
  String fileName;
  // int fileSize;
  LittleFS.begin();
  // download
  // https://esp32.com/viewtopic.php?t=11307
  // AsyncWebServerResponse *response = server.beginResponse(LittleFS, server.arg("filename"), String(), true);
  Serial.println("Вход: webFSBrowser");
  if (server.hasArg("format"))
  {
    Serial.println("Formatting");
    LittleFS.format();
    page_content += "Formatted";
  }

  if (server.hasArg("upload"))
  {
    // Добавить upload отсюда:
    //  https://github.com/espressif/arduino-esp32/blob/master/libraries/WebServer/examples/FSBrowser/FSBrowser.ino
    //  для 8266 интересный пример
    //  https://esp8266-arduinoide.ru/fswebserver/
    page_content += "Upload file ";
    page_content += htmlEscape(server.arg("filename"));
    Serial.println("File: " + server.arg("filename"));
    Serial.println("Upload: " + server.arg("upload"));
  }
  if (server.hasArg("NewFile"))
  {
    page_content += "NewFile ";
    page_content += htmlEscape(server.arg("NewItemName"));
    File file = LittleFS.open(server.arg("NewItemName"), "w");
    if (!file)
    {
      Serial.println("Failed to create file " + server.arg("NewItemName"));
      page_content += " Can't create file";
    }
    else
    {
      file.close();
    }
    page_content += "<br>";
  }
  if (server.hasArg("save"))
  {
    File file = LittleFS.open(server.arg("filename"), "w");
    if (!file)
    {
      Serial.println("Failed to open file for writing " + server.arg("filename"));
      page_content += "<b>Can't save file</b><br>";
    }
    else
    {
      file.print(server.arg("fileContent"));
      file.close();
      Serial.println("File saved: " + server.arg("filename"));
    }
  }
  if (server.hasArg("delete"))
  {
    LittleFS.remove(server.arg("delete"));
  }
#ifdef ESP32
  File root = LittleFS.open("/");
#elif ESP8266
  Dir root = LittleFS.openDir("/");
#endif
  page_content += "<form method ='POST' action=''>";
  page_content += "<input type='text' name='NewItemName'><br>";
  page_content += "<button name='NewFile'>New File</button>";
  page_content += "</form>";
  page_content += "<form method =\"POST\" action=\"/upload\" enctype=\"multipart/form-data\" content-type=\"multipart/form-data\">";
  page_content += "<br><input name='filename' type='file'><br>";
  page_content += "<input type='submit' name='upload' value='upload file'>";
  page_content += "</form>";
  // page_content += "[";
  page_content += "<br>";
  page_content += "<table border='1'>";
#ifdef ESP32
  File file = root.openNextFile();
  while (file)
  {
    fileName = file.name();
    // fileSize = file.size();
#endif
#ifdef ESP8266
    while (root.next())
    {
      File file = root.openFile("r");
      fileName = root.fileName();
#endif
      page_content += "<tr><td>";
      if (file.isDirectory())
        page_content += "<b>";
      page_content += htmlEscape(fileName);
      if (file.isDirectory())
        page_content += "</b>";
      page_content += "</td><td>";
      page_content += String(file.size());
      page_content += "</td>";
      // view
      page_content += "<td><a href=\"?view=";
      page_content += htmlEscape(file.name());
      page_content += "\"><button>View</button></a></td>";
      // edit
      page_content += "<td><a href=\"?edit=";
      page_content += htmlEscape(file.name());
      page_content += "\"><button>Edit</button></a></td>";
      // delete
      page_content += "<td><a href=\"?delete=";
      page_content += htmlEscape(file.name());
      page_content += "\"><button>Delete</button></a></td>";

      page_content += "</tr>";
#ifdef ESP32
      file = root.openNextFile();
    }
#endif
#ifdef ESP8266
  }
#endif
  page_content += "</table>";
  if (server.hasArg("view"))
  {
    File file = LittleFS.open(server.arg("view"), "r");
    if (!file)
    {
      Serial.println("Failed to open file for reading");
      page_content += "<b>Failed to open file for reading</b>";
    }
    else
    {
      page_content += "<hr>";
      while (file.available())
      {
        page_content += htmlEscape(file.readString());
        page_content += "<br>";
      }
      page_content += "<br>";
      page_content += "<hr>";
      file.close();
    }
  }
  if (server.hasArg("edit"))
  {
    page_content += "<form method='POST' action=''>";
    File file = LittleFS.open(server.arg("edit"), "r");
    page_content += "<hr><textarea rows=\"10\" cols=\"45\" name=\"fileContent\">";
    if (file)
    {
      while (file.available())
        page_content += htmlEscape(file.readString());
      file.close();
    }
    page_content += "</textarea><br>";
    page_content += "<input type='hidden' name='filename' value='";
    page_content += htmlEscape(server.arg("edit"));
    page_content += "'>";
    page_content += "<button name='save'>Save</button>";
    page_content += "<hr>";
    page_content += "</form>";
  }
  server.send(200, "text/html", page_content);
}

//-------------------- webWifi --------------
void webWifi()
//-------------------------------------------
{
  S_Settings settings = S_Settings();
  settings.setSettingsFile(WIFI_JSON);
  String output = "";
  if (server.hasArg("ssid") && server.hasArg("wifi_pass") && server.arg("ssid").length() > 0)
  {
    // write settings to file /wifi.json
    settings.setSetting(server.arg("ssid"), server.arg("wifi_pass"));
    settings.writeSettings();
  }
  // web page
  //output += fs.readFile("header.htm");
  output += S_FS::readFile("header.htm");
  output += webMenu("/wifi");
  //output += settings.stringReplace(fs.readFile("wifi.htm"));
  output += settings.stringReplace(S_FS::readFile("wifi.htm"));
  //output += fs.readFile("footer.htm");
  output += S_FS::readFile("footer.htm");
  // String output2 = settings.stringReplace(output);
  server.send(200, "text/html", output);
}

//------------------- webStyle --------------
void webStyle()
//-------------------------------------------
{
  //S_FS fs = S_FS();
  String output = S_FS::readFile("style.css");
  server.send(200, "text/css", output); // с text/plain браузер стиль не применит
}

//--------------------- webLogin ------------
// void webLogin()
//-------------------------------------------
// {
//   Serial.println("Web login");
//   if (server.hasArg("login") && server.hasArg("pass"))
//   {
//     if (String(server.arg("login")) == commonSettings.getSetting("Config_User", "admin") &&
//         String(server.arg("pass")) == commonSettings.getSetting("Config_Pass", "admin"))
//     {
//     //  webOperate(); Нет в этом проекте
//       return;
//     }
//   }
//   String output = readFile("/index.htm");
//   server.send(200, "text/html", output);
// }

void webReset()
{
  ESP.restart();
}

void webUpdate() {

  Serial.println("WebUpdate");
  String html = S_FS::readFile("header.htm");
  JSONVar otaSettings = JSON.parse(S_FS::readFile("ota.json"));
  String module_type = S_Settings::delQuotes(otaSettings["type"]);
  String url_update = S_Settings::delQuotes(otaSettings["url_update"]);
  String version = S_OTA::getBuildVersion();
  html += "<title>";
  html += module_type;
  html += "</title></head>";
  html += webMenu("/update");
  html += "<br><br><a href='/update?reboot=true'>Reboot</a>";
  html += "<br><br><a href='/update?serialcheck=true'>Serialcheck</a>";

  html += "<br>";

  html += "<br><a href='/update?otaupdateinfo=true'>OTAWEB firmware check</a>";

  if (ESP.getFlashChipSize() > 900000)
  {
    html += "<br><font color=\"red\">Check your new firmware compile time size! must be 1mbyte+</font>";
  }
  else
  {
    html += "<br><font color=\"red\">Your flash ";
    html += String(ESP.getFlashChipSize());
    html += " bytes only, it's too small for OTA WEB</font>";
  }
  //s += "<br><a href='/update&otaupdate'>OTAWEB firmware update</a>";

  html += "<br>";
  html += "module type: ";
  html += module_type;
  html += "<br>";
  html += "module fw: ";
  html += version;
  WiFiClient espClient;

  if (server.hasArg("otaupdateinfo"))
  {
    html += "<br>";
    html += "server firmware: ";
    html += url_update + "?info=true&module=" + module_type;

    HTTPClient http;
    http.begin(espClient, url_update + "?info=true&module=" + module_type);
    int httpCode = http.GET();
    if (httpCode > 0) {
      // file found at server
      if (httpCode == HTTP_CODE_OK) {
        String payload = http.getString();
        if (payload.length() > 0 && payload != "firmware type error")
        {
          html += payload;
          if (payload != version)
            html += "<br><a href='/update?otaupdate=true'>OTAWEB firmware update</a>";
        }
        else
          html += "server error";
      }
    } else {
      html += "[HTTP] GET... failed";
    }

    http.end();
  }
  else if (server.hasArg("otaupdate"))
  {
    Serial.println("OTAWEB update request");
    // Сначала отдаём страницу: при успешном обновлении устройство перезагрузится
    // и ответить уже не сможет.
    html += "<br><br>Update started. If the server has a newer firmware, ";
    html += "the device will reboot. <a href='/update'>Back</a>";
    html += "</html>";
    server.send(200, "text/html", html);
    S_OTA::autoUpdate();
    return;
  }
  else if (server.hasArg("serialcheck"))
  {
    Serial.println("serial check");
    server.sendHeader("Location", "/update");
    server.send(303);
    return;
  }
  else if (server.hasArg("reboot"))
  {
    html = "<html><head>";
    html += "<meta http-equiv=\"refresh\" content=\"20;url=/\">";
    html += "</head><body>Rebooting, redirecting in 20 s</body></html>";
    server.send(200, "text/html", html);
    delay(500); // даём ответу уйти
    ESP.restart();
    return;
  }
  html += "</html>";
  server.send(200, "text/html", html);
}

void handleFileRead() {
  if (!server.hasArg("path")) {
      server.send(400, "text/plain", "Missing 'path' parameter");
      return;
  }

  String filePath = server.arg("path");
  if (!filePath.startsWith("/")) {
      filePath = "/" + filePath; // Добавляем ведущий слэш, если его нет
  }

  S_FS fs;
  if (!fs.exists(filePath.c_str())) {
      server.send(404, "text/plain", "File not found: " + filePath);
      return;
  }

  String fileContent = S_FS::readFile(filePath.c_str());
  if (fileContent.length() == 0) {
      server.send(500, "text/plain", "Failed to read file or file is empty: " + filePath);
      return;
  }

  server.send(200, "text/plain", fileContent);
  Serial.println("Served file content from: " + filePath);
}
