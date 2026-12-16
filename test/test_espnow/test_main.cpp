// Protocolo ESP-NOW de punta a punta en PC (ADR 0019/0020): EspNowMaster (maestro) contra RelayEndpoint (lado relé,
// el mismo código que usa SmartRele) sobre una radio simulada con canales, pérdidas y reinicios.
#include <unity.h>

#include <cstring>
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "EspNowMaster.h"
#include "FwInfo.h"
#include "RelayEndpoint.h"
#include "RelayRouter.h"
#include "SimRelay.h"

void setUp() {}
void tearDown() {}

namespace {

std::string hex(const uint8_t* d, size_t n) {
  static const char* x = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; i++) s += x[d[i] >> 4], s += x[d[i] & 15];
  return s;
}

// ---------------------------------------------------------------- mundo simulado

struct World;

struct Pkt {
  uint8_t from[6], to[6];
  uint8_t ch;
  std::vector<uint8_t> d;
};

struct World {
  uint32_t now = 1000;
  std::deque<Pkt> air;
  uint32_t rng = 12345;
  int dropEvery = 0;  // pierde 1 de cada N paquetes (0 = ninguno)
  int dropAt = 0;     // pierde solo el paquete número N desde que se pone counter = 0
  int counter = 0;
  std::vector<std::function<void(const Pkt&)>> nodes;  // entrega a cada nodo (filtra por canal y dirección)
  uint32_t rand32() {
    rng = rng * 1103515245u + 12345u;
    return (rng >> 1) ^ (rng << 13);
  }
  void send(const uint8_t from[6], const uint8_t to[6], uint8_t ch, const uint8_t* d, size_t n) {
    ++counter;
    if (dropEvery && counter % dropEvery == 0) return;
    if (dropAt && counter == dropAt) return;
    Pkt p;
    memcpy(p.from, from, 6);
    memcpy(p.to, to, 6);
    p.ch = ch;
    p.d.assign(d, d + n);
    air.push_back(p);
  }
  void deliver() {  // hasta vaciar el aire (las respuestas se encolan detrás)
    for (int guard = 0; !air.empty() && guard < 1000; guard++) {
      Pkt p = air.front();
      air.pop_front();
      for (auto& n : nodes) n(p);
    }
  }
};

const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
bool isFor(const Pkt& p, const uint8_t mac[6]) { return !memcmp(p.to, BCAST, 6) || !memcmp(p.to, mac, 6); }

struct MasterNode : EspNowMaster::Radio {
  World& w;
  uint8_t mac[6] = {0x02, 0, 0, 0, 0, 0x01};
  uint8_t ch = 6;
  EspNowMaster m{*this};
  explicit MasterNode(World& world) : w(world) {
    w.nodes.push_back([this](const Pkt& p) {
      if (p.ch == ch && isFor(p, mac) && memcmp(p.from, mac, 6)) m.receive(p.from, p.d.data(), p.d.size());
    });
  }
  bool send(const uint8_t to[6], const uint8_t* d, size_t n) override {
    w.send(mac, to, ch, d, n);
    return true;
  }
  void addPeer(const uint8_t*) override {}
  uint32_t random32() override { return w.rand32(); }
  uint32_t nowMs() override { return w.now; }
  void pump(uint32_t ms) override {
    w.deliver();
    w.now += ms < 5 ? ms : 5;
  }
  uint8_t channel() override { return ch; }
};

struct RelayNode : RelayEndpoint::Hooks {
  World& w;
  uint8_t mac[6];
  uint8_t ch = 1;
  bool fixed = false;  // atado a un router
  std::string pass, host, name, fw = "1.3.0";
  RelayEndpoint* ep = nullptr;
  // relé
  rp::Mode mode = rp::Mode::Off;
  uint32_t onS = 0, offS = 0;
  int applies = 0, restarts = 0, searches = 0;
  // flash
  std::vector<uint8_t> staging, installed;
  bool otaOpen = false, aborted = false;

