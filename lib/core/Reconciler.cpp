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

void Reconciler::tick(RelayLink& link, uint8_t n, const Action* desired, uint32_t nowMs) {
  if (n > MAX_RELAYS) n = MAX_RELAYS;
  for (uint8_t i = 0; i < n; i++) {
    State& s = st_[i];

    if (s.manual && due(nowMs, s.manualUntilMs)) {
      s.manual = false;
      s.sentValid = false;  // fuerza a reenviar la intención actual
    }

    if (due(nowMs, s.nextPollMs)) {
      s.nextPollMs = nowMs + cfg_.pollS * 1000UL;
      RelayStatus rs;
      s.reachable = link.status(i, rs);
      if (s.reachable) {
        s.seen = rs.running;
        s.seenValid = true;
        if (s.sentValid && !s.manual && !matches(rs.running, s.sent)) {
          s.manual = true;
          s.manualUntilMs = nowMs + cfg_.overrideS * 1000UL;
        }
      }
    }

    if (s.manual || (s.sentValid && s.sent == desired[i]) || !due(nowMs, s.nextTryMs)) continue;
    if (link.apply(i, desired[i])) {
      s.sent = desired[i];
      s.sentValid = true;
      s.reachable = true;
      s.backoffS = 0;
    } else {
      s.reachable = false;
      s.backoffS = s.backoffS ? s.backoffS * 2 : cfg_.retryMinS;
      if (s.backoffS > cfg_.retryMaxS) s.backoffS = cfg_.retryMaxS;
      s.nextTryMs = nowMs + s.backoffS * 1000UL;
    }
  }
}
