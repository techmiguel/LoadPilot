// Transporte hacia los relés (ADR 0005/0007/0019). Implementaciones: SmartReleHttp (HTTP), EspNowMaster (ESP-NOW),
// RelayRouter (ESP-NOW con respaldo HTTP), SimRelay (pruebas). C++ puro.
#pragma once
#include <stdint.h>

#include "Rules.h"

struct RelayStatus {
  Action running;  // lo que el relé está ejecutando ahora (encendido, rutina, temporizador…)
  bool on = false;     // con energía en este momento (en una rutina: la fase)
  uint32_t leftS = 0;  // rutina o temporizador: segundos hasta su próximo cambio (0 = no lo dice)
  // El relé se reinició desde la última consulta (corte de luz, OTA): lo que ejecuta ahora es su estado de arranque,
  // no un cambio manual. El reconciliador reenvía la intención en vez de tomarlo como anulación (ADR 0019).
  bool rebooted = false;
};

class RelayLink {
 public:
  virtual ~RelayLink() = default;
  // Envía una intención; el relé la ejecuta por sí mismo (ADR 0006). false = no se pudo entregar.
  virtual bool apply(uint8_t relay, const Action& action) = 0;
  // Consulta qué está ejecutando el relé. false = no responde.
  virtual bool status(uint8_t relay, RelayStatus& out) = 0;
};