  RelayNode(World& world, uint8_t id, const char* pw, const char* h, const char* nm) : w(world), pass(pw), host(h), name(nm) {
    uint8_t m[6] = {0x02, 0, 0, 0, 1, id};
    memcpy(mac, m, 6);
    w.nodes.push_back([this](const Pkt& p) {
      if (ep && p.ch == ch && isFor(p, mac) && memcmp(p.from, mac, 6)) ep->receive(p.from, p.d.data(), p.d.size());
    });
    boot();
  }
  ~RelayNode() override { delete ep; }
  void boot() {
    delete ep;
    ep = new RelayEndpoint(*this);
    ep->begin(pass.c_str(), 0xABC000u + mac[5], fw.c_str(), host.c_str(), "esp12f");
    ep->setName(name.c_str());
  }
  bool send(const uint8_t to[6], const uint8_t* d, size_t n) override {
    w.send(mac, to, ch, d, n);
    return true;
  }
  void addPeer(const uint8_t*) override {}
  uint32_t random32() override { return w.rand32(); }
  uint32_t nowMs() override { return w.now; }
  void state(rp::Status& s) override {
    s.mode = mode;
    s.on = mode != rp::Mode::Off;
    s.onS = onS;
    s.offS = offS;
    s.leftS = mode == rp::Mode::Cycle || mode == rp::Mode::OnFor ? onS : 0;
  }
  bool apply(rp::Mode m, uint32_t a, uint32_t b) override {
    if (m == rp::Mode::Cycle && (a < 5 || b < 5)) return false;
    mode = m;
    onS = a;
    offS = b;
    applies++;
    return true;
  }
  bool otaBegin(uint32_t size) override {
    staging.clear();
    staging.reserve(size);
    otaOpen = true;
    return true;
  }
  bool otaWrite(const uint8_t* d, size_t n) override {
    staging.insert(staging.end(), d, d + n);
    return true;
  }
  bool otaFinish(bool commit) override {
    otaOpen = false;
    if (!commit) {
      aborted = true;
      return true;
    }
    installed = staging;
    return true;
  }
  void restart() override {
    restarts++;
    if (!installed.empty()) {  // arranca con la versión de la imagen instalada
      FwInfo info;
      info.feed(installed.data(), installed.size());
      fw = info.version();
    }
    mode = rp::Mode::Off;  // el relé arranca apagado
    boot();
  }
  bool channelFixed() override { return fixed; }
  uint8_t channel() override { return ch; }
  void setChannel(uint8_t c) override { ch = c; }
  void searching(bool active) override { searches += active; }
};

// Avanza el tiempo en pasos de 10 ms dando vueltas a los bucles.
void run(World& w, MasterNode& m, std::vector<RelayNode*> relays, uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 10) {
    m.m.loop();
    for (RelayNode* r : relays) r->ep->loop();
    w.deliver();
    w.now += 10;
  }
}

const char* HOSTS[] = {"smartrele-aa0001.local", "192.168.1.50"};
const char* NAMES[] = {"Nevera", "Bomba"};

std::vector<uint8_t> image(const char* marker, size_t size, uint8_t head = 0xE9) {
  std::vector<uint8_t> img(size);
  uint32_t x = 7;
  for (auto& b : img) b = uint8_t((x = x * 1664525u + 1013904223u) >> 24);
  img[0] = head;
  if (marker) memcpy(img.data() + size / 2, marker, strlen(marker) + 1);
  return img;
}

bool readImg(uint32_t off, uint8_t* buf, size_t n, void* ctx) {
  auto& img = *static_cast<std::vector<uint8_t>*>(ctx);
  if (off + n > img.size()) return false;
  memcpy(buf, img.data() + off, n);
  return true;
}

void sha(const std::vector<uint8_t>& d, uint8_t out[32]) {
  Sha256 s;
  s.update(d.data(), d.size());
  s.finish(out);
}

}  // namespace

// ---------------------------------------------------------------- SHA-256 / HMAC

void test_sha256_vectors() {
  uint8_t h[32];
  Sha256 s;
  s.finish(h);
  TEST_ASSERT_EQUAL_STRING("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", hex(h, 32).c_str());
  s.reset();
  s.update("abc", 3);
  s.finish(h);
  TEST_ASSERT_EQUAL_STRING("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", hex(h, 32).c_str());
  s.reset();
  const char* m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
  for (const char* p = m; *p; p++) s.update(p, 1);  // byte a byte: prueba el búfer interno
  s.finish(h);
  TEST_ASSERT_EQUAL_STRING("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", hex(h, 32).c_str());
}

