#include "S_Web.h"
#include "S_NetWatch.h"
#include "S_Devices.h"
#include "S_MQTT.h"

// Объекты из main.cpp
extern S_Devices devices;
extern S_MQTT sMQTT;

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

  S_JsonSettings settings;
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
    S_NetWatch::noteOk(); // запрос дошёл — сеть жива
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
  server.sendHeader("Location", "/spiffs?msg=Uploaded");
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

  server.on("/", withAuth(webHome));
  server.on("/list", withAuth(webFileList)); // JSON со списком файлов (раньше был на "/")
  server.on("/mqtt", withAuth(webMqtt));
  server.on("/settings", withAuth(webSettings));
  server.on("/reset", withAuth(webReset));
  server.on("/wifi", withAuth(webWifi));
  server.on("/spiffs", withAuth(webFSBrowser));
  server.on("/style.css", webStyle); // стиль отдаём без авторизации
  server.on("/update", withAuth(webUpdate));
  server.on("/upload", HTTP_POST, uploadDone, handleFileUpload);
  server.on("/file", withAuth(handleFileRead));
  server.onNotFound([]() { server.send(404, "text/plain", "Not found"); });
  server.begin();
  Serial.println("Web server started");
}

void webServerLoop()
{
  server.handleClient();
}

//========================= Общие элементы страниц =========================

static bool isPost()
{
  return server.method() == HTTP_POST;
}

static String urlEncode(const String& s)
{
  static const char hex[] = "0123456789ABCDEF";
  String out;
  for (unsigned int i = 0; i < s.length(); i++)
  {
    char c = s[i];
    if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.' || c == '/')
      out += c;
    else
    {
      out += '%';
      out += hex[(c >> 4) & 0xF];
      out += hex[c & 0xF];
    }
  }
  return out;
}

// Ответ на POST: redirect (POST-Redirect-GET), чтобы обновление страницы не повторяло действие.
// msg показывается на следующей странице плашкой.
static void redirect(const String& url, const String& msg = "")
{
  String loc = url;
  if (msg.length() > 0)
    loc += String(url.indexOf('?') >= 0 ? "&" : "?") + "msg=" + urlEncode(msg);
  server.sendHeader("Location", loc);
  server.send(303);
}

static String flashMessage()
{
  if (!server.hasArg("msg"))
    return "";
  return "<div class='msg'>" + htmlEscape(server.arg("msg")) + "</div>";
}

static String row(const String& key, const String& value)
{
  return "<div class='row'><span class='k'>" + key + "</span><span class='v'>" + value + "</span></div>";
}

static String pill(const String& text, const char* cls = "")
{
  return "<span class='pill " + String(cls) + "'>" + text + "</span>";
}

// Кнопка, отправляющая POST на текущую страницу. confirmText — вопрос перед отправкой.
static String postButton(const String& action, const String& fields, const String& text,
                         const char* cls = "sm", const String& confirmText = "")
{
  String html = "<form class='in' method='POST'";
  if (confirmText.length() > 0)
    html += " onsubmit=\"return confirm('" + htmlEscape(confirmText) + "')\"";
  html += "><input type='hidden' name='action' value='" + action + "'>" + fields;
  html += "<button class='" + String(cls) + "'>" + text + "</button></form>";
  return html;
}

static String hiddenField(const String& name, const String& value)
{
  return "<input type='hidden' name='" + name + "' value='" + htmlEscape(value) + "'>";
}

static String inputField(const String& label, const String& name, const String& value,
                         const char* type = "text", const String& extra = "")
{
  return "<div><label>" + label + "</label><input type='" + String(type) + "' name='" + name +
         "' value='" + htmlEscape(value) + "' " + extra + "></div>";
}

static String formatUptime(unsigned long sec)
{
  unsigned long days = sec / 86400;
  sec %= 86400;
  char buf[32];
  snprintf(buf, sizeof(buf), "%lud %02lu:%02lu:%02lu", days, sec / 3600, (sec / 60) % 60, sec % 60);
  return String(buf);
}

//---------------------webMenu--------------
// Шапка: название устройства (из global.json) и меню
String webMenu(String current)
//-------------------------------------------
{
  static const char* const items[][2] = {
      {"Home", "/"}, {"MQTT", "/mqtt"}, {"Wi-Fi", "/wifi"},
      {"Settings", "/settings"}, {"Files", "/spiffs"}, {"System", "/update"}};

  S_JsonSettings global;
  global.setSettingsFile(GLOBAL_SETTINGS_FILE);
  String sub = global.getSetting("object", "") + " / " + global.getSetting("room", "") + " / " +
               global.getSetting("device", "");

  String html = "<header class='top'><div class='brand'><b>ESP Switch</b><small>" + htmlEscape(sub) +
                "</small></div><nav>";
  for (auto& item : items)
  {
    html += "<a href='" + String(item[1]) + "'";
    if (current == item[1])
      html += " class='act'";
    html += ">" + String(item[0]) + "</a>";
  }
  html += "</nav></header>";
  return html;
}

