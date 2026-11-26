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

}  // namespace

bool RelayRules::step(const Condition& c, CondState& st, const SystemState& s, const RelayConfig& cfg,
                      bool relayOn, uint32_t nowMs) {
  bool t = target(c, valueOf(c.var, s, cfg, relayOn), st.latched);
  // Primera evaluación: las confirmaciones cortas (≤ 5 min, filtran parpadeos) se aceptan en el acto. Las largas
  // miden una duración ("lleva 3 h sin red") que tras un reinicio no se conoce: se esperan enteras.
  if (!initialized_ && (c.holdS <= SHORT_HOLD_S || !t)) {
    st.latched = t;
    st.pending = false;
  } else if (t == st.latched) {
    st.pending = false;
  } else {
    if (!st.pending) {
      st.pending = true;
      st.sinceMs = nowMs;
    }
    if (nowMs - st.sinceMs >= uint32_t(c.holdS) * 1000UL) {
      st.latched = t;
      st.pending = false;
    }
  }
  return st.latched;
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
