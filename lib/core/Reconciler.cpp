#include "Reconciler.h"

namespace {
// Lo que ejecuta el relé coincide con lo enviado. Para "encender durante T" el relé informa del tiempo
// restante (no del original), y si ya caducó está apagado: ninguna de las dos cosas es anulación manual.
bool matches(const Action& running, const Action& sent) {
  if (sent.type == ActionType::OnFor) return running.type == ActionType::OnFor || running.type == ActionType::Off;
  return running == sent;
}
bool due(uint32_t nowMs, uint32_t atMs) { return int32_t(nowMs - atMs) >= 0; }  // seguro ante la vuelta de millis()
}  // namespace

bool Reconciler::isEnergized(uint8_t i) const {
  const State& s = st_[i];
  if (s.manual && s.seenValid) return s.seen.type != ActionType::Off;
  return s.sentValid && s.sent.type != ActionType::Off;
}

bool Reconciler::phase(uint8_t i, uint32_t nowMs, bool& on, uint32_t& leftS) const {
  const State& s = st_[i];
  const Action& a = s.manual && s.seenValid ? s.seen : s.sent;
  if (!s.phaseValid || (a.type != ActionType::Cycle && a.type != ActionType::OnFor)) return false;
  on = s.phaseOn;
  leftS = s.phaseLeftS;
  uint32_t e = (nowMs - s.phaseAtMs) / 1000;
  if (a.type == ActionType::OnFor) {
    if (e >= leftS) return on = false, leftS = 0, true;
    leftS -= e;
    return true;
  }
  advancePhase(a.onS, a.offS, on, leftS, e);
  return true;
}

void Reconciler::backoff(State& s, uint32_t nowMs) {
  s.reachable = false;
  s.backoffS = s.backoffS ? s.backoffS * 2 : cfg_.retryMinS;
  if (s.backoffS > cfg_.retryMaxS) s.backoffS = cfg_.retryMaxS;
  s.nextTryMs = nowMs + s.backoffS * 1000UL;
}

void Reconciler::poll(RelayLink& link, uint8_t n, uint32_t nowMs) {
  if (n > MAX_RELAYS) n = MAX_RELAYS;
  for (uint8_t i = 0; i < n; i++) {
    State& s = st_[i];

    if (s.manual && due(nowMs, s.manualUntilMs)) {
      s.manual = false;
      s.sentValid = false;  // fuerza a reenviar la intención actual
    }

    bool blind = !s.seenValid && !s.sentValid;  // recién arrancado el maestro: aún no sabe qué ejecuta
    if (s.pollNow || due(nowMs, s.nextPollMs) || (blind && due(nowMs, s.nextTryMs))) {
      s.pollNow = false;
      s.nextPollMs = nowMs + cfg_.pollS * 1000UL;
      RelayStatus rs;
      s.reachable = link.status(i, rs);
      if (!s.reachable && blind) backoff(s, nowMs);
      if (s.reachable) {
        s.backoffS = 0;  // contesta: se le puede ordenar ya
        s.nextTryMs = nowMs;
        s.seen = rs.running;
        s.seenValid = true;
        if (rs.leftS && (rs.running.type == ActionType::Cycle || rs.running.type == ActionType::OnFor)) {
          s.phaseValid = true;  // lo que dice el relé manda sobre lo calculado
          s.phaseOn = rs.on;
          s.phaseLeftS = rs.leftS;
          s.phaseAtMs = nowMs;
        }
        if (rs.rebooted) {
          // Reinicio del relé (corte de luz, OTA): ejecuta su estado de arranque, no un cambio manual. Se le vuelve
          // a enviar la intención en este mismo paso (ADR 0019).
          s.manual = false;
          s.sentValid = false;
          s.nextTryMs = nowMs;
        } else if (s.sentValid && !s.manual && !matches(rs.running, s.sent)) {
          s.manual = true;
          s.manualUntilMs = nowMs + cfg_.overrideS * 1000UL;
        }
      }
    }
  }
}

void Reconciler::send(RelayLink& link, uint8_t n, const Action* desired, uint32_t nowMs) {
  if (n > MAX_RELAYS) n = MAX_RELAYS;
  for (uint8_t i = 0; i < n; i++) {
    State& s = st_[i];
    if (s.manual || (s.sentValid && s.sent == desired[i]) || !due(nowMs, s.nextTryMs)) continue;
    if (!s.sentValid && !s.seenValid) continue;  // primero saber qué ejecuta (poll)
    if (!s.sentValid && s.seen == desired[i]) {  // ya hace lo que toca: se adopta y su rutina sigue donde iba
      s.sent = desired[i];
      s.sentValid = true;
      continue;
    }
    if (link.apply(i, desired[i])) {
      s.sent = s.seen = desired[i];  // lo visto también: si no, una adopción posterior compararía con lo de antes
      s.sentValid = s.seenValid = true;
      // Las rutinas del SmartRele empiezan por la fase encendida; el temporizador, encendido.
      s.phaseValid = desired[i].type == ActionType::Cycle || desired[i].type == ActionType::OnFor;
      s.phaseOn = true;
      s.phaseLeftS = desired[i].onS;
      s.phaseAtMs = nowMs;
      s.reachable = true;
      s.backoffS = 0;
    } else {
      backoff(s, nowMs);
    }
  }
}