// Начало страницы: header.htm + меню + плашка сообщения. head — доп. теги в <head>
static String pageStart(const String& title, const String& current, const String& head = "")
{
  String html = S_FS::readFile("header.htm");
  html.replace("%TITLE%", title + " - ESP Switch");
  html.replace("%BUILD_VERSION%", S_OTA::getBuildVersion());
  html.replace("%HEAD%", head);
  html += webMenu(current);
  html += flashMessage();
  return html;
}

// Подвал страниц: подставляем версию прошивки.
// Версию с OTA-сервера здесь не запрашиваем — это HTTP-запрос на каждую страницу.
String webFooter()
{
  String footer = S_FS::readFile("footer.htm");
  footer.replace("%BUILD_VERSION%", S_OTA::getBuildVersion());
  return footer;
}

static bool writeJsonPretty(const char* path, const JsonDocument& doc)
{
  File file = LittleFS.open(path, "w");
  if (!file)
    return false;
  serializeJsonPretty(doc, file);
  file.close();
  return true;
}

//========================= MQTT: состояние =========================

static String mqttStateText(int state)
{
  switch (state)
  {
    case -4: return "timeout";
    case -3: return "connection lost";
    case -2: return "server unreachable";
    case -1: return "disconnected";
    case 0: return "connected";
    case 1: return "bad protocol";
    case 2: return "client id rejected";
    case 3: return "server unavailable";
    case 4: return "bad user or password";
    case 5: return "not authorized";
    default: return "state " + String(state);
  }
}

// Короткая строка «куда подключены» для главной и страницы MQTT
static String mqttSummary()
{
  if (!sMQTT.configured())
    return pill("off") + " no active config";
  const MQTTConfig& c = sMQTT.getActiveConfig();
  String where = htmlEscape(sMQTT.getActiveName()) + " &middot; " + htmlEscape(c.server) + ":" + String(c.port);
  if (sMQTT.connected())
    return pill("connected", "on") + " " + where;
  return pill(mqttStateText(sMQTT.state()), "err") + " " + where;
}

//========================= Страницы =========================

void webFileList()
{
  S_FS fs = S_FS();
  server.send(200, "application/json", fs.listDir("/"));
}

// Значение датчика: дробные — с одним знаком после запятой
static String formatValue(JsonVariantConst v)
{
  if (v.isNull())
    return "&mdash;";
  if (v.is<float>() && !v.is<long>())
  {
    float f = v.as<float>();
    return isnan(f) ? String("&mdash;") : String(f, 1);
  }
  return htmlEscape(v.as<String>());
}

// Форма максимального времени работы реле
static String maxOnForm(const String& relay, unsigned long maxOn)
{
  return "<form method='POST' action='/' class='mt'>" + hiddenField("action", "max_on") + hiddenField("relay", relay) +
         "<div class='f2'>" +
         inputField("Max on time (0 = no limit)", "max_on", maxOn ? S_Relay::formatDuration(maxOn) : String("0"),
                    "text", "placeholder='50, 30m, 4h, 1h30m' required") +
         "<div class='acts' style='align-items:end'><button>Save</button></div></div>"
         "<p class='muted'>The relay turns off by itself after this time, even without Wi-Fi. "
         "Applies to any switch-on: web, MQTT, automation. If automation keeps the relay on longer, "
         "it stops until the sensor reaches the off threshold or you change the settings.</p></form>";
}

