#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecure.h>

// Якщо використовуєте ESP32 — замініть два рядки вище на:
// #include <WiFi.h>
// #include <HTTPClient.h>

const char* WIFI_SSID     = "(тут має бути назва вашої Wi-Fi мережі)";
const char* WIFI_PASSWORD = "(тут має бути пароль від вашої Wi-Fi мережі)";

// Посилання Ping URL з Healthchecks.io (без /fail на кінці для звичайного пульсу)
const char* HEALTHCHECKS_PING_URL = "(тут має бути Ping URL вашої перевірки на Healthchecks.io)";

const unsigned long PING_INTERVAL_MS = 60000; // кожні 60 секунд
unsigned long lastPingMs = 0;

void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  unsigned long startAttempt = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startAttempt < 20000) {
    delay(500);
  }
}

void sendHealthcheckPing() {
  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClientSecure client;
  client.setInsecure(); // спрощення для HTTPS на мікроконтролері

  HTTPClient http;
  if (http.begin(client, HEALTHCHECKS_PING_URL)) {
    http.GET();
    http.end();
  }
}

void setup() {
  Serial.begin(115200);
  connectWiFi();
  sendHealthcheckPing();
  lastPingMs = millis();
}

void loop() {
  connectWiFi();

  if (millis() - lastPingMs >= PING_INTERVAL_MS) {
    lastPingMs = millis();
    sendHealthcheckPing();
  }

  delay(100);
}
