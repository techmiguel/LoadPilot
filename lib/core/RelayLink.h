// Transporte hacia los relés (ADR 0005/0007). Implementaciones: SmartReleHttp (F2), SimRelay (pruebas),
// ESP-NOW (etapa cliente). C++ puro.
#pragma once
#include <stdint.h>

#include "Rules.h"

struct RelayStatus {
  Action running;  // lo que el relé está ejecutando ahora (encendido, rutina, temporizador…)
};

class RelayLink {
 public:
  virtual ~RelayLink() = default;
  // Envía una intención; el relé la ejecuta por sí mismo (ADR 0006). false = no se pudo entregar.
  virtual bool apply(uint8_t relay, const Action& action) = 0;
  // Consulta qué está ejecutando el relé. false = no responde.
  virtual bool status(uint8_t relay, RelayStatus& out) = 0;
};