//--------------------- webHome -------------
// Главная: реле (с кнопками), датчики, состояние системы.
void webHome()
//-------------------------------------------
{
  if (isPost())
  {
    String relay = server.arg("relay");
    String msg;
    if (server.arg("action") == "auto")
    {
      // Режим и пороги автоматики
      if (!devices.setAuto(relay, server.arg("mode"), server.arg("on").toFloat(), server.arg("off").toFloat()))
        msg = relay + ": not saved, check thresholds (hysteresis required)";
      else
        msg = relay + ": automation saved";
    }
    else if (server.arg("action") == "max_on")
    {
      if (!devices.setMaxOn(relay, server.arg("max_on")))
        msg = relay + ": wrong time. Examples: 50, 30m, 4h, 1h30m, 0 (no limit)";
      else
        msg = relay + ": max on time saved";
    }
    else if (server.hasArg("set"))
    {
      // Переключение реле: relay=<имя>&set=on|off
      if (!devices.relayCommand(relay, server.arg("set") == "on" ? "on" : "off", "web"))
        msg = relay + " is controlled by automation. Switch it to manual first";
    }
    sMQTT.publish(false); // сразу сообщаем новое состояние (если MQTT подключён)
    redirect("/", msg);
    return;
  }

  // Автообновление раз в 15 с, но не пока открыты настройки автоматики или идёт ввод
  String html = pageStart("Home", "/",
                          "<script>setInterval(function(){if(!document.querySelector('details[open]')&&"
                          "!document.activeElement.matches('input,select'))location.replace('/')},15000)</script>");

  // Реле
  DynamicJsonDocument relays = devices.getJsonRelayValuesForPublish();
  JsonObject relayObj = relays.as<JsonObject>();
  if (relayObj.size() > 0)
  {
    const S_Auto& automation = devices.getAuto();
    html += "<div class='card'><h2>Relays</h2>";
    for (JsonPair kv : relayObj)
    {
      String name = kv.key().c_str();
      String nameHtml = htmlEscape(name);
      bool on = kv.value().as<String>() == "on";
      const S_Auto::Thermostat* t = automation.find(name);
      bool controlled = automation.isControlling(name);
      const S_Relay& relayList = devices.getRelays();
      int idx = relayList.indexOf(name);
      unsigned long maxOn = idx >= 0 ? relayList.get(idx).maxOn : 0;
      unsigned long left = idx >= 0 ? relayList.remainingSec(idx) : 0;

      html += "<div class='relay'><div class='row'><span><b>" + nameHtml + "</b> " +
              (on ? pill("ON", "on") : pill("OFF"));
      if (t)
      {
        html += " " + pill(S_Auto::modeName(t->mode), t->mode == S_Auto::MANUAL ? "" : "auto");
        if (t->locked)
          html += " " + pill("locked", "err");
      }
      if (on && left > 0)
        html += " <span class='muted'>off in " + S_Relay::formatDuration(left) + "</span>";
      html += "</span>";
      if (controlled)
        html += "<span class='muted'>automatic</span>";
      else
      {
        html += "<form class='in' method='POST' action='/'>" + hiddenField("relay", name);
        html += on ? "<button name='set' value='off' class='sec'>Turn off</button>"
                   : "<button name='set' value='on'>Turn on" +
                         (maxOn ? " for " + S_Relay::formatDuration(maxOn) : String("")) + "</button>";
        html += "</form>";
      }
      html += "</div>";

      if (t)
      {
        String unit = devices.getUnit(t->device, t->parameter);
        String value = isnan(t->value) ? String("no data") : String(t->value, 1) + " " + unit;
        String onLabel = t->heat ? "On below" : "On above";
        String offLabel = t->heat ? "Off above" : "Off below";
        html += "<div class='muted'>" + htmlEscape(t->device + " · " + t->parameter) + ": <b>" + value + "</b> &middot; " +
                onLabel + " " + String(t->onAt, 1) + " &middot; " + offLabel + " " + String(t->offAt, 1) +
                (t->status.length() ? " &middot; " + htmlEscape(t->status) : "") + "</div>";
        html += "<details><summary>Settings</summary><form method='POST' action='/'>" +
                hiddenField("action", "auto") + hiddenField("relay", name) + "<div class='f3'>";
        html += "<div><label>Mode</label><select name='mode'>";
        for (S_Auto::Mode m : {S_Auto::AUTO, S_Auto::BACKUP, S_Auto::MANUAL})
          html += "<option value='" + S_Auto::modeName(m) + "'" + (m == t->mode ? " selected" : "") + ">" +
                  S_Auto::modeName(m) + "</option>";
        html += "</select></div>";
        html += inputField(onLabel + ", " + unit, "on", String(t->onAt, 1), "number", "step='0.1' required");
        html += inputField(offLabel + ", " + unit, "off", String(t->offAt, 1), "number", "step='0.1' required");
        html += "</div><p class='muted'>auto: the device controls the relay. backup: Home Assistant controls it "
                "while MQTT is online, the device takes over when MQTT is lost. manual: commands only.</p>"
                "<div class='acts'><button>Save</button></div></form>" +
                maxOnForm(name, maxOn) + "</details>";
      }
      else
        html += "<details><summary>Settings</summary>" + maxOnForm(name, maxOn) + "</details>";
      html += "</div>";
    }
    html += "</div>";
  }

  // Датчики: {"Устройство": {"параметр": значение, ...}, ...}
  DynamicJsonDocument sensors = devices.getJsonSensorValuesForPublish();
  JsonObject sensorObj = sensors.as<JsonObject>();
  if (sensorObj.size() > 0)
  {
    html += "<div class='card'><h2>Sensors</h2><div class='grid'>";
    for (JsonPair dev : sensorObj)
    {
      String devName = dev.key().c_str();
      if (!dev.value().is<JsonObject>())
        continue;
      for (JsonPair param : dev.value().as<JsonObject>())
      {
        String paramName = param.key().c_str();
        html += "<div class='tile'><div class='l'>" + htmlEscape(devName) + " &middot; " + htmlEscape(paramName) +
                "</div><div class='n'>" + formatValue(param.value()) + "<small>" +
                devices.getUnit(devName, paramName) + "</small></div></div>";
      }
    }
    html += "</div></div>";
  }

  // Состояние
  html += "<div class='card'><h2>Status</h2>";
  html += row("MQTT", "<a href='/mqtt'>" + mqttSummary() + "</a>");
  if (WiFi.status() == WL_CONNECTED)
    html += row("Wi-Fi", htmlEscape(WiFi.SSID()) + " &middot; " + String(WiFi.RSSI()) + " dBm &middot; " +
                             WiFi.localIP().toString());
  else
    html += row("Wi-Fi", pill("not connected", "err"));
  html += row("Time", S_Common::S_Common::getTime());
  html += row("Uptime", formatUptime(millis() / 1000));
  html += "</div>";

  html += webFooter();
  server.send(200, "text/html", html);
}

