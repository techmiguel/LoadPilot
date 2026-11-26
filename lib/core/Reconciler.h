// Reconciliador (plan §3.2): lleva cada relé a la intención aprobada.
//  - Solo envía cuando la intención cambia (reenviar una rutina la reinicia en fase ON, ADR 0006).
//  - Si el envío falla, reintenta con espera creciente.
//  - Consulta el relé periódicamente: si ejecuta algo que el maestro no ordenó, es una anulación manual
//    y se respeta durante overrideS (ADR 0012); después se vuelve a imponer la intención.
// C++ puro.
#pragma once
#include <stdint.h>

#include "RelayLink.h"
#include "Rules.h"

struct ReconcilerConfig {
  uint32_t overrideS = 2 * 3600;
  uint32_t pollS = 30;
  uint32_t retryMinS = 5, retryMaxS = 300;
};

class Reconciler {
 public:
  explicit Reconciler(const ReconcilerConfig& cfg = ReconcilerConfig()) : cfg_(cfg) {}
  void tick(RelayLink& link, uint8_t n, const Action* desired, uint32_t nowMs);

  bool isManual(uint8_t i) const { return st_[i].manual; }
  // Termina una anulación manual ya (p. ej. el usuario fuerza el relé por Telegram): se reenvía la intención.
  void clearManual(uint8_t i) {
    st_[i].manual = false;
    st_[i].sentValid = false;
  }
  bool isReachable(uint8_t i) const { return st_[i].reachable; }
  // Lo que el relé está ejecutando según lo último sabido (para el excedente FV de las reglas).
  bool isEnergized(uint8_t i) const;
  const Action& sent(uint8_t i) const { return st_[i].sent; }

 private:
  struct State {
    Action sent, seen;
    bool sentValid = false, seenValid = false, manual = false, reachable = true;
    uint32_t nextTryMs = 0, backoffS = 0, manualUntilMs = 0, nextPollMs = 0;
  };
  ReconcilerConfig cfg_;
  State st_[MAX_RELAYS];
};