void test_hmac_rfc4231() {
  uint8_t h[32];
  const char* data = "what do ya want for nothing?";
  hmacSha256(reinterpret_cast<const uint8_t*>("Jefe"), 4, data, strlen(data), h);
  TEST_ASSERT_EQUAL_STRING("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843", hex(h, 32).c_str());
  uint8_t key[131];
  memset(key, 0xaa, sizeof key);  // clave más larga que un bloque (caso 6)
  const char* d6 = "Test Using Larger Than Block-Size Key - Hash Key First";
  hmacSha256(key, sizeof key, d6, strlen(d6), h);
  TEST_ASSERT_EQUAL_STRING("60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54", hex(h, 32).c_str());
}

// ---------------------------------------------------------------- paquetes

void test_packets_roundtrip_and_reject_tampering() {
  rp::Key k, other;
  rp::deriveKey("secreto", k);
  rp::deriveKey("otra", other);
  rp::Status s;
  s.mnonce = 0x11223344;
  s.rnonce = 0x55667788;
  s.mode = rp::Mode::Cycle;
  s.onS = 3600;
  s.offS = 10800;
  s.leftS = 99;
  strcpy(s.fw, "1.4.0");
  uint8_t buf[rp::MAX_PACKET];
  size_t n = rp::encode(k, s, buf);
  TEST_ASSERT_TRUE(n > 0 && n <= rp::MAX_PACKET);
  rp::Type t;
  TEST_ASSERT_TRUE(rp::verify(k, buf, n, t));
  TEST_ASSERT_EQUAL(int(rp::Type::Status), int(t));
  rp::Status d;
  TEST_ASSERT_TRUE(rp::decode(buf, n, d));
  TEST_ASSERT_EQUAL_HEX32(0x11223344, d.mnonce);
  TEST_ASSERT_EQUAL(int(rp::Mode::Cycle), int(d.mode));
  TEST_ASSERT_EQUAL_UINT32(10800, d.offS);
  TEST_ASSERT_EQUAL_STRING("1.4.0", d.fw);
  rp::Command c;
  TEST_ASSERT_FALSE(rp::decode(buf, n, c));  // otro tipo
  TEST_ASSERT_FALSE(rp::verify(other, buf, n, t));  // otra contraseña
  buf[10] ^= 1;
  TEST_ASSERT_FALSE(rp::verify(k, buf, n, t));  // un bit cambiado
  // El trozo de OTA más grande cabe en un paquete de ESP-NOW
  rp::OtaData od;
  od.len = rp::OTA_CHUNK;
  TEST_ASSERT_TRUE(rp::encode(k, od, buf) <= rp::MAX_PACKET);
  rp::Hello h;
  strcpy(h.host, "un-nombre-larguisimo-que-no-cabe-entero");
  n = rp::encode(k, h, buf);
  rp::Hello h2;
  TEST_ASSERT_TRUE(rp::verify(k, buf, n, t) && rp::decode(buf, n, h2));
  TEST_ASSERT_EQUAL_UINT32(23, strlen(h2.host));  // recortado, siempre terminado
}

// ---------------------------------------------------------------- marcas de firmware

void test_fwinfo_marks() {
  FwInfo f;
  static const char lp[] = "xx\0LOADPILOT-FW:\0LOADPILOT-FW:d1mini:\0..LOADPILOADPILOT-FW:d1mini:0.3.0\0zz";
  std::vector<uint8_t> v(lp, lp + sizeof lp - 1);
  for (size_t i = 0; i < v.size(); i += 3) f.feed(v.data() + i, v.size() - i < 3 ? v.size() - i : 3);  // a trozos
  TEST_ASSERT_EQUAL(int(FwKind::LoadPilot), int(f.kind()));
  TEST_ASSERT_EQUAL_STRING("d1mini", f.board());
  TEST_ASSERT_EQUAL_STRING("0.3.0", f.version());

  f.reset();
  static const char only[] = "SMARTRELE-FW:\0SMARTRELE-FW:esp12f:\0";  // prefijos sueltos: no son marca
  f.feed(reinterpret_cast<const uint8_t*>(only), sizeof only - 1);
  TEST_ASSERT_EQUAL(int(FwKind::Unknown), int(f.kind()));
  const char* sr = "SMARTRELE-FW:esp12f:1.4.0";
  f.feed(reinterpret_cast<const uint8_t*>(sr), strlen(sr) + 1);
  TEST_ASSERT_EQUAL(int(FwKind::SmartRele), int(f.kind()));
  TEST_ASSERT_EQUAL_STRING("esp12f", f.board());
  const char* both = "LOADPILOT-FW:d1mini:0.3.0";
  f.feed(reinterpret_cast<const uint8_t*>(both), strlen(both) + 1);
  TEST_ASSERT_EQUAL(int(FwKind::Ambiguous), int(f.kind()));
}

