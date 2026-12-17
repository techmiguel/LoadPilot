#include "ConfigValidate.h"
#include "Text.h"

namespace {

bool finiteNum(float v) { return !isnan(v) && !isinf(v); }

const char* validateAction(const Action& a) {
  switch (a.type) {
    case ActionType::Off:
    case ActionType::On: return nullptr;
    case ActionType::Cycle:
      if (a.onS < MIN_CYCLE_PHASE_S || a.offS < MIN_CYCLE_PHASE_S) return TXT("rutina: cada fase debe durar 5 min o mas");
      if (a.onS > 24 * 3600UL || a.offS > 24 * 3600UL) return TXT("rutina: cada fase debe durar 24 h o menos");
      return nullptr;
    case ActionType::OnFor:
      if (a.onS < 60 || a.onS > 24 * 3600UL) return TXT("encender durante: entre 1 min y 24 h");
      return nullptr;
  }
  return TXT("accion desconocida");
}

const char* validateCondition(const Condition& c) {
  if (!finiteNum(c.value) || !finiteNum(c.value2)) return TXT("condicion: valor no numerico");
  if (c.holdS > 43200) return TXT("condicion: la espera no puede superar 12 h");
  switch (c.op) {
    case Op::Lt:
    case Op::Gt:
      if (c.var == Var::Grid || c.var == Var::Alarm || c.var == Var::TimeOfDay) return TXT("condicion: comparacion no valida");
      if (c.value2 < 0) return TXT("condicion: histeresis negativa");
      if (c.var == Var::Soc && (c.value < 0 || c.value > 100)) return TXT("condicion: SOC fuera de 0-100 %");
      return nullptr;
    case Op::Is:
      if (c.var != Var::Grid && c.var != Var::Alarm) return TXT("condicion: 'es' solo vale para red o alarma");
      if (c.value2 < 0 || c.value2 > 43200) return TXT("condicion: la espera no puede superar 12 h");
      return nullptr;
    case Op::InWindow:
      if (c.var != Var::TimeOfDay) return TXT("condicion: franja solo vale para la hora");
      if (c.value < 0 || c.value >= 1440 || c.value2 < 0 || c.value2 >= 1440) return TXT("condicion: hora fuera de 00:00-23:59");
      if (c.value == c.value2) return TXT("condicion: franja vacia");
      return nullptr;
  }
  return TXT("condicion desconocida");
}

}  // namespace

const char* validate(const RelayConfig& c) {
  if (c.name[0] == 0) return TXT("rele: falta el nombre");
  if (c.nRules > MAX_RULES) return TXT("rele: demasiadas reglas");
  if (!finiteNum(c.nominalW) || c.nominalW < 0 || c.nominalW > 10000) return TXT("rele: consumo nominal fuera de rango");
  if (c.minOnS > 24 * 3600UL || c.minOffS > 24 * 3600UL) return TXT("rele: tiempos minimos de 24 h como maximo");
  if (const char* e = validateAction(c.defaultAction)) return e;
  for (uint8_t r = 0; r < c.nRules; r++) {
    const Rule& rule = c.rules[r];
    if (rule.nCond == 0 || rule.nCond > MAX_CONDITIONS) return TXT("regla: entre 1 y 3 condiciones");
    for (uint8_t i = 0; i < rule.nCond; i++)
      if (const char* e = validateCondition(rule.cond[i])) return e;
    if (const char* e = validateAction(rule.action)) return e;
  }
  return nullptr;
}

const char* validate(const SafetyConfig& c) {
  if (!finiteNum(c.criticalSocPct) || c.criticalSocPct < 0 || c.criticalSocPct > 90) return TXT("seguridad: SOC critico entre 0 y 90 %");
  if (!finiteNum(c.criticalHystPct) || c.criticalHystPct < 0 || c.criticalHystPct > 30) return TXT("seguridad: histeresis entre 0 y 30 %");
  if (c.staggerS > 600) return TXT("seguridad: escalonado de 10 min como maximo");
  if (!finiteNum(c.maxTotalW) || c.maxTotalW <= 0) return TXT("seguridad: limite de potencia no valido");
  return nullptr;
}

const char* validate(const RelayConfig* cfgs, uint8_t n, int& badIndex) {
  badIndex = -1;
  if (n > MAX_RELAYS) return TXT("demasiados reles");
  for (uint8_t i = 0; i < n; i++)
    if (const char* e = validate(cfgs[i])) {
      badIndex = i;
      return e;
    }
  return nullptr;
}
