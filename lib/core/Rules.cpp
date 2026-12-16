#include "Rules.h"

namespace {

float valueOf(Var v, const SystemState& s, const RelayConfig& cfg, bool relayOn) {
  switch (v) {
    case Var::Grid: return s.gridPresent() ? 1 : 0;
    case Var::Soc: return s.socPct;
    case Var::BatteryV: return s.inv.batteryVoltageV;
    case Var::PvW: return s.inv.pvPowerW;
    case Var::PvSurplusW:
      // Sin sumar el consumo propio, encender la carga "se come" el excedente y la regla oscila.
      return s.inv.pvPowerW - s.inv.loadPowerW + (relayOn ? cfg.nominalW : 0);
    case Var::LoadW: return s.inv.loadPowerW;
    case Var::TimeOfDay: return s.minuteOfDay < 0 ? NAN : s.minuteOfDay;
    case Var::Alarm: return s.inv.alarms ? 1 : 0;
  }
  return NAN;
}

// Valor al que tiende la condición ahora, aplicando histéresis respecto a su estado aceptado.
bool target(const Condition& c, float x, bool latched) {
  if (isnan(x)) return false;  // dato desconocido: la condición no se cumple
  switch (c.op) {
    case Op::Lt: return latched ? !(x > c.value + c.value2) : x < c.value;
    case Op::Gt: return latched ? !(x < c.value - c.value2) : x > c.value;
    case Op::Is: return (x >= 0.5f) == (c.value >= 0.5f);
    case Op::InWindow:
      return c.value <= c.value2 ? (x >= c.value && x < c.value2) : (x >= c.value || x < c.value2);
  }
  return false;
}

// Espera para aceptar un cambio. Op::Is con value2 > 0 tiene otra para soltarse: "sin red" se acepta en 30 s y se
// suelta value2 segundos después de volver la red (plantilla "en apagón").
uint32_t holdS(const Condition& c, bool latched) {
  return latched && c.op == Op::Is && c.value2 > 0 ? uint32_t(c.value2) : c.holdS;
}

}  // namespace

bool RelayRules::step(const Condition& c, CondState& st, const SystemState& s, const RelayConfig& cfg,
                      bool relayOn, uint32_t nowMs) {
  bool t = target(c, valueOf(c.var, s, cfg, relayOn), st.latched);
  // Primera evaluación: las confirmaciones cortas (≤ 5 min, filtran parpadeos) se aceptan en el acto. Las largas
  // miden una duración ("lleva 3 h sin red") que tras un reinicio no se conoce: se esperan enteras.
  if (!initialized_ && !st.latched && (c.holdS <= SHORT_HOLD_S || !t)) {  // latched aquí = sembrada (seed)
    st.latched = t;
    st.pending = false;
  } else if (t == st.latched) {
    st.pending = false;
  } else {
    if (!st.pending) {
      st.pending = true;
      st.sinceMs = nowMs;
    }
    if (nowMs - st.sinceMs >= holdS(c, st.latched) * 1000UL) {
      st.latched = t;
      st.pending = false;
    }
  }
  return st.latched;
}

void RelayRules::seed(const RelayConfig& cfg, const Action& running) {
  // Apagado o lo de por defecto no necesita regla (y sembrar un corte por batería solo retrasaría el encendido).
  if (running.type == ActionType::Off || running == cfg.defaultAction) return;
  for (uint8_t r = 0; r < cfg.nRules && r < MAX_RULES; r++) {
    if (cfg.rules[r].action != running) continue;
    for (uint8_t i = 0; i < cfg.rules[r].nCond && i < MAX_CONDITIONS; i++) st_[r][i] = {true, false, 0};
    return;
  }
}

bool RelayRules::nextChange(const RelayConfig& cfg, int8_t current, uint32_t nowMs, int8_t& rule,
                            uint32_t& inS) const {
  uint8_t end = current < 0 ? cfg.nRules : uint8_t(current);
  bool found = false;
  for (uint8_t r = 0; r < end && r < MAX_RULES; r++) {
    bool ok = true, waits = false;
    uint32_t eta = 0;
    for (uint8_t i = 0; i < cfg.rules[r].nCond && i < MAX_CONDITIONS; i++) {
      const CondState& c = st_[r][i];
      if (c.latched && !c.pending) continue;  // se cumple y sigue
      if (c.latched || !c.pending) {           // deja de cumplirse, o no se cumple
        ok = false;
        break;
      }
      uint32_t holdMs = holdS(cfg.rules[r].cond[i], false) * 1000UL, e = nowMs - c.sinceMs;
      uint32_t left = e >= holdMs ? 0 : (holdMs - e + 999) / 1000;
      if (left > eta) eta = left;
      waits = true;
    }
    if (ok && waits && (!found || eta < inS)) {
      found = true;
      rule = int8_t(r);
      inS = eta;
    }
  }
  // La regla que manda se suelta sola tras su espera de salida: rule = nRules (la acción por defecto).
  if (!found && current >= 0 && current < cfg.nRules)
    for (uint8_t i = 0; i < cfg.rules[current].nCond && i < MAX_CONDITIONS; i++) {
      const Condition& k = cfg.rules[current].cond[i];
      const CondState& c = st_[current][i];
      if (!c.latched || !c.pending || k.op != Op::Is || !(k.value2 > 0)) continue;
      uint32_t holdMs = holdS(k, true) * 1000UL, e = nowMs - c.sinceMs;
      rule = int8_t(cfg.nRules);
      inS = e >= holdMs ? 0 : (holdMs - e + 999) / 1000;
      return true;
    }
  return found;
}

Decision RelayRules::evaluate(const RelayConfig& cfg, const SystemState& s, bool relayOn, uint32_t nowMs) {
  Decision d;
  d.action = cfg.defaultAction;
  for (uint8_t r = 0; r < cfg.nRules && r < MAX_RULES; r++) {
    bool all = true;
    // Se evalúan todas las condiciones (sin cortocircuito) para que histéresis y esperas avancen siempre.
    for (uint8_t i = 0; i < cfg.rules[r].nCond && i < MAX_CONDITIONS; i++)
      all = step(cfg.rules[r].cond[i], st_[r][i], s, cfg, relayOn, nowMs) && all;
    if (all && d.rule < 0) {
      d.action = cfg.rules[r].action;
      d.rule = int8_t(r);
    }
  }
  initialized_ = true;
  return d;
}