//--------------------- webMqtt -------------
// Конфиги MQTT из mqtt.json: {"Имя": {"Server","Port","User","Password","Period","Active"}, ...}
// Активен первый с Active=1. Переключение — без перезагрузки (sMQTT.reload()).
void webMqtt()
//-------------------------------------------
{
  if (isPost())
  {
    String action = server.arg("action");

    if (action == "topic")
    {
      DynamicJsonDocument global(256);
      global["object"] = server.arg("object");
      global["room"] = server.arg("room");
      global["device"] = server.arg("device");
      writeJsonPretty(GLOBAL_SETTINGS_FILE, global);
      sMQTT.reload();
      redirect("/mqtt", "Topic saved");
      return;
    }

    DynamicJsonDocument doc(2048);
    if (!S_FS::readJsonFile(MQTT_SETTINGS_FILE, doc) || !doc.is<JsonObject>())
      doc.to<JsonObject>();
    JsonObject root = doc.as<JsonObject>();
    String name = server.arg("name");
    name.trim();
    String msg;

    if (action == "activate" || action == "disable")
    {
      for (JsonPair kv : root)
        kv.value()["Active"] = (action == "activate" && name == kv.key().c_str()) ? 1 : 0;
      msg = action == "activate" ? "Switched to " + name : String("MQTT disabled");
    }
    else if (action == "delete")
    {
      root.remove(name);
      msg = "Deleted " + name;
    }
    else if (action == "save")
    {
      String orig = server.arg("orig");
      if (name.isEmpty() || server.arg("server").isEmpty())
      {
        redirect("/mqtt?edit=" + urlEncode(orig), "Name and server are required");
        return;
      }
      String password = server.arg("password"); // пустое поле = оставить прежний пароль
      bool active = false;
      if (orig.length() > 0 && root.containsKey(orig))
      {
        JsonObject old = root[orig];
        if (password.isEmpty())
          password = old["Password"] | "";
        active = (old["Active"] | 0) == 1;
        if (orig != name)
          root.remove(orig);
      }
      JsonObject c = root.containsKey(name) ? root[name].as<JsonObject>() : root.createNestedObject(name);
      long port = server.arg("port").toInt();
      long period = server.arg("period").toInt();
      c["Server"] = server.arg("server");
      c["Port"] = port > 0 ? port : 1883;
      c["User"] = server.arg("user");
      c["Password"] = password;
      c["Period"] = period >= 10 ? period : 10;
      c["Active"] = active ? 1 : 0;
      c["Discovery"] = server.hasArg("discovery");
      msg = "Saved " + name;
    }

    if (doc.overflowed())
    {
      redirect("/mqtt", "Too many MQTT configs, not saved");
      return;
    }
    writeJsonPretty(MQTT_SETTINGS_FILE, doc);
    sMQTT.reload();
    redirect("/mqtt", msg);
    return;
  }

  DynamicJsonDocument doc(2048);
  S_FS::readJsonFile(MQTT_SETTINGS_FILE, doc);
  JsonObject root = doc.as<JsonObject>();

  String html = pageStart("MQTT", "/mqtt");

  // Состояние
  const MQTTConfig& active = sMQTT.getActiveConfig();
  html += "<div class='card'><h2>Connection</h2>";
  html += row("State", mqttSummary());
  if (sMQTT.configured())
  {
    html += row("User", active.user.isEmpty() ? String("&mdash;") : htmlEscape(active.user));
    html += row("Root topic", htmlEscape(sMQTT.getRootTopic()));
    html += row("Publish period", String(active.periodSec) + " s");
    html += row("HA discovery", active.discovery ? htmlEscape(active.discoveryPrefix) + "/&hellip;" : String("off"));
  }
  html += "</div>";

  // Список конфигов
  html += "<div class='card'><h2>Servers</h2>";
  if (root.size() == 0)
    html += "<p class='muted'>No configs yet.</p>";
  for (JsonPair kv : root)
  {
    String name = kv.key().c_str();
    JsonObject c = kv.value().as<JsonObject>();
    bool isActive = sMQTT.configured() && name == sMQTT.getActiveName();
    String server_ = c["Server"] | "";
    int port = c["Port"] | 1883;
    html += "<div class='row'><span><b>" + htmlEscape(name) + "</b> " + (isActive ? pill("active", "on") : "") +
            "<br><span class='muted'>" + htmlEscape(server_) + ":" + String(port) + "</span></span><span class='acts'>";
    String nameField = hiddenField("name", name);
    if (!isActive)
      html += postButton("activate", nameField, "Use");
    html += "<a class='btn sm sec' href='/mqtt?edit=" + urlEncode(name) + "'>Edit</a>";
    html += postButton("delete", nameField, "Delete", "sm red", "Delete " + name + "?");
    html += "</span></div>";
  }
  html += "<div class='acts mt'><a class='btn sm' href='/mqtt?edit='>Add server</a>";
  if (sMQTT.configured())
    html += postButton("disable", "", "Disable MQTT", "sm sec", "Disconnect from MQTT?");
  html += "</div></div>";

  // Форма добавления / редактирования
  if (server.hasArg("edit"))
  {
    String orig = server.arg("edit");
    JsonObject c = root[orig];
    bool exists = !c.isNull();
    html += "<div class='card'><h2>" + String(exists ? "Edit server" : "New server") + "</h2>";
    html += "<form method='POST' action='/mqtt'>" + hiddenField("action", "save") + hiddenField("orig", exists ? orig : "");
    html += "<div class='f2'>";
    html += inputField("Name", "name", exists ? orig : "", "text", "required");
    html += inputField("Server", "server", c["Server"] | "", "text", "required");
    html += inputField("Port", "port", String((int)(c["Port"] | 1883)), "number");
    html += inputField("Publish period, s", "period", String((int)(c["Period"] | 10)), "number", "min='10'");
    html += inputField("User", "user", c["User"] | "");
    html += inputField("Password", "password", "", "password",
                       exists ? "placeholder='unchanged' autocomplete='new-password'" : "autocomplete='new-password'");
    bool discovery = c["Discovery"] | true;
    html += "</div><label><input type='checkbox' name='discovery' value='1'" + String(discovery ? " checked" : "") +
            "> Home Assistant discovery (devices appear in HA automatically)</label>";
    html += "<div class='acts mt'><a class='btn sec' href='/mqtt'>Cancel</a><button>Save</button></div></form></div>";
  }

  // Топик
  S_JsonSettings global;
  global.setSettingsFile(GLOBAL_SETTINGS_FILE);
  html += "<div class='card'><h2>Topic</h2><p class='muted'>Root topic: object/room/device/. "
          "Commands: &lt;root&gt;set/&lt;relay&gt; with on, off or time (50, 30m, 4h); "
          "&lt;root&gt;set/&lt;relay&gt;/max_on, /mode, /on_below&hellip;</p>";
  html += "<form method='POST' action='/mqtt'>" + hiddenField("action", "topic") + "<div class='f2'>";
  html += inputField("Object", "object", global.getSetting("object", ""), "text", "required");
  html += inputField("Room", "room", global.getSetting("room", ""), "text", "required");
  html += inputField("Device", "device", global.getSetting("device", ""), "text", "required");
  html += "</div><div class='acts mt'><button>Save</button></div></form></div>";

  html += webFooter();
  server.send(200, "text/html", html);
}

