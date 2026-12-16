// Relés simulados para pruebas: guardan lo que se les ordena y permiten simular cortes y cambios manuales.
#pragma once
#include "RelayLink.h"

class SimRelay : public RelayLink {
 public:
  Action running[MAX_RELAYS];
  bool online[MAX_RELAYS];
  SimRelay() {
    for (bool& o : online) o = true;
  }
  uint32_t applyCount[MAX_RELAYS] = {};
  bool rebooted[MAX_RELAYS] = {};  // la próxima consulta dirá que se reinició (y se borra)

  bool apply(uint8_t i, const Action& a) override {
    if (i >= MAX_RELAYS || !online[i]) return false;
    running[i] = a;
    applyCount[i]++;
    return true;
  }
  bool status(uint8_t i, RelayStatus& out) override {
    if (i >= MAX_RELAYS || !online[i]) return false;
    out.running = running[i];
    out.rebooted = rebooted[i];
    rebooted[i] = false;
    return true;
  }
};
