// Reconciliador (plan §3.2): lleva cada relé a la intención aprobada.
//  - Solo envía cuando la intención cambia (reenviar una rutina la reinicia en fase ON, ADR 0006).
//  - Si el envío falla, reintenta con espera creciente.
//  - Consulta el relé periódicamente: si ejecuta algo que el maestro no ordenó, es una anulación manual
//    y se respeta durante overrideS (ADR 0012); después se vuelve a imponer la intención.
//  - Si el relé se reinició (RelayStatus::rebooted), no es manual: se le reenvía la intención (ADR 0019).
//  - Tras arrancar el maestro no ordena nada hasta saber qué ejecuta cada relé: si ya es lo que toca, lo adopta sin
//    reenviarlo y su rutina sigue por donde iba (reenviarla la reiniciaría).
// C++ puro.
#pragma once
#include <stdint.h>

#include "RelayLink.h"
#include "Rules.h"

// Avanza la fase de una rutina (on/off alternos) elapsedS segundos. on/leftS: fase actual y lo que le queda.
inline void advancePhase(uint32_t onS, uint32_t offS, bool& on, uint32_t& leftS, uint32_t elapsedS) {
  if (elapsedS < leftS) {
    leftS -= elapsedS;
    return;
  }
  elapsedS -= leftS;
  on = !on;
  uint32_t period = onS + offS;
  if (!period) {
    leftS = 0;
    return;
  }
  elapsedS %= period;
  for (int k = 0; k < 3; k++) {  // como mucho dos fases dentro de un periodo
    uint32_t d = on ? onS : offS;
    if (elapsedS < d) {
      leftS = d - elapsedS;
      return;
    }
    elapsedS -= d;
    on = !on;
  }
  leftS = 0;
}

struct ReconcilerConfig {
  uint32_t overrideS = 2 * 3600;
  uint32_t pollS = 30;
  uint32_t retryMinS = 5, retryMaxS = 300;
};

class Reconciler {
 public:
  explicit Reconciler(const ReconcilerConfig& cfg = ReconcilerConfig()) : cfg_(cfg) {}
  void tick(RelayLink& link, uint8_t n, const Action* desired, uint32_t nowMs) {
    poll(link, n, nowMs);
    send(link, n, desired, nowMs);
  }
  // Las dos mitades de tick(), para que el Controller sepa qué ejecuta cada relé antes de decidir.
  void poll(RelayLink& link, uint8_t n, uint32_t nowMs);
  void send(RelayLink& link, uint8_t n, const Action* desired, uint32_t nowMs);
  // Lo último que dijo el relé que ejecuta. false = aún no se le ha oído.
  bool heard(uint8_t i, Action& a) const {
    if (i >= MAX_RELAYS || !st_[i].seenValid) return false;
    a = st_[i].seen;
    return true;
  }

  bool isManual(uint8_t i) const { return st_[i].manual; }
  // Lo que se le dejó ordenado (o, si aún no se le ordenó nada, lo que se le oyó): pedirlo otra vez no envía nada.
  Action current(uint8_t i) const { return st_[i].sentValid ? st_[i].sent : st_[i].seen; }
  // Termina una anulación manual ya (p. ej. el usuario fuerza el relé por Telegram): se reenvía la intención.
  void clearManual(uint8_t i) {
    st_[i].manual = false;
    st_[i].sentValid = false;
  }
  bool isReachable(uint8_t i) const { return st_[i].reachable; }
  // Consultar el relé en el próximo paso (p. ej. acaba de anunciarse tras reiniciar: devolverle su orden ya).
  void pollNow(uint8_t i) {
    if (i < MAX_RELAYS) st_[i].pollNow = true;
  }
  // Lo que el relé está ejecutando según lo último sabido (para el excedente FV de las reglas).
  bool isEnergized(uint8_t i) const;
  const Action& sent(uint8_t i) const { return st_[i].sent; }
  // Rutina o temporizador en curso: si está con energía y cuánto falta para su próximo cambio. false = no aplica
  // o no se sabe. Parte de lo último que dijo el relé (o del envío: las rutinas empiezan encendidas).
  bool phase(uint8_t i, uint32_t nowMs, bool& on, uint32_t& leftS) const;
  uint32_t manualLeftS(uint8_t i, uint32_t nowMs) const {
    return st_[i].manual ? (int32_t(st_[i].manualUntilMs - nowMs) > 0 ? (st_[i].manualUntilMs - nowMs) / 1000 : 0) : 0;
  }

 private:
  struct State {
    Action sent, seen;
    bool sentValid = false, seenValid = false, manual = false, reachable = true;
    bool phaseValid = false, phaseOn = false;  // fase de la rutina/temporizador en phaseAtMs
    bool pollNow = false;
    uint32_t phaseLeftS = 0, phaseAtMs = 0;
    uint32_t nextTryMs = 0, backoffS = 0, manualUntilMs = 0, nextPollMs = 0;
  };
  void backoff(State& s, uint32_t nowMs);
  ReconcilerConfig cfg_;
  State st_[MAX_RELAYS];
};
