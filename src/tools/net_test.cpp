// Herramienta: diagnóstico de red del maestro por USB (no usa el inversor).
// Conecta a la Wi-Fi de include/secrets.h, sincroniza la hora, abre HTTPS con api.telegram.org midiendo la
// memoria que consume TLS (para F6) y busca SmartRele en la red por mDNS.
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266mDNS.h>
#include <TZ.h>
#include <WiFiClientSecure.h>
#include <time.h>

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.printf("\n# prueba de red · heap %u\n", ESP.getFreeHeap());
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.begin(LP_WIFI_SSID, LP_WIFI_PASS);
  for (int i = 0; i < 60 && WiFi.status() != WL_CONNECTED; i++) delay(500);
  if (WiFi.status() != WL_CONNECTED) {
    Serial.printf("# Wi-Fi: SIN CONEXION a la red configurada (estado %d)\n", WiFi.status());
    return;
  }
  Serial.printf("# Wi-Fi: OK  IP %s  puerta %s  RSSI %d dBm  canal %d\n", WiFi.localIP().toString().c_str(),
                WiFi.gatewayIP().toString().c_str(), WiFi.RSSI(), WiFi.channel());

  configTime(TZ_America_Havana, "pool.ntp.org", "time.google.com");
  time_t now = 0;
  for (int i = 0; i < 40 && (now = time(nullptr)) < 1700000000; i++) delay(250);
  Serial.printf("# hora: %s", now > 1700000000 ? ctime(&now) : "SIN HORA (NTP no responde)\n");

  uint32_t heapBefore = ESP.getFreeHeap();
  {
    BearSSL::WiFiClientSecure tls;
    tls.setInsecure();               // shortcut: solo para medir; F6 validará el certificado de Telegram
    tls.setBufferSizes(4096, 512);   // búferes reducidos: lo que intentará F6 en el D1 Mini
    uint32_t t0 = millis();
    bool ok = tls.connect("api.telegram.org", 443);
    Serial.printf("# HTTPS api.telegram.org: %s en %lu ms · heap durante TLS %u (usa %u) · bloque %u\n",
                  ok ? "OK" : "FALLO", (unsigned long)(millis() - t0), ESP.getFreeHeap(),
                  heapBefore - ESP.getFreeHeap(), ESP.getMaxFreeBlockSize());
    if (ok) {
      tls.print("GET /bot/getMe HTTP/1.1\r\nHost: api.telegram.org\r\nConnection: close\r\n\r\n");
      String status = tls.readStringUntil('\n');
      Serial.printf("# respuesta: %s\n", status.c_str());  // 404 sin token = internet y TLS funcionan
    } else {
      char err[80];
      tls.getLastSSLError(err, sizeof err);
      Serial.printf("# error TLS: %s\n", err);
    }
  }

  if (MDNS.begin("loadpilot-test")) {
    int n = MDNS.queryService("http", "tcp");
    Serial.printf("# mDNS: %d servicios http\n", n);
    for (int i = 0; i < n; i++)
      Serial.printf("#   %s.local -> %s\n", MDNS.hostname(i).c_str(), MDNS.IP(i).toString().c_str());
  }
  Serial.printf("# fin · heap %u\n", ESP.getFreeHeap());
}

void loop() { MDNS.update(); }