//-------------------- webWifi --------------
// Сохранённые сети в /wifi.json: {"SSID": "password", ...}
void webWifi()
//-------------------------------------------
{
  if (isPost())
  {
    DynamicJsonDocument doc(1024);
    if (!S_FS::readJsonFile(WIFI_JSON, doc) || !doc.is<JsonObject>())
      doc.to<JsonObject>();
    String ssid = server.arg("ssid");
    String action = server.arg("action");
    String msg;
    if (action == "add" && ssid.length() > 0)
    {
      doc[ssid] = server.arg("password");
      msg = "Saved " + ssid + ". Used on next reconnect or reboot";
    }
    else if (action == "delete")
    {
      doc.remove(ssid);
      msg = "Deleted " + ssid;
    }
    if (doc.overflowed())
      msg = "Too many networks, not saved";
    else
      writeJsonPretty(WIFI_JSON, doc);
    redirect("/wifi", msg);
    return;
  }

  String html = pageStart("Wi-Fi", "/wifi");

  html += "<div class='card'><h2>Connection</h2>";
  if (WiFi.getMode() & WIFI_AP)
    html += row("Access point", htmlEscape(WiFi.softAPSSID()) + " &middot; " + WiFi.softAPIP().toString());
  if (WiFi.status() == WL_CONNECTED)
  {
    html += row("Network", pill("connected", "on") + " " + htmlEscape(WiFi.SSID()));
    html += row("IP", WiFi.localIP().toString());
    html += row("Signal", String(WiFi.RSSI()) + " dBm");
  }
  else
    html += row("Network", pill("not connected", "err"));
  html += row("MAC", WiFi.macAddress());
  html += "</div>";

  // Сохранённые сети (пароли не показываем)
  DynamicJsonDocument doc(1024);
  S_FS::readJsonFile(WIFI_JSON, doc);
  html += "<div class='card'><h2>Saved networks</h2><p class='muted'>The device connects to the first visible network from this list.</p>";
  for (JsonPair kv : doc.as<JsonObject>())
  {
    String ssid = kv.key().c_str();
    html += "<div class='row'><span>" + htmlEscape(ssid) + "</span>" +
            postButton("delete", hiddenField("ssid", ssid), "Delete", "sm red", "Delete " + ssid + "?") + "</div>";
  }
  html += "</div>";

  // Добавление сети + поиск
  html += "<div class='card'><h2>Add network</h2><form method='POST' action='/wifi'>" + hiddenField("action", "add");
  html += "<div class='f2'>";
  html += inputField("SSID", "ssid", "", "text", "id='ssid' required");
  html += inputField("Password", "password", "", "password", "autocomplete='new-password'");
  html += "</div><div class='acts mt'><a class='btn sec' href='/wifi?scan=1'>Scan networks</a><button>Save</button></div></form>";
  if (server.hasArg("scan"))
  {
    int n = WiFi.scanNetworks(); // блокирует на ~2 с
    html += "<div class='mt'>";
    for (int i = 0; i < n; i++)
    {
      String ssid = htmlEscape(WiFi.SSID(i));
      html += "<div class='row'><span>" + ssid + (WiFi.encryptionType(i) == ENC_TYPE_NONE ? " (open)" : "") +
              " <span class='muted'>" + String(WiFi.RSSI(i)) + " dBm</span></span>" +
              "<button class='sm sec' type='button' onclick=\"document.getElementById('ssid').value=this.dataset.s\" data-s='" +
              ssid + "'>Use</button></div>";
    }
    if (n <= 0)
      html += "<p class='muted'>No networks found</p>";
    WiFi.scanDelete();
    html += "</div>";
  }
  html += "</div>";

  html += webFooter();
  server.send(200, "text/html", html);
}