// ---------------------------------------------------------------- descubrimiento y órdenes

void test_relay_on_router_channel_is_found_by_hostname() {
  World w;
  MasterNode m(w);
  RelayNode r(w, 1, "clave", "smartrele-aa0001", "Nevera");
  r.ch = 6;
  r.fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2);
  run(w, m, {&r}, 3000);
  TEST_ASSERT_TRUE(m.m.known(0));
  TEST_ASSERT_FALSE(m.m.known(1));
  TEST_ASSERT_EQUAL_STRING("1.3.0", m.m.peer(0).fw);
}

void test_free_relay_sweeps_channels_and_matches_by_name() {
  World w;
  MasterNode m(w);
  m.ch = 11;
  RelayNode r(w, 2, "clave", "smartrele-bb0002", "bomba");  // host distinto: se empareja por el nombre
  r.ch = 1;
  m.m.begin("clave", HOSTS, NAMES, 2);
  run(w, m, {&r}, 6000);
  TEST_ASSERT_TRUE(m.m.known(1));
  TEST_ASSERT_EQUAL_UINT8(11, r.ch);  // se quedó en el canal del maestro
  TEST_ASSERT_FALSE(r.ep->sweeping());
  run(w, m, {&r}, 60000);
  TEST_ASSERT_EQUAL_UINT8(11, r.ch);  // y no vuelve a buscar mientras lo oye
}

void test_wrong_password_never_pairs() {
  World w;
  MasterNode m(w);
  RelayNode r(w, 1, "otra", "smartrele-aa0001", "Nevera");
  r.ch = 6;
  r.fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2);
  run(w, m, {&r}, 5000);
  TEST_ASSERT_FALSE(m.m.known(0));
  TEST_ASSERT_TRUE(m.m.invalid() > 0);  // el maestro puede avisar de "contraseña distinta"
}

void test_not_started_master_reports_no_wrong_password() {
  World w;
  MasterNode m(w);  // modo seguro: nunca se llama a begin()
  RelayNode r(w, 1, "clave", "smartrele-aa0001", "Nevera");
  r.ch = 6;
  r.fixed = true;
  run(w, m, {&r}, 5000);
  TEST_ASSERT_EQUAL_UINT32(0, m.m.invalid());
}

void test_foreign_espnow_traffic_is_not_a_wrong_password() {
  World w;
  MasterNode m(w);
  m.m.begin("clave", HOSTS, NAMES, 2);
  uint8_t other[40] = {0xDE, 0xAD, 0xBE, 0xEF};  // otro aparato ESP-NOW del vecino
  uint8_t mac[6] = {2, 9, 9, 9, 9, 9};
  m.m.receive(mac, other, sizeof other);
  TEST_ASSERT_EQUAL_UINT32(0, m.m.invalid());
  TEST_ASSERT_EQUAL_UINT32(0, m.m.lastInvalidMs());
}

void test_commands_status_and_lost_reply_does_not_repeat() {
  World w;
  MasterNode m(w);
  RelayNode r(w, 1, "clave", "smartrele-aa0001", "Nevera");
  r.ch = 6;
  r.fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2);
  run(w, m, {&r}, 3000);
  TEST_ASSERT_TRUE(m.m.apply(0, Action::cycle(3600, 10800)));
  TEST_ASSERT_EQUAL(int(rp::Mode::Cycle), int(r.mode));
  RelayStatus st;
  TEST_ASSERT_TRUE(m.m.status(0, st));
  TEST_ASSERT_TRUE(st.running == Action::cycle(3600, 10800));
  TEST_ASSERT_FALSE(st.rebooted);
  // Se pierde 1 de cada 2 paquetes: la orden llega, su respuesta se pierde, el reintento no la repite
  int before = r.applies;
  w.dropAt = 2;  // el 1.º es la orden; el 2.º, su respuesta
  w.counter = 0;
  bool ok = m.m.apply(0, Action::on());
  w.dropAt = 0;
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_EQUAL(before + 1, r.applies);
  TEST_ASSERT_EQUAL(int(rp::Mode::On), int(r.mode));
  // Valores rechazados por el relé
  TEST_ASSERT_FALSE(m.m.apply(0, Action::cycle(1, 1)));
}

