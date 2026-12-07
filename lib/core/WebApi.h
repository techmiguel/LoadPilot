// Formatos de la API web (plan F4/F5), en C++ puro para probarlos en PC:
//   GET /api/status     -> encodeStatus()  (JSON)
//   GET /api/history    -> sampleCsv…()    (CSV, una muestra por minuto)
//   GET /api/events     -> eventCsv…()     (CSV, un evento por línea con su motivo)
// La configuración (GET/POST /api/config) usa ConfigCodec.
#pragma once
#include <stddef.h>

#include "History.h"
#include "Safety.h"

struct RelayView {
  const char* name = "";
  Command cmd;            // lo que se quiere y por qué
  bool manual = false;    // anulación manual en curso (ADR 0012)
  bool reachable = true;  // responde
  bool energized = false; // con energía según lo último sabido
  bool phaseKnown = false, phaseOn = false;  // rutina/temporizador: fase actual y lo que le queda
  uint32_t phaseLeftS = 0;
  int8_t nextRule = -1;    // próxima regla que mandará por tiempo, y en cuánto
  Action nextAction;
  uint32_t nextInS = 0;
  uint32_t forcedLeftS = 0, manualLeftS = 0;
  uint32_t holdLeftS = 0;  // retenido por su tiempo mínimo (encendido/apagado): cuánto falta
  bool forcedOn = false;   // con forcedLeftS: forzado a encender (si no, a apagar)
  bool autoMode = true;    // false = automático desactivado: solo obedece a Manual (ADR 0021)
  RuleStep step = RuleStep::None;  // paso del comportamiento que manda
  const char* link = "";  // por dónde responde: "ESP-NOW", "Wi-Fi" o "" (aún no se sabe)
  const char* fw = "";    // versión de su firmware (si habla ESP-NOW)
};

struct StatusView {
  const char* version = "";
  uint32_t uptimeS = 0;
  uint32_t epoch = 0;     // 0 = sin hora válida
  bool dryRun = true;
  bool solar = false;     // hay paneles (Ajustes)
  bool inverterOk = false;
  bool batteryCritical = false;
  const SystemState* state = nullptr;
  float socVoltage = NAN;  // SOC solo por tensión (para comparar)
  uint32_t reads = 0, fails = 0, freeHeap = 0;
  const char* inverterInfo = nullptr;  // identidad y enlace del inversor (SPI-10K-UP: n.º de serie, USB)
  bool espnowBadKey = false;  // llegan mensajes ESP-NOW con otra clave: un relé tiene otra contraseña
  uint8_t nRelays = 0;
  RelayView relays[MAX_RELAYS];
};

size_t encodeStatus(const StatusView& v, char* buf, size_t size);  // 0 si no cabe

size_t sampleCsvHeader(char* buf, size_t size);
size_t sampleCsv(const Sample& s, char* buf, size_t size);
size_t eventCsvHeader(char* buf, size_t size);
size_t eventCsv(const Event& e, char* buf, size_t size);