//--------------------webSettings---------------
// /settings.json: Config_User / Config_Pass (вход в веб), AP_Pass (точка доступа)
void webSettings()
//-------------------------------------------
{
  S_JsonSettings settings;
  settings.setSettingsFile(SETTINGS_JSON);

  if (isPost())
  {
    String msg = "Saved";
    String user = server.arg("config_user");
    user.trim();
    settings.setSetting("Config_User", user.isEmpty() ? String("admin") : user);
    // Пароли: пустое поле = оставить прежний
    if (server.hasArg("no_pass"))
      settings.setSetting("Config_Pass", "");
    else if (server.arg("config_pass").length() > 0)
      settings.setSetting("Config_Pass", server.arg("config_pass"));
    String apPass = server.arg("ap_pass");
    if (apPass.length() > 0)
    {
      if (apPass.length() >= 8)
        settings.setSetting("AP_Pass", apPass);
      else
        msg = "Saved, but access point password must be at least 8 characters";
    }
    settings.writeSettings();
    redirect("/settings", msg);
    return;
  }

  bool protectedWeb = settings.getSetting("Config_Pass", "").length() > 0;
  bool customAp = settings.getSetting("AP_Pass", "").length() >= 8;

  String html = pageStart("Settings", "/settings");
  html += "<form method='POST' action='/settings'>";
  html += "<div class='card'><h2>Web access</h2>";
  html += row("Password protection", protectedWeb ? pill("on", "on") : pill("off", "err"));
  html += "<div class='f2'>";
  html += inputField("User", "config_user", settings.getSetting("Config_User", "admin"));
  html += inputField("New password", "config_pass", "", "password",
                     "placeholder='unchanged' autocomplete='new-password'");
  html += "</div><label><input type='checkbox' name='no_pass'> Remove password (open access)</label></div>";

  html += "<div class='card'><h2>Access point</h2><p class='muted'>Started when no saved Wi-Fi network is available.</p>";
  html += row("Password", customAp ? String("custom") : pill("default", "err"));
  html += inputField("New password (min 8 characters)", "ap_pass", "", "password",
                     "placeholder='unchanged' autocomplete='new-password'");
  html += "</div><div class='acts'><button>Save</button></div></form>";

  html += webFooter();
  server.send(200, "text/html", html);
}

