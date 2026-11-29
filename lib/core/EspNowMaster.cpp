#include "EspNowMaster.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {
const uint8_t BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
bool due(uint32_t now, uint32_t at) { return int32_t(now - at) >= 0; }

// "smartrele-abc123.local" == "SmartRele-ABC123": sin ".local" y sin distinguir mayúsculas.
bool sameHost(const char* cfg, const char* host) {
  if (!cfg || !host || !*cfg || !*host) return false;
  size_t a = strlen(cfg);
  if (a > 6 && !strcmp(cfg + a - 6, ".local")) a -= 6;
  if (strlen(host) != a) return false;
  for (size_t i = 0; i < a; i++)
    if (tolower((unsigned char)cfg[i]) != tolower((unsigned char)host[i])) return false;
  return true;
}

bool sameName(const char* a, const char* b) {
  if (!a || !b || !*a || !*b) return false;
  for (; *a && *b; a++, b++)
    if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
  return !*a && !*b;
}

// "192.168.1.40" -> como lo guarda el ESP8266 (primer número en el byte bajo). 0 si no es una IP.
uint32_t parseIp(const char* s) {
  if (!s) return 0;
  uint32_t ip = 0;
  for (int k = 0; k < 4; k++) {
    char* end;
    long v = strtol(s, &end, 10);
    if (end == s || v < 0 || v > 255) return 0;
    ip |= uint32_t(v) << (8 * k);
    s = end;
    if (k < 3) {
      if (*s != '.') return 0;
      s++;
    }
  }
  return *s ? 0 : ip;
}

Action toAction(const rp::Status& s) {
  switch (s.mode) {
    case rp::Mode::On: return Action::on();
    case rp::Mode::Cycle: return Action::cycle(s.onS, s.offS);
    case rp::Mode::OnFor: return Action::onFor(s.leftS);
    default: return Action::off();
  }
}
}  // namespace

void EspNowMaster::begin(const char* pass, const char* const* hosts, const char* const* names, uint8_t n) {
  rp::deriveKey(pass, key_);
  hosts_ = hosts;
  names_ = names;
  n_ = n > MAX_RELAYS ? MAX_RELAYS : n;
  for (Peer& p : peers_) p = Peer();
  nextDiscoverMs_ = r_.nowMs();
  started_ = true;
}

bool EspNowMaster::known(uint8_t i) const {
  return i < n_ && peers_[i].known && r_.nowMs() - peers_[i].lastHeardMs < STALE_MS;
}

int8_t EspNowMaster::indexOf(const uint8_t mac[6]) const {
  for (uint8_t i = 0; i < n_; i++)
    if (peers_[i].known && !memcmp(peers_[i].mac, mac, 6)) return int8_t(i);
  return -1;
}

void EspNowMaster::onHello(const uint8_t mac[6], const rp::Hello& h) {
  int8_t idx = indexOf(mac);
  if (idx < 0) {
    uint32_t ip;
    for (uint8_t i = 0; i < n_ && idx < 0; i++) {
      if (peers_[i].known && peers_[i].chipId != h.chipId) continue;  // ya es otro relé
      const char* host = hosts_ ? hosts_[i] : nullptr;
      if (sameHost(host, h.host) || ((ip = parseIp(host)) && ip == h.ip) || sameName(names_ ? names_[i] : nullptr, h.name))
        idx = int8_t(i);
    }
  }
  if (idx < 0) return;  // no es de esta instalación: no se le contesta y sigue buscando
  Peer& p = peers_[idx];
  if (!p.known || memcmp(p.mac, mac, 6)) {
    memcpy(p.mac, mac, 6);
    r_.addPeer(mac);
  }
  if (p.known && p.bootId && p.bootId != h.bootId) p.rebootPending = true;
  p.known = true;
  p.chipId = h.chipId;
  p.bootId = h.bootId;
  p.ip = h.ip;
  p.lastHeardMs = r_.nowMs();
  p.rnonceValid = false;  // tras un Hello (posible reinicio) se pide un rnonce nuevo antes de ordenar
  memcpy(p.fw, h.fw, sizeof p.fw);
  rp::HelloAck a;
  a.nonce = h.nonce;
  a.chipId = h.chipId;
  a.channel = r_.channel();
  uint8_t buf[rp::MAX_PACKET];
  size_t n = rp::encode(key_, a, buf);
  if (n) r_.send(mac, buf, n);
}

void EspNowMaster::onStatus(uint8_t i, const rp::Status& s) {
  Peer& p = peers_[i];
  if (p.bootId && p.bootId != s.bootId) p.rebootPending = true;
  p.bootId = s.bootId;
  p.uptimeS = s.uptimeS;
  p.rnonce = s.rnonce;
  p.rnonceValid = true;
  p.ota = s.ota != 0;
  p.lastHeardMs = r_.nowMs();
  memcpy(p.fw, s.fw, sizeof p.fw);
}