void test_replayed_command_is_rejected() {
  World w;
  MasterNode m(w);
  RelayNode r(w, 1, "clave", "smartrele-aa0001", "Nevera");
  r.ch = 6;
  r.fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2);
  run(w, m, {&r}, 3000);
  // Graba la orden "encender" tal como viaja por el aire
  std::vector<uint8_t> captured;
  w.nodes.push_back([&](const Pkt& p) {
    if (p.d.size() > 3 && p.d[3] == uint8_t(rp::Type::Command) && captured.empty()) captured = p.d;
  });
  TEST_ASSERT_TRUE(m.m.apply(0, Action::on()));
  TEST_ASSERT_TRUE(m.m.apply(0, Action::off()));
  TEST_ASSERT_FALSE(captured.empty());
  int before = r.applies;
  r.ep->receive(m.mac, captured.data(), captured.size());  // repetición del atacante
  TEST_ASSERT_EQUAL(before, r.applies);
  TEST_ASSERT_EQUAL(int(rp::Mode::Off), int(r.mode));
}

void test_reboot_is_reported_once() {
  World w;
  MasterNode m(w);
  RelayNode r(w, 1, "clave", "smartrele-aa0001", "Nevera");
  r.ch = 6;
  r.fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2);
  run(w, m, {&r}, 3000);
  RelayStatus st;
  TEST_ASSERT_TRUE(m.m.status(0, st));
  r.restart();  // corte de luz
  run(w, m, {&r}, 3000);
  TEST_ASSERT_TRUE(m.m.status(0, st));
  TEST_ASSERT_TRUE(st.rebooted);
  TEST_ASSERT_TRUE(m.m.status(0, st));
  TEST_ASSERT_FALSE(st.rebooted);
  TEST_ASSERT_TRUE(m.m.apply(0, Action::on()));  // con el rnonce nuevo
}

void test_master_restart_rediscovers_without_waiting() {
  World w;
  MasterNode m(w);
  RelayNode r(w, 1, "clave", "smartrele-aa0001", "Nevera");
  r.ch = 6;
  r.fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2);
  run(w, m, {&r}, 3000);
  RelayStatus st;
  TEST_ASSERT_TRUE(m.m.status(0, st));
  m.m.begin("clave", HOSTS, NAMES, 2);  // el maestro se reinicia: ha olvidado las direcciones
  TEST_ASSERT_FALSE(m.m.known(0));
  run(w, m, {&r}, 500);  // su Discover hace que el relé se anuncie ya, sin esperar los 75 s
  TEST_ASSERT_TRUE(m.m.known(0));
}

void test_relay_searches_again_when_master_goes_silent() {
  World w;
  MasterNode m(w);
  RelayNode r(w, 1, "clave", "smartrele-aa0001", "Nevera");
  r.ch = 3;
  m.m.begin("clave", HOSTS, NAMES, 2);
  run(w, m, {&r}, 6000);
  TEST_ASSERT_TRUE(m.m.known(0));
  int s0 = r.searches;
  m.ch = 9;  // el router cambió de canal y el maestro con él
  run(w, m, {&r}, RelayEndpoint::SILENCE_MS + 30000);
  TEST_ASSERT_TRUE(r.searches > s0);
  TEST_ASSERT_EQUAL_UINT8(9, r.ch);
  RelayStatus st;
  TEST_ASSERT_TRUE(m.m.status(0, st));
}

// ---------------------------------------------------------------- OTA

