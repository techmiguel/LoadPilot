// Plantillas de reglas (plan §4.2): el usuario elige una por relé y rellena los valores.
// Cada plantilla genera una RelayConfig normal, que el modo avanzado puede editar después.
#pragma once
#include <string.h>

#include "Rules.h"

namespace templates {

namespace detail {
inline Condition grid(bool present, uint16_t holdS = 30) { return {Var::Grid, Op::Is, present ? 1.0f : 0.0f, 0, holdS}; }
inline Condition socBelow(float pct, float hyst, uint16_t holdS = 60) { return {Var::Soc, Op::Lt, pct, hyst, holdS}; }
inline Condition socAbove(float pct, float hyst, uint16_t holdS = 60) { return {Var::Soc, Op::Gt, pct, hyst, holdS}; }
inline void name(RelayConfig& c, const char* n) {
  strncpy(c.name, n, sizeof c.name - 1);
  c.name[sizeof c.name - 1] = 0;
}
inline void add(RelayConfig& c, Action a, Condition c1) {
  Rule& r = c.rules[c.nRules++];
  r.cond[0] = c1;
  r.nCond = 1;
  r.action = a;
}
inline void add(RelayConfig& c, Action a, Condition c1, Condition c2) {
  add(c, a, c1);
  c.rules[c.nRules - 1].cond[1] = c2;
  c.rules[c.nRules - 1].nCond = 2;
}
inline void add(RelayConfig& c, Action a, Condition c1, Condition c2, Condition c3) {
  add(c, a, c1, c2);
  c.rules[c.nRules - 1].cond[2] = c3;
  c.rules[c.nRules - 1].nCond = 3;
}
}  // namespace detail

// Horario dentro del racionamiento: sin red, en la franja [startMin, endMin) se enciende (si el SOC pasa de
// socMin) o se apaga. Sin hora conocida no aplica.
enum class SchedMode : uint8_t { None, On, Off };
struct RationSchedule {
  SchedMode mode = SchedMode::None;
  uint16_t startMin = 19 * 60, endMin = 7 * 60;
  float socMin = 30;
};

// Nevera: con red encendida; sin red rutina normal; sin red y SOC bajo, rutina más austera.
// offFirst: al irse la red empieza APAGADO durante la fase de apagado de la rutina y después arranca la rutina
// (SmartRele siempre empieza sus rutinas por la fase encendida). Ej.: 3 h apagado, 1 h encendido, 3 h apagado…
// socOffPct > 0: sin red y SOC por debajo, apagado hasta que vuelva la red o el SOC suba socOff + histéresis.
// Va antes que el horario: el corte por batería manda siempre.
inline RelayConfig essentialRationing(const char* name, Action normal, Action austere, float socLowPct,
                                      float hystPct = 5, bool offFirst = false, float socOffPct = 0,
                                      RationSchedule sched = {}) {
  using namespace detail;
  RelayConfig c;
  detail::name(c, name);
  c.essential = true;
  add(c, Action::on(), grid(true));
  if (socOffPct > 0) {
    add(c, Action::off(), grid(false), socBelow(socOffPct, hystPct));
    c.rules[c.nRules - 1].step = RuleStep::BatteryCut;
  }
  if (sched.mode != SchedMode::None) {
    Condition win{Var::TimeOfDay, Op::InWindow, float(sched.startMin), float(sched.endMin), 0};
    if (sched.mode == SchedMode::On) add(c, Action::on(), grid(false), win, socAbove(sched.socMin + hystPct, hystPct));  // se apaga al bajar de socMin
    else add(c, Action::off(), grid(false), win);
    c.rules[c.nRules - 1].step = RuleStep::Schedule;
  }
  if (offFirst) {
    auto hold = [](uint32_t s) { return uint16_t(s > 65535 ? 65535 : s); };  // > 12 h lo rechaza la validación
    add(c, austere, grid(false, hold(austere.offS)), socBelow(socLowPct, hystPct));
    add(c, Action::off(), grid(false), socBelow(socLowPct, hystPct));
    add(c, normal, grid(false, hold(normal.offS)));
    add(c, Action::off(), grid(false));
    c.defaultAction = Action::off();
  } else {
    add(c, austere, grid(false), socBelow(socLowPct, hystPct));
    add(c, normal, grid(false));
    c.defaultAction = normal;  // sin datos de red: mejor racionar que agotar la batería
  }
  c.minOffS = 180;  // compresor
  return c;
}

// Bomba o calentador: solo con excedente solar y batería por encima de un mínimo.
inline RelayConfig solarSurplus(const char* name, float nominalW, float surplusW, float socMinPct,
                                uint32_t minOnS = 1200) {
  using namespace detail;
  RelayConfig c;
  detail::name(c, name);
  c.nominalW = nominalW;
  add(c, Action::on(), Condition{Var::PvSurplusW, Op::Gt, surplusW, 200, 120}, socAbove(socMinPct, 5));
  c.defaultAction = Action::off();
  c.minOnS = minOnS;
  return c;
}

// Horno, lavadora: solo cuando hay red.
inline RelayConfig gridOnly(const char* name) {
  using namespace detail;
  RelayConfig c;
  detail::name(c, name);
  add(c, Action::on(), grid(true));
  c.defaultAction = Action::off();
  return c;
}

// Luz de emergencia, bomba de respaldo: encendida cuando se va la red (confirmado 30 s) y apagada offAfterS después
// de que vuelva. Si la red vuelve y se va antes, sigue encendida. Al arrancar con red: apagada.
// Con franja (startMin < 0 = sin ella): solo dentro de ese horario (p. ej. luces de 19:00 a 7:00); sin hora, no.
inline RelayConfig onOutage(const char* name, uint32_t offAfterS, int16_t startMin = -1, int16_t endMin = -1) {
  using namespace detail;
  RelayConfig c;
  detail::name(c, name);
  Condition cut{Var::Grid, Op::Is, 0, float(offAfterS), 30};  // la protección de batería sí lo apaga
  if (startMin < 0)
    add(c, Action::on(), cut);
  else
    add(c, Action::on(), cut, Condition{Var::TimeOfDay, Op::InWindow, float(startMin), float(endMin), 0});
  c.defaultAction = Action::off();
  return c;
}

// Luces: encendidas en una franja horaria si el SOC lo permite. Minutos del día (19:00 = 1140).
inline RelayConfig scheduleIf(const char* name, uint16_t startMin, uint16_t endMin, float socMinPct) {
  using namespace detail;
  RelayConfig c;
  detail::name(c, name);
  add(c, Action::on(), Condition{Var::TimeOfDay, Op::InWindow, float(startMin), float(endMin), 0},
      socAbove(socMinPct, 5));
  c.defaultAction = Action::off();
  return c;
}

}  // namespace templates
