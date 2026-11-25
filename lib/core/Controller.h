// Une el ciclo de control (plan §3.2): reglas -> seguridad -> reconciliador. C++ puro.
// La app le pasa cada SystemState y el tiempo; el Controller decide y ordena a los relés.
#pragma once
#include "Reconciler.h"
#include "RelayLink.h"
#include "Rules.h"
#include "Safety.h"

class Controller {
 public:
  Controller(RelayLink& link, const SafetyConfig& safety = SafetyConfig(),
             const ReconcilerConfig& rec = ReconcilerConfig())
      : link_(link), safety_(safety), rec_(rec) {}

  // cfgs debe seguir vivo mientras se use. Reinicia el estado de las reglas (histéresis, esperas).
  void setRelays(const RelayConfig* cfgs, uint8_t n) {
    cfgs_ = cfgs;
    n_ = n > MAX_RELAYS ? MAX_RELAYS : n;
    for (RelayRules& r : rules_) r.reset();
  }

  void tick(const SystemState& s, uint32_t nowMs) {
    Decision dec[MAX_RELAYS];
    for (uint8_t i = 0; i < n_; i++) dec[i] = rules_[i].evaluate(cfgs_[i], s, rec_.isEnergized(i), nowMs);
    safety_.apply(cfgs_, n_, dec, s, nowMs, cmd_);
    Action desired[MAX_RELAYS];
    for (uint8_t i = 0; i < n_; i++) desired[i] = cmd_[i].action;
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
};