void test_ota_with_losses_installs_and_reports_new_version() {
  World w;
  MasterNode m(w);
  RelayNode r(w, 1, "clave", "smartrele-aa0001", "Nevera");
  r.ch = 6;
  r.fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2);
  run(w, m, {&r}, 3000);
  auto img = image("SMARTRELE-FW:esp12f:1.4.0", 6001);
  uint8_t h[32];
  sha(img, h);
  w.dropEvery = 7;
  TEST_ASSERT_TRUE(m.m.otaStart(0, img.size(), h, readImg, &img));
  TEST_ASSERT_FALSE(m.m.otaStart(0, img.size(), h, readImg, &img));  // de una en una
  for (int k = 0; k < 20000 && m.m.otaState() == EspNowMaster::Ota::Running; k++) run(w, m, {&r}, 10);
  w.dropEvery = 0;
  run(w, m, {&r}, 5000);
  TEST_ASSERT_EQUAL(int(EspNowMaster::OtaError::None), int(m.m.otaError()));
  TEST_ASSERT_EQUAL(int(EspNowMaster::Ota::Done), int(m.m.otaState()));
  TEST_ASSERT_TRUE(r.installed == img);
  TEST_ASSERT_EQUAL(1, r.restarts);
  TEST_ASSERT_EQUAL_STRING("1.4.0", m.m.peer(0).fw);
  TEST_ASSERT_EQUAL_STRING("1.3.0", m.m.otaOldFw());
  RelayStatus st;
  TEST_ASSERT_TRUE(m.m.status(0, st));
  TEST_ASSERT_TRUE(st.rebooted);  // el reconciliador reenviará la intención
  m.m.otaClear();
  TEST_ASSERT_EQUAL(int(EspNowMaster::Ota::Idle), int(m.m.otaState()));
}

void ota_rejected(const char* marker, uint8_t head, bool corruptSha) {
  World w;
  MasterNode m(w);
  RelayNode r(w, 1, "clave", "smartrele-aa0001", "Nevera");
  r.ch = 6;
  r.fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2);
  run(w, m, {&r}, 3000);
  auto img = image(marker, 3000, head);
  uint8_t h[32];
  sha(img, h);
  if (corruptSha) h[0] ^= 1;
  TEST_ASSERT_TRUE(m.m.otaStart(0, img.size(), h, readImg, &img));
  for (int k = 0; k < 5000 && m.m.otaState() == EspNowMaster::Ota::Running; k++) run(w, m, {&r}, 10);
  TEST_ASSERT_EQUAL(int(EspNowMaster::Ota::Failed), int(m.m.otaState()));
  TEST_ASSERT_TRUE(r.installed.empty());
  TEST_ASSERT_TRUE(r.aborted);
  TEST_ASSERT_EQUAL(0, r.restarts);
}

void test_ota_rejects_other_board() { ota_rejected("SMARTRELE-FW:esp32c3:1.4.0", 0xE9, false); }
void test_ota_rejects_master_firmware() { ota_rejected("LOADPILOT-FW:d1mini:0.3.0", 0xE9, false); }
void test_ota_rejects_bad_hash() { ota_rejected("SMARTRELE-FW:esp12f:1.4.0", 0xE9, true); }
void test_ota_rejects_non_esp_image() { ota_rejected("SMARTRELE-FW:esp12f:1.4.0", 0x00, false); }

void test_ota_relay_powered_off_fails_cleanly() {
  World w;
  MasterNode m(w);
  RelayNode r(w, 1, "clave", "smartrele-aa0001", "Nevera");
  r.ch = 6;
  r.fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2);
  run(w, m, {&r}, 3000);
  auto img = image("SMARTRELE-FW:esp12f:1.4.0", 200000);
  uint8_t h[32];
  sha(img, h);
  TEST_ASSERT_TRUE(m.m.otaStart(0, img.size(), h, readImg, &img));
  run(w, m, {&r}, 100);
  TEST_ASSERT_TRUE(m.m.otaOffset() > 0 && m.m.otaOffset() < img.size());  // a medias
  r.ch = 1;  // desaparece
  for (int k = 0; k < 2000 && m.m.otaState() == EspNowMaster::Ota::Running; k++) run(w, m, {&r}, 10);
  TEST_ASSERT_EQUAL(int(EspNowMaster::Ota::Failed), int(m.m.otaState()));
  r.ch = 6;
  run(w, m, {&r}, RelayEndpoint::OTA_IDLE_MS + 1000);
  TEST_ASSERT_TRUE(r.aborted);  // el relé descartó la imagen a medias por su cuenta
  TEST_ASSERT_FALSE(r.ep->otaActive());
}

// ---------------------------------------------------------------- enrutador

// ---------------------------------------------------------------- emparejar desde la web