//------------------------------------ webFSBrowser -------
void webFSBrowser()
//-------------------------------------------
{
  if (isPost())
  {
    String action = server.arg("action");
    String fileName = server.arg("filename");
    if (!fileName.startsWith("/"))
      fileName = "/" + fileName;

    if (action == "new" || action == "save")
    {
      File file = LittleFS.open(fileName, "w");
      if (!file)
      {
        redirect("/spiffs", "Can't write " + fileName);
        return;
      }
      if (action == "save")
        file.print(server.arg("content"));
      file.close();
      redirect("/spiffs?edit=" + urlEncode(fileName),
               action == "save" ? "Saved " + fileName + ". Config changes apply after reboot" : "Created " + fileName);
    }
    else if (action == "delete")
    {
      LittleFS.remove(fileName);
      redirect("/spiffs", "Deleted " + fileName);
    }
    else if (action == "format")
    {
      LittleFS.format();
      redirect("/spiffs", "Formatted");
    }
    else
      redirect("/spiffs");
    return;
  }

  String html = pageStart("Files", "/spiffs");

  FSInfo info;
  LittleFS.info(info);
  html += "<div class='card'><h2>Files</h2><p class='muted'>Used " + String(info.usedBytes / 1024) + " of " +
          String(info.totalBytes / 1024) + " KB</p>";
  Dir dir = LittleFS.openDir("/");
  while (dir.next())
  {
    String name = "/" + dir.fileName();
    String enc = urlEncode(name);
    html += "<div class='row'><span>" + htmlEscape(dir.fileName()) + " <span class='muted'>" +
            String(dir.fileSize()) + " B</span></span><span class='acts'>";
    html += "<a class='btn sm sec' href='/spiffs?view=" + enc + "'>View</a>";
    html += "<a class='btn sm sec' href='/spiffs?edit=" + enc + "'>Edit</a>";
    html += postButton("delete", hiddenField("filename", name), "Delete", "sm red", "Delete " + name + "?");
    html += "</span></div>";
  }
  html += "</div>";

  if (server.hasArg("view"))
  {
    String name = server.arg("view");
    html += "<div class='card'><h2>" + htmlEscape(name) + "</h2><pre>" + htmlEscape(S_FS::readFile(name.c_str())) +
            "</pre></div>";
  }
  if (server.hasArg("edit"))
  {
    String name = server.arg("edit");
    html += "<div class='card'><h2>Edit " + htmlEscape(name) + "</h2><form method='POST' action='/spiffs'>" +
            hiddenField("action", "save") + hiddenField("filename", name) + "<textarea name='content'>" +
            htmlEscape(S_FS::readFile(name.c_str())) + "</textarea>" +
            "<div class='acts mt'><a class='btn sec' href='/spiffs'>Close</a><button>Save</button></div></form></div>";
  }

  html += "<div class='card'><h2>New file</h2><form method='POST' action='/spiffs'>" + hiddenField("action", "new") +
          inputField("Name", "filename", "", "text", "required") +
          "<div class='acts mt'><button>Create</button></div></form></div>";
  html += "<div class='card'><h2>Upload</h2><form method='POST' action='/upload' enctype='multipart/form-data'>"
          "<input name='filename' type='file' required><div class='acts mt'><button>Upload</button></div></form></div>";

  html += webFooter();
  server.send(200, "text/html", html);
}

