// Elige el transporte de cada relé (ADR 0019): ESP-NOW si el relé se ha anunciado por ESP-NOW (firmware de SmartRele
// con ESP-NOW, oído en los últimos 10 min); si no, HTTP por la Wi-Fi, como hasta ahora. Así se puede actualizar los
// relés de uno en uno, y un relé con firmware antiguo sigue funcionando. Un relé que ya habla ESP-NOW no cae a HTTP
// por un fallo suelto: cada intento HTTP puede bloquear segundos, y el reconciliador ya reintenta. C++ puro.
#pragma once
#include "EspNowMaster.h"
#include "RelayLink.h"

class RelayRouter : public RelayLink {
 public:
  enum class Link : uint8_t { None, EspNow, Http };
  RelayRouter(EspNowMaster* espnow, RelayLink* http) : en_(espnow), http_(http) {}

  bool apply(uint8_t i, const Action& a) override { return run(i, [&](RelayLink& l) { return l.apply(i, a); }); }
  bool status(uint8_t i, RelayStatus& out) override { return run(i, [&](RelayLink& l) { return l.status(i, out); }); }
  // Por dónde habló la última vez que respondió (para la web y Telegram).
  Link link(uint8_t i) const { return i < MAX_RELAYS ? last_[i] : Link::None; }
  static const char* toString(Link l) { return l == Link::EspNow ? "ESP-NOW" : l == Link::Http ? "Wi-Fi" : "-"; }

 private:
  template <typename F>
  bool run(uint8_t i, F f) {
    bool espnow = en_ && en_->known(i);
    RelayLink* l = espnow ? static_cast<RelayLink*>(en_) : http_;
    if (!l || !f(*l)) return false;
    if (i < MAX_RELAYS) last_[i] = espnow ? Link::EspNow : Link::Http;
    return true;
  }
  EspNowMaster* en_;
  RelayLink* http_;
  Link last_[MAX_RELAYS] = {};
};