void test_new_relays_are_listed_with_their_password_state() {
  World w;
  MasterNode m(w);
  RelayNode fresh(w, 5, "", "smartrele-cc0005", "smartrele-cc0005");  // de fábrica: sin contraseña
  RelayNode locked(w, 6, "otra", "smartrele-dd0006", "Patio");
  RelayNode ours(w, 7, "clave", "smartrele-ee0007", "Sala");
  for (RelayNode* r : {&fresh, &locked, &ours}) r->ch = 6, r->fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2);
  run(w, m, {&fresh, &locked, &ours}, 35000);  // un Hello cada 30 s con el canal fijo
  int seen = 0;
  for (uint8_t k = 0; const EspNowMaster::Found* f = m.m.found(k); k++, seen++) {
    std::string h = f->host;
    if (h == "smartrele-cc0005") TEST_ASSERT_EQUAL(int(EspNowMaster::Lock::Open), int(f->lock));
    else if (h == "smartrele-dd0006") TEST_ASSERT_EQUAL(int(EspNowMaster::Lock::Other), int(f->lock));
    else if (h == "smartrele-ee0007") TEST_ASSERT_EQUAL(int(EspNowMaster::Lock::Shared), int(f->lock));
    else TEST_FAIL_MESSAGE(h.c_str());
  }
  TEST_ASSERT_EQUAL(3, seen);
  TEST_ASSERT_FALSE(m.m.known(0) || m.m.known(1));  // nada se empareja solo
  w.now += EspNowMaster::FOUND_MS;  // se olvidan si dejan de oírse
  TEST_ASSERT_NULL(m.m.found(0));
}

void test_scan_finds_a_factory_relay_at_once() {
  World w;
  MasterNode m(w);
  RelayNode fresh(w, 5, "", "smartrele-cc0005", "smartrele-cc0005");
  fresh.ch = 6;
  fresh.fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2);
  run(w, m, {&fresh}, 500);  // antes de su primer Hello (a los 2 s); el Discover normal va con la otra clave
  TEST_ASSERT_NULL(m.m.found(0));
  m.m.scan();  // "Añadir relé" en la web: contesta sin esperar a su próximo Hello
  run(w, m, {&fresh}, 100);
  TEST_ASSERT_NOT_NULL(m.m.found(0));
  TEST_ASSERT_EQUAL(int(EspNowMaster::Lock::Open), int(m.m.found(0)->lock));
}

void test_factory_relay_added_as_open_is_controlled() {
  World w;
  MasterNode m(w);
  RelayNode fresh(w, 1, "", "smartrele-aa0001", "smartrele-aa0001");
  fresh.ch = 6;
  fresh.fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2, 0b01);  // relé 0 sin contraseña
  run(w, m, {&fresh}, 3000);
  TEST_ASSERT_TRUE(m.m.known(0));
  TEST_ASSERT_NULL(m.m.found(0));  // ya está en la configuración: no se lista
  TEST_ASSERT_TRUE(m.m.apply(0, Action::on()));
  TEST_ASSERT_EQUAL(int(rp::Mode::On), int(fresh.mode));
  TEST_ASSERT_EQUAL_UINT32(0, m.m.invalid());
}

void test_relay_added_open_gets_a_password_later() {
  World w;
  MasterNode m(w);
  RelayNode r(w, 1, "", "smartrele-aa0001", "Nevera");
  r.ch = 6;
  r.fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2, 0b01);
  run(w, m, {&r}, 3000);
  TEST_ASSERT_TRUE(m.m.known(0) && m.m.markedOpen(0));
  r.pass = "clave";  // se la ponen en su web y se reinicia
  r.boot();
  run(w, m, {&r}, 3000);
  TEST_ASSERT_FALSE(m.m.markedOpen(0));
  TEST_ASSERT_TRUE(m.m.apply(0, Action::on()));
  TEST_ASSERT_EQUAL(int(rp::Mode::On), int(r.mode));
  m.m.begin("clave", HOSTS, NAMES, 2, 0b01);  // el maestro se reinicia con la configuración antigua
  run(w, m, {&r}, 3000);
  TEST_ASSERT_TRUE(m.m.apply(0, Action::off()));
  TEST_ASSERT_EQUAL(int(rp::Mode::Off), int(r.mode));
  r.pass = "";  // y ya no se vuelve a la clave vacía
  r.boot();
  run(w, m, {&r}, 3000);
  TEST_ASSERT_FALSE(m.m.markedOpen(0));
  TEST_ASSERT_FALSE(m.m.apply(0, Action::on()));
}

