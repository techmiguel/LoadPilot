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
}  // namespace detail

// Nevera: con red encendida; sin red rutina normal; sin red y SOC bajo, rutina más austera.
// offFirst: al irse la red empieza APAGADO durante la fase de apagado de la rutina y después arranca la rutina
// (SmartRele siempre empieza sus rutinas por la fase encendida). Ej.: 3 h apagado, 1 h encendido, 3 h apagado…
inline RelayConfig essentialRationing(const char* name, Action normal, Action austere, float socLowPct,
                                      float hystPct = 5, bool offFirst = false) {
  using namespace detail;
  RelayConfig c;
  detail::name(c, name);
  c.essential = true;
  add(c, Action::on(), grid(true));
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
