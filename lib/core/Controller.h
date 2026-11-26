// Une el ciclo de control (plan §3.2): reglas -> seguridad -> reconciliador. C++ puro.
// La app le pasa cada SystemState y el tiempo; el Controller decide y ordena a los relés.
#pragma once
#include "Reconciler.h"
#include "RelayLink.h"
#include "Rules.h"
#include "Safety.h"

class Controller {
 public:
  static constexpr uint32_t MAX_FORCE_S = 24 * 3600UL;

  Controller(RelayLink& link, const SafetyConfig& safety = SafetyConfig(),
             const ReconcilerConfig& rec = ReconcilerConfig())
      : link_(link), safety_(safety), rec_(rec) {}

  // cfgs debe seguir vivo mientras se use. Reinicia el estado de las reglas (histéresis, esperas).
  void setRelays(const RelayConfig* cfgs, uint8_t n) {
    cfgs_ = cfgs;
    n_ = n > MAX_RELAYS ? MAX_RELAYS : n;
    for (RelayRules& r : rules_) r.reset();
  }

  // Fuerza una acción durante durationS (máx. 24 h) por encima de las reglas, p. ej. desde Telegram.
  // La protección de batería y los tiempos mínimos se siguen aplicando. durationS = 0 lo libera.
  void force(uint8_t i, const Action& a, uint32_t durationS, uint32_t nowMs) {
    if (i >= n_) return;
    if (durationS > MAX_FORCE_S) durationS = MAX_FORCE_S;
    forced_[i] = durationS > 0;
    forcedAction_[i] = a;
    forcedUntilMs_[i] = nowMs + durationS * 1000UL;
    rec_.clearManual(i);  // la orden explícita del usuario sustituye a una anulación manual en curso
  }
  bool isForced(uint8_t i) const { return i < n_ && forced_[i]; }

  void tick(const SystemState& s, uint32_t nowMs) {
    Decision dec[MAX_RELAYS];
    for (uint8_t i = 0; i < n_; i++) {
      dec[i] = rules_[i].evaluate(cfgs_[i], s, rec_.isEnergized(i), nowMs);  // las reglas siguen su curso
      if (forced_[i] && int32_t(nowMs - forcedUntilMs_[i]) >= 0) forced_[i] = false;
      if (forced_[i]) dec[i] = {forcedAction_[i], -1};
    }
    safety_.apply(cfgs_, n_, dec, s, nowMs, cmd_);
    Action desired[MAX_RELAYS];
    for (uint8_t i = 0; i < n_; i++) {
      if (forced_[i] && cmd_[i].reason == Reason::Default) cmd_[i].reason = Reason::Forced;
      desired[i] = cmd_[i].action;
    }
    rec_.tick(link_, n_, desired, nowMs);
  }

  uint8_t size() const { return n_; }
  const Command& command(uint8_t i) const { return cmd_[i]; }  // qué se quiere y por qué
  const Reconciler& reconciler() const { return rec_; }
  const Safety& safety() const { return safety_; }

 private:
  RelayLink& link_;
  const RelayConfig* cfgs_ = nullptr;
  uint8_t n_ = 0;
  RelayRules rules_[MAX_RELAYS];
  Safety safety_;
  Reconciler rec_;
  Command cmd_[MAX_RELAYS];
  bool forced_[MAX_RELAYS] = {};
  Action forcedAction_[MAX_RELAYS];
  uint32_t forcedUntilMs_[MAX_RELAYS] = {};
};
