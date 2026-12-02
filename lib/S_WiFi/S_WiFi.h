#ifndef _S_WIFI_
#define _S_WIFI_

#include <Arduino.h>
#include "S_Mode.h"

class S_WiFi
{
public:
  // Первичное подключение (вызывается из setup(), блокирующее).
  // Если ни одна известная сеть недоступна — поднимает точку доступа.
  void connect();
  // Вызывается из loop(): следит за связью, переподключается,
  // из режима точки доступа периодически ищет известные сети.
  void WiFiLoop();
  bool isConnected() const;

private:
  enum WiFiMode { MODE_STA, MODE_AP };

  WiFiMode mode = MODE_STA;
  bool wasConnected = false;
  unsigned long disconnectedSince = 0; // millis() момента потери связи
  unsigned long lastAttempt = 0;       // millis() последнего скана/попытки

  bool tryKnownNetworks();
  bool connectTo(const String& ssid, const String& pass);
  bool startAccessPoint();
  void onConnected();
};
#endif