void EspNowMaster::receive(const uint8_t mac[6], const uint8_t* d, size_t n) {
  rp::Type t;
  if (n > MAX_RX || !rp::verify(key_, d, n, t)) {
    if (rp::looksOurs(d, n)) {  // de nuestro protocolo pero mal firmado: un relé con otra contraseña
      invalid_++;
      lastInvalidMs_ = r_.nowMs() | 1;
    }
    return;  // tráfico ESP-NOW ajeno (otros aparatos cerca): se ignora sin más
  }
  if (t == rp::Type::Hello) {
    rp::Hello h;
    if (rp::decode(d, n, h)) onHello(mac, h);
    return;
  }
  int8_t i = indexOf(mac);
  if (i < 0) return;
  uint32_t token = 0;
  if (t == rp::Type::Status) {
    rp::Status s;
    if (!rp::decode(d, n, s)) return;
    onStatus(uint8_t(i), s);
    token = s.mnonce;
  } else if (t == rp::Type::OtaAck) {
    rp::OtaAck a;
    if (!rp::decode(d, n, a)) return;
    peers_[i].lastHeardMs = r_.nowMs();
    token = a.session;
  } else {
    return;
  }
  if (waiting_ && !got_ && t == wantType_ && token == wantToken_ && !memcmp(mac, wantMac_, 6)) {
    memcpy(reply_, d, n);
    replyLen_ = n;
    got_ = true;
  }
}

template <typename M>
bool EspNowMaster::exchange(uint8_t i, const M& m, rp::Type want, uint32_t token, uint32_t waitMs) {
  uint8_t buf[rp::MAX_PACKET];
  size_t n = rp::encode(key_, m, buf);
  if (!n) return false;
  memcpy(wantMac_, peers_[i].mac, 6);
  wantType_ = want;
  wantToken_ = token;
  for (uint8_t t = 0; t < TRIES; t++) {
    got_ = false;
    waiting_ = true;
    r_.send(peers_[i].mac, buf, n);
    uint32_t start = r_.nowMs();
    while (!got_ && r_.nowMs() - start < waitMs) r_.pump(waitMs - (r_.nowMs() - start));
    waiting_ = false;
    if (got_) return true;
  }
  return false;
}

bool EspNowMaster::refresh(uint8_t i) {
  rp::StatusReq q;
  q.mnonce = r_.random32() | 1;
  return exchange(i, q, rp::Type::Status, q.mnonce, REPLY_MS);
}

bool EspNowMaster::status(uint8_t i, RelayStatus& out) {
  if (i >= n_ || !peers_[i].known) return false;
  if (!refresh(i)) return false;
  rp::Status s;
  if (!rp::decode(reply_, replyLen_, s)) return false;
  out = RelayStatus();
  out.running = toAction(s);
  out.on = s.on != 0;
  out.leftS = s.leftS;
  out.rebooted = peers_[i].rebootPending;
  peers_[i].rebootPending = false;
  return true;
}

bool EspNowMaster::apply(uint8_t i, const Action& a) {
  if (i >= n_ || !peers_[i].known) return false;
  rp::Command c;
  c.mnonce = r_.random32() | 1;  // el mismo en los reintentos: el relé no ejecuta dos veces la misma orden
  c.mode = rp::Mode(uint8_t(a.type));
  c.onS = a.onS;
  c.offS = a.offS;
  for (int attempt = 0; attempt < 2; attempt++) {
    if (!peers_[i].rnonceValid && !refresh(i)) return false;
    c.rnonce = peers_[i].rnonce;
    if (!exchange(i, c, rp::Type::Status, c.mnonce, REPLY_MS)) return false;
    rp::Status s;
    if (!rp::decode(reply_, replyLen_, s)) return false;
    if (s.result == rp::Result::Ok) return true;
    if (s.result != rp::Result::BadNonce) return false;  // valores rechazados
    // rnonce caducado (otra orden, reinicio): la respuesta trae el nuevo, se reintenta una vez
  }
  return false;
}

bool EspNowMaster::otaStart(uint8_t i, uint32_t size, const uint8_t sha[32], Reader rd, void* ctx) {
  if (ota_.state == Ota::Running || ota_.state == Ota::Rebooting || i >= n_ || !peers_[i].known || !size || !rd)
    return false;
  ota_ = OtaJob();
  ota_.state = Ota::Running;
  ota_.relay = i;
  ota_.size = size;
  memcpy(ota_.sha, sha, sizeof ota_.sha);
  ota_.read = rd;
  ota_.ctx = ctx;
  memcpy(ota_.oldFw, peers_[i].fw, sizeof ota_.oldFw);
  return true;
}

