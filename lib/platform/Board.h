// Lo que cambia entre placas (ADR 0003, 0023): ESP8266 (D1 Mini, casa) y ESP32-S3 (cliente). El resto del firmware
// usa esto y no pregunta por la placa. En ESP8266 son las llamadas de siempre; en ESP32, su equivalente.
#pragma once
#include <Arduino.h>

#if defined(ARDUINO_ARCH_ESP8266)
#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>
#include <ESP8266mDNS.h>
using LpWebServer = ESP8266WebServer;
#elif defined(ARDUINO_ARCH_ESP32)
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_random.h>
using LpWebServer = WebServer;
#ifndef RANDOM_REG32
#define RANDOM_REG32 esp_random()
#endif
#else
#error "Placa no soportada"
#endif

namespace board {

// Zona horaria de Cuba (la del ESP8266: TZ_America_Havana).
constexpr char TZ_HAVANA[] = "CST5CDT,M3.2.0/0,M11.1.0/1";

uint32_t chipId();
String resetReason();
// Último reinicio por fallo (excepción o watchdog): el detalle va en resetDetail() de main.cpp.
bool resetWasFault();
uint32_t maxFreeBlock();
uint32_t freeStack();
uint32_t heapLow();  // memoria libre mínima desde la llamada anterior (en ESP32, la de ahora)
uint32_t heapLowPeek();  // la misma, sin empezar de nuevo la cuenta
void mdnsUpdate();
void wifiNoSleep();  // con el módem dormido no se oye a los relés por ESP-NOW
bool hostByName(const char* host, IPAddress& ip, uint32_t timeoutMs);

// Memoria que sobrevive a un reinicio (no a un corte de luz): 128 palabras de 4 bytes, como la memoria RTC de
// usuario del ESP8266. `slot` en palabras. Reparto: 32 BootGuard, 40 netwatch, 44 held, 60 fwtrace.
void rtcRead(uint32_t slot, void* data, size_t size);
void rtcWrite(uint32_t slot, const void* data, size_t size);

}  // namespace board