void test_open_key_cannot_take_over_a_relay_with_password() {
  World w;
  MasterNode m(w);
  RelayNode real(w, 1, "clave", "smartrele-aa0001", "Nevera");
  RelayNode fake(w, 9, "", "smartrele-aa0001", "Nevera");  // mismo nombre, sin contraseña
  for (RelayNode* r : {&real, &fake}) r->ch = 6, r->fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2);
  run(w, m, {&fake, &real}, 3000);
  TEST_ASSERT_TRUE(m.m.known(0));
  TEST_ASSERT_EQUAL_MEMORY(real.mac, m.m.peer(0).mac, 6);
  TEST_ASSERT_TRUE(m.m.apply(0, Action::on()));
  TEST_ASSERT_EQUAL(int(rp::Mode::On), int(real.mode));
  TEST_ASSERT_EQUAL(int(rp::Mode::Off), int(fake.mode));
}

void test_router_prefers_espnow_and_falls_back_to_http() {
  World w;
  MasterNode m(w);
  RelayNode r(w, 1, "clave", "smartrele-aa0001", "Nevera");
  r.ch = 6;
  r.fixed = true;
  m.m.begin("clave", HOSTS, NAMES, 2);
  SimRelay http;
  RelayRouter router(&m.m, &http);
  TEST_ASSERT_TRUE(router.apply(0, Action::on()));  // aún no se anunció: por HTTP
  TEST_ASSERT_EQUAL_UINT32(1, http.applyCount[0]);
  TEST_ASSERT_EQUAL(int(RelayRouter::Link::Http), int(router.link(0)));
  run(w, m, {&r}, 3000);
  TEST_ASSERT_TRUE(router.apply(0, Action::off()));
  TEST_ASSERT_EQUAL_UINT32(1, http.applyCount[0]);  // ya por ESP-NOW
  TEST_ASSERT_EQUAL(int(RelayRouter::Link::EspNow), int(router.link(0)));
  TEST_ASSERT_TRUE(router.apply(1, Action::on()));  // el otro relé (firmware antiguo) sigue por HTTP
  TEST_ASSERT_EQUAL_UINT32(1, http.applyCount[1]);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_sha256_vectors);
  RUN_TEST(test_hmac_rfc4231);
  RUN_TEST(test_packets_roundtrip_and_reject_tampering);
  RUN_TEST(test_fwinfo_marks);
  RUN_TEST(test_relay_on_router_channel_is_found_by_hostname);
  RUN_TEST(test_free_relay_sweeps_channels_and_matches_by_name);
  RUN_TEST(test_wrong_password_never_pairs);
  RUN_TEST(test_foreign_espnow_traffic_is_not_a_wrong_password);
  RUN_TEST(test_not_started_master_reports_no_wrong_password);
  RUN_TEST(test_commands_status_and_lost_reply_does_not_repeat);
  RUN_TEST(test_replayed_command_is_rejected);
  RUN_TEST(test_reboot_is_reported_once);
  RUN_TEST(test_master_restart_rediscovers_without_waiting);
  RUN_TEST(test_relay_searches_again_when_master_goes_silent);
  RUN_TEST(test_ota_with_losses_installs_and_reports_new_version);
  RUN_TEST(test_ota_rejects_other_board);
  RUN_TEST(test_ota_rejects_master_firmware);
  RUN_TEST(test_ota_rejects_bad_hash);
  RUN_TEST(test_ota_rejects_non_esp_image);
  RUN_TEST(test_ota_relay_powered_off_fails_cleanly);
  RUN_TEST(test_router_prefers_espnow_and_falls_back_to_http);
  RUN_TEST(test_new_relays_are_listed_with_their_password_state);
  RUN_TEST(test_scan_finds_a_factory_relay_at_once);
  RUN_TEST(test_factory_relay_added_as_open_is_controlled);
  RUN_TEST(test_relay_added_open_gets_a_password_later);
  RUN_TEST(test_open_key_cannot_take_over_a_relay_with_password);
  return UNITY_END();
}