void EspNowMaster::otaClear() {
  if (ota_.state == Ota::Done || ota_.state == Ota::Failed) ota_.state = Ota::Idle;
}

void EspNowMaster::otaFail(const char* why) {
  ota_.state = Ota::Failed;
  ota_.error = why;
}

void EspNowMaster::otaStep() {
  uint8_t i = ota_.relay;
  if (ota_.state == Ota::Rebooting) {
    if (peers_[i].bootId != ota_.oldBoot) {
      ota_.state = Ota::Done;
      return;
    }
    if (due(r_.nowMs(), ota_.untilMs)) otaFail("el relé no volvió a anunciarse tras instalar");
    return;
  }
  if (ota_.state != Ota::Running) return;
  rp::OtaAck ack;
  auto lost = [&]() {
    if (++ota_.fails >= 10) otaFail("el relé dejó de responder durante la actualización");
  };
  if (ota_.phase == 0) {  // abrir la sesión
    if (!peers_[i].rnonceValid && !refresh(i)) return lost();
    rp::OtaBegin b;
    b.rnonce = peers_[i].rnonce;
    b.mnonce = ota_.mnonce ? ota_.mnonce : (ota_.mnonce = r_.random32() | 1);
    b.session = ota_.session ? ota_.session : (ota_.session = r_.random32() | 1);
    b.size = ota_.size;
    memcpy(b.sha, ota_.sha, sizeof b.sha);
    if (!exchange(i, b, rp::Type::OtaAck, b.session, OTA_REPLY_MS) || !rp::decode(reply_, replyLen_, ack)) return lost();
    peers_[i].rnonceValid = false;  // el relé lo cambió al aceptar (o era viejo)
    if (ack.result == rp::Result::BadNonce) {
      ota_.mnonce = 0;  // orden nueva con el rnonce nuevo
      return lost();
    }
    if (ack.result != rp::Result::Ok) return otaFail("el relé no pudo preparar la actualización");
    ota_.phase = 1;
    ota_.offset = 0;
    ota_.fails = 0;
    return;
  }
  if (ota_.phase == 1) {  // un trozo por llamada
    rp::OtaData d;
    d.session = ota_.session;
    d.offset = ota_.offset;
    uint32_t left = ota_.size - ota_.offset;
    d.len = uint8_t(left < rp::OTA_CHUNK ? left : rp::OTA_CHUNK);
    if (!ota_.read(d.offset, d.data, d.len, ota_.ctx)) return otaFail("no se pudo leer la imagen guardada");
    if (!exchange(i, d, rp::Type::OtaAck, d.session, OTA_REPLY_MS) || !rp::decode(reply_, replyLen_, ack)) return lost();
    if (ack.result == rp::Result::BadImage) return otaFail("el relé rechazó la imagen (no es para su placa)");
    if (ack.result != rp::Result::Ok) return otaFail("el relé interrumpió la actualización");
    if (ack.next > ota_.size) return otaFail("respuesta incoherente del relé");
    ota_.offset = ack.next;  // el relé dice dónde va (así se recupera de un trozo perdido)
    ota_.fails = 0;
    if (ota_.offset == ota_.size) ota_.phase = 2;
    return;
  }
  rp::OtaEnd e;  // phase 2: verificar e instalar
  e.session = ota_.session;
  if (!exchange(i, e, rp::Type::OtaAck, e.session, OTA_REPLY_MS) || !rp::decode(reply_, replyLen_, ack)) return lost();
  if (ack.result == rp::Result::BadImage) return otaFail("el relé rechazó la imagen: SHA-256 o marca SMARTRELE-FW no válidos");
  if (ack.result != rp::Result::Ok) return otaFail("el relé no pudo instalar la imagen");
  ota_.oldBoot = peers_[i].bootId;
  ota_.untilMs = r_.nowMs() + REBOOT_WAIT_MS;
  ota_.state = Ota::Rebooting;
}

void EspNowMaster::loop() {
  if (!started_) return;
  uint32_t now = r_.nowMs();
  bool missing = false;
  for (uint8_t i = 0; i < n_; i++) missing |= !known(i);
  if (missing && due(now, nextDiscoverMs_)) {
    nextDiscoverMs_ = now + DISCOVER_MS;
    rp::Discover q;
    q.nonce = r_.random32();
    uint8_t buf[rp::MAX_PACKET];
    size_t n = rp::encode(key_, q, buf);
    if (n) r_.send(BROADCAST, buf, n);
  }
  // Varios trozos por vuelta mientras quepan en OTA_BUDGET_MS: la OTA avanza sin frenar el resto del bucle.
  uint32_t t0 = r_.nowMs();
  do otaStep();
  while (ota_.state == Ota::Running && ota_.phase == 1 && r_.nowMs() - t0 < OTA_BUDGET_MS);
}
