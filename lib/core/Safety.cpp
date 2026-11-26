#include "Safety.h"

const char* toString(Reason r) {
  switch (r) {
    case Reason::Rule: return "regla";
    case Reason::Default: return "por defecto";
    case Reason::BatteryProtection: return "proteccion de bateria";
    case Reason::MinOnTime: return "tiempo minimo encendido";
    case Reason::MinOffTime: return "tiempo minimo apagado";
    case Reason::Stagger: return "arranque escalonado";
    case Reason::PowerLimit: return "limite de potencia";
    case Reason::Forced: return "forzado por el usuario";
  }
  return "?";
}

void Safety::apply(const RelayConfig* cfgs, uint8_t n, const Decision* in, const SystemState& s, uint32_t nowMs,
                   Command* out) {
  if (n > MAX_RELAYS) n = MAX_RELAYS;
  // SOC desconocido no dispara la protección (no hay base para apagar); la histéresis evita rebotes.
  if (!isnan(s.socPct))
    critical_ = critical_ ? s.socPct < cfg_.criticalSocPct + cfg_.criticalHystPct : s.socPct < cfg_.criticalSocPct;

  for (uint8_t i = 0; i < n; i++) {
    const RelayConfig& c = cfgs[i];
    Command cmd{in[i].action, in[i].rule, in[i].rule >= 0 ? Reason::Rule : Reason::Default};

    // Aunque la regla ya pida apagar: así el tiempo mínimo encendido no puede retenerlo con batería crítica.
    if (critical_ && !c.essential) {
      cmd.action = Action::off();
      cmd.reason = Reason::BatteryProtection;
    }

    bool wasOn = known_[i] && energized(approved_[i]);
    bool wantsOn = energized(cmd.action);
    uint32_t sinceS = (nowMs - changedMs_[i]) / 1000;

    if (known_[i] && wasOn && !wantsOn && cmd.reason != Reason::BatteryProtection && sinceS < c.minOnS) {
      cmd.action = approved_[i];
      cmd.reason = Reason::MinOnTime;
    } else if (!wasOn && wantsOn) {  // arranque (también el primero tras encender el maestro)
      float othersW = 0;
      for (uint8_t j = 0; j < n; j++)
        if (j != i && known_[j] && energized(approved_[j])) othersW += cfgs[j].nominalW;
      if (known_[i] && sinceS < c.minOffS) {
        cmd = {Action::off(), cmd.rule, Reason::MinOffTime};
      } else if (othersW + c.nominalW > cfg_.maxTotalW) {
        cmd = {Action::off(), cmd.rule, Reason::PowerLimit};
      } else if (anyStart_ && nowMs - lastStartMs_ < cfg_.staggerS * 1000UL) {
        cmd = {Action::off(), cmd.rule, Reason::Stagger};
      } else {
        anyStart_ = true;
        lastStartMs_ = nowMs;
      }
    }

    // Solo cuenta como cambio el paso entre encendido y apagado (los tiempos mínimos van sobre eso).
    if (!known_[i] || energized(cmd.action) != energized(approved_[i])) changedMs_[i] = nowMs;
    approved_[i] = cmd.action;
    known_[i] = true;
    out[i] = cmd;
  }
}
