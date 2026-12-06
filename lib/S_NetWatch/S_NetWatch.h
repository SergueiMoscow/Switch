#ifndef _S_NETWATCH_
#define _S_NETWATCH_

#include <Arduino.h>

// Сторож сети. Бывает, что ESP8266 считает себя подключённым к Wi-Fi, но сеть «мёртвая»:
// не отвечает даже на ping, MQTT не публикуется. Само это не проходит.
//
// Признаки живой сети (noteOk): удачная публикация MQTT, входящее сообщение, запрос к вебу.
// Если их нет check_after секунд — пингуем роутер (или host из конфига):
//   отвечает — сеть в порядке (выключен брокер — не наша проблема);
//   не отвечает — переподключаем Wi-Fi;
//   не отвечает restart_after проверок подряд — перезагрузка (причина в /last_restart.json).
//
// Необязательный /netwatch.json:
//   {"host": "192.168.1.1", "check_after": 120, "restart_after": 3}
//   host — кого пинговать (по умолчанию шлюз), restart_after: 0 — не перезагружать.
class S_NetWatch {
public:
    static void begin();
    static void noteOk();
    // wifiConnected — WiFi.status() == WL_CONNECTED в режиме клиента
    static void loop(bool wifiConnected);

    // Для страницы System
    static String statusText();
    static String lastRestart(); // "" — перезагрузок сторожем не было

private:
    static void startProbe();
    static void onProbeDone(bool ok);
    static void restart(const String& reason);
};

#endif
