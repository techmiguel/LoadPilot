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
  bool forcedOn(uint8_t i) const { return isForced(i) && forcedAction_[i].type != ActionType::Off; }
  // Si ahora se pide encender (on=true) o apagar, cuántos segundos lo retienen los tiempos mínimos (0 = ya).
  uint32_t delayToS(uint8_t i, bool on, uint32_t nowMs) const {
    if (i >= n_ || safety_.approvedOn(i) == on) return 0;
    return safety_.lockLeftS(i, cfgs_[i], nowMs);
  }
  uint32_t forcedLeftS(uint8_t i, uint32_t nowMs) const {
    return isForced(i) && int32_t(forcedUntilMs_[i] - nowMs) > 0 ? (forcedUntilMs_[i] - nowMs) / 1000 : 0;
  }
  // Próximo cambio de las reglas de un relé por paso del tiempo (ver RelayRules::nextChange).
  bool nextChange(uint8_t i, uint32_t nowMs, int8_t& rule, Action& action, uint32_t& inS) const {
    if (i >= n_ || forced_[i] || !rules_[i].nextChange(cfgs_[i], cmd_[i].rule, nowMs, rule, inS)) return false;
    action = cfgs_[i].rules[rule].action;
    return true;
  }

  void tick(const SystemState& s, uint32_t nowMs) {
    onGridChange(s.gridPresent(), nowMs);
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
  void pollNow(uint8_t i) { rec_.pollNow(i); }
  const Safety& safety() const { return safety_; }
  uint32_t overridesCleared() const { return overridesCleared_; }  // para el registro
  // Estado de la red confirmado (30 s): -1 aún sin lectura, 0 sin red, 1 con red. Para avisos sin parpadeos.
  int8_t grid() const { return gridKnown_ ? (grid_ ? 1 : 0) : -1; }

 private:
  // Cuando la red cambia de estado (confirmado GRID_CONFIRM_MS) se anulan los forzados y los cambios manuales:
  // la situación es otra y mandan las reglas (p. ej. "al volver la red, encender" no puede quedar bloqueado por
  // un apagado manual de antes).
  static constexpr uint32_t GRID_CONFIRM_MS = 30000;
  void onGridChange(bool grid, uint32_t nowMs) {
    if (gridKnown_ && grid == grid_) {
      gridPending_ = false;
      return;
    }
    if (!gridKnown_) {  // primera lectura: se toma como punto de partida, sin anular nada
      grid_ = grid;
      gridKnown_ = true;
      return;
    }
    if (!gridPending_) {
      gridPending_ = true;
      gridSinceMs_ = nowMs;
    }
    if (nowMs - gridSinceMs_ < GRID_CONFIRM_MS) return;
    grid_ = grid;
    gridPending_ = false;
    for (uint8_t i = 0; i < n_; i++) {
      if (forced_[i] || rec_.isManual(i)) overridesCleared_++;
      forced_[i] = false;
      if (rec_.isManual(i)) rec_.clearManual(i);
    }
  }
  bool grid_ = false, gridKnown_ = false, gridPending_ = false;
  uint32_t gridSinceMs_ = 0;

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
  uint32_t overridesCleared_ = 0;
};