//------------------- webStyle --------------
void webStyle()
//-------------------------------------------
{
  // В header.htm ссылка с ?v=<версия прошивки>, поэтому кэш можно держать долго
  server.sendHeader("Cache-Control", "max-age=86400");
  server.send(200, "text/css", S_FS::readFile("style.css")); // с text/plain браузер стиль не применит
}

void webReset()
{
  ESP.restart();
}

//-------------------- webUpdate (System) --------------
void webUpdate()
//-------------------------------------------
{
  String module_type = S_OTA::module_type;
  String url_update = S_OTA::urlUpdate;
  String version = S_OTA::getBuildVersion();

  if (server.hasArg("reboot"))
  {
    String html = pageStart("Rebooting", "/update", "<meta http-equiv='refresh' content='20;url=/'>");
    html += "<div class='card'><h2>Rebooting</h2><p>The page will reload in 20 seconds.</p></div>";
    html += webFooter();
    server.send(200, "text/html", html);
    delay(500); // даём ответу уйти
    ESP.restart();
    return;
  }
  if (server.hasArg("otaupdate"))
  {
    Serial.println("OTAWEB update request");
    // Сначала отдаём страницу: при успешном обновлении устройство перезагрузится
    // и ответить уже не сможет.
    String html = pageStart("Updating", "/update", "<meta http-equiv='refresh' content='60;url=/update'>");
    html += "<div class='card'><h2>Update started</h2><p>If the server has a newer firmware, "
            "the device will install it and reboot.</p><a class='btn sec' href='/update'>Back</a></div>";
    html += webFooter();
    server.send(200, "text/html", html);
    S_OTA::autoUpdate();
    return;
  }

  String html = pageStart("System", "/update");

  html += "<div class='card'><h2>Device</h2>";
  html += row("Module type", htmlEscape(module_type));
  html += row("Firmware", version);
  html += row("Uptime", formatUptime(millis() / 1000));
  html += row("Last reset", htmlEscape(ESP.getResetReason()));
  html += row("Network check", htmlEscape(S_NetWatch::statusText()));
  String watchRestart = S_NetWatch::lastRestart();
  if (watchRestart.length() > 0)
    html += row("Last network restart", htmlEscape(watchRestart));
  html += row("Free memory", String(ESP.getFreeHeap()) + " B");
  html += row("Firmware size", String(ESP.getSketchSize() / 1024) + " KB, free for OTA " +
                                   String(ESP.getFreeSketchSpace() / 1024) + " KB");
  html += row("Flash", String(ESP.getFlashChipRealSize() / 1024 / 1024) + " MB");
  html += row("Chip ID", String(ESP.getChipId(), HEX));
  String ds = devices.getDsInfo();
  if (ds.length() > 0)
    html += row("DS18B20 on bus", "<small>" + ds + "</small>");
  html += "</div>";

  html += "<div class='card'><h2>Firmware update</h2>";
  html += row("Update server", htmlEscape(url_update));
  if (server.hasArg("otaupdateinfo"))
  {
    String result;
    WiFiClient client;
    HTTPClient http;
    http.begin(client, url_update + "?info=true&module=" + module_type);
    int httpCode = http.GET();
    if (httpCode == HTTP_CODE_OK)
    {
      String payload = http.getString();
      if (payload.length() > 0 && payload != "firmware type error")
      {
        result = htmlEscape(payload);
        if (payload != version)
          result += " <a class='btn sm' href='/update?otaupdate=true'>Install</a>";
        else
          result += " " + pill("up to date", "on");
      }
      else
        result = pill("server error", "err");
    }
    else
      result = pill(httpCode > 0 ? "HTTP " + String(httpCode) : http.errorToString(httpCode), "err");
    http.end();
    html += row("Server version", result);
  }
  html += "<div class='acts mt'><a class='btn sec' href='/update?otaupdateinfo=true'>Check for update</a></div></div>";

  html += "<div class='card'><h2>Maintenance</h2><div class='acts'>"
          "<a class='btn red' href='/update?reboot=true' onclick=\"return confirm('Reboot the device?')\">Reboot</a>"
          "</div></div>";

  html += webFooter();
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
