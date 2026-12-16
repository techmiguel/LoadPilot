// Lado maestro del protocolo ESP-NOW con los SmartRele (ADR 0019/0020). C++ puro: la app le da la radio (Radio) y
// aquí está la lógica, probada en PC contra RelayEndpoint con una radio simulada que pierde paquetes (test_espnow).
//
//   - Encuentra cada relé configurado por su Hello: mismo nombre de equipo ("smartrele-xxxxxx[.local]"), misma IP o
//     mismo nombre puesto por el usuario. Al arrancar pregunta "¿quién está?" (Discover) para no esperar.
//   - status()/apply() son síncronas, como en HTTP, pero cada intento espera como mucho REPLY_MS (no 4 s).
//   - Detecta el reinicio de un relé por su bootId (RelayStatus::rebooted).
//   - Envía un firmware a un relé por trozos, de uno en uno desde loop(), sin parar el control del resto.
#pragma once
#include "RelayLink.h"
#include "RelayProto.h"

class EspNowMaster : public RelayLink {
 public:
  struct Radio {
    virtual ~Radio() = default;
    virtual bool send(const uint8_t mac[6], const uint8_t* d, size_t n) = 0;  // mac FF:FF… = difusión
    virtual void addPeer(const uint8_t mac[6]) = 0;
    virtual uint32_t random32() = 0;
    virtual uint32_t nowMs() = 0;
    // Espera hasta `ms` entregando a receive() lo que llegue. Puede volver antes si ya llegó algo.
    virtual void pump(uint32_t ms) = 0;
    virtual uint8_t channel() = 0;
  };

  struct Peer {
    bool known = false;        // tiene dirección (oyó su Hello)
    uint8_t mac[6] = {};
    uint32_t chipId = 0, bootId = 0, uptimeS = 0, rnonce = 0, ip = 0, lastHeardMs = 0;
    bool rnonceValid = false, rebootPending = false, ota = false;
    char fw[12] = "";  // versión de SmartRele (nombre y host ya están en la configuración)
  };

  enum class Ota : uint8_t { Idle, Running, Rebooting, Done, Failed };
  // Por qué falló una OTA. Códigos y no textos: en el ESP8266 cada literal ocupa RAM (la app pone el texto).
  enum class OtaError : uint8_t { None, NoReturn, Silent, NotReady, ReadFailed, WrongBoard, Interrupted, Incoherent,
                                  Rejected, InstallFailed };
  // Lee `n` bytes de la imagen desde `offset` (p. ej. de LittleFS). false = error de lectura.
  using Reader = bool (*)(uint32_t offset, uint8_t* buf, size_t n, void* ctx);

  static constexpr uint32_t REPLY_MS = 60;          // respuesta a una consulta u orden (llega en ~5 ms)
  static constexpr uint32_t OTA_REPLY_MS = 300;     // un trozo: el relé puede estar borrando un sector de flash
  static constexpr uint8_t TRIES = 3;
  static constexpr uint32_t DISCOVER_MS = 60000;    // mientras falte algún relé
  static constexpr uint32_t STALE_MS = 10 * 60000;  // sin oírlo en 10 min: se da por perdido (respaldo HTTP)
  static constexpr uint32_t REBOOT_WAIT_MS = 120000;
  static constexpr uint32_t OTA_BUDGET_MS = 40;     // tiempo de OTA por vuelta de loop()
  // Lo más grande que recibe el maestro es un Hello (88 bytes): colas y búferes más pequeños (RAM del D1 Mini).
  static constexpr size_t MAX_RX = 128;

  // Relé que se oye cerca y no está en la configuración (para emparejarlo desde la web con un toque).
  enum class Lock : uint8_t { Shared, Open, Other };  // misma contraseña · sin contraseña (de fábrica) · otra
  struct Found {
    uint32_t chipId = 0, lastMs = 0;
    Lock lock = Lock::Shared;
    char host[24] = "", name[24] = "", fw[12] = "";
  };
  static constexpr uint8_t MAX_FOUND = 3;
  static constexpr uint32_t FOUND_MS = 3 * 60000;  // se deja de listar si no se le oye en 3 min

  explicit EspNowMaster(Radio& r) : r_(r) {}
  // hosts/names: los de la configuración de cada relé (índice = número de relé). Se guardan los punteros.
  // openMask: bit i = el relé i no tiene contraseña (de fábrica) y habla con la clave vacía.
  void begin(const char* pass, const char* const* hosts, const char* const* names, uint8_t n, uint8_t openMask = 0);
  void receive(const uint8_t mac[6], const uint8_t* d, size_t n);
  void loop();  // Discover periódico y un paso de la OTA en curso

  bool apply(uint8_t i, const Action& a) override;
  bool status(uint8_t i, RelayStatus& out) override;

  bool known(uint8_t i) const;  // tiene dirección y lo oyó hace menos de STALE_MS
  const Peer& peer(uint8_t i) const { return peers_[i < MAX_RELAYS ? i : 0]; }
  uint8_t size() const { return n_; }
  bool markedOpen(uint8_t i) const { return openMask_ >> i & 1; }  // false en cuanto el relé usa la contraseña
  uint32_t invalid() const { return invalid_; }  // paquetes nuestros con otra clave (contraseña distinta)
  uint32_t lastInvalidMs() const { return lastInvalidMs_; }
  // "¿Quién está?" ya, con las dos claves: los relés nuevos (sin contraseña) y los nuestros contestan en el acto.
  void scan();
  // Relés oídos en los últimos FOUND_MS que no son de la configuración. nullptr = no hay más.
  const Found* found(uint8_t k) const;

  // OTA de un relé (de uno en uno). sha: SHA-256 de toda la imagen. false si ya hay una o el relé no está.
  bool otaStart(uint8_t i, uint32_t size, const uint8_t sha[32], Reader rd, void* ctx);
  Ota otaState() const { return ota_.state; }
  uint8_t otaRelay() const { return ota_.relay; }
  uint32_t otaOffset() const { return ota_.offset; }
  uint32_t otaSize() const { return ota_.size; }
  OtaError otaError() const { return ota_.error; }
  const char* otaOldFw() const { return ota_.oldFw; }
  void otaClear();  // Done/Failed -> Idle, tras avisar

 private:
  template <typename M>
  bool exchange(uint8_t i, const M& m, rp::Type want, uint32_t token, uint32_t waitMs);
  bool refresh(uint8_t i);  // consulta para tener un rnonce fresco
  void onHello(const uint8_t mac[6], const rp::Hello& h, bool open);
  void remember(const rp::Hello& h, Lock lock);
  bool isOpen(uint8_t i) const { return (openMask_ >> i & 1) && !sameKeys_; }
  const rp::Key& keyFor(uint8_t i) const { return isOpen(i) ? open_ : key_; }
  void discover(const rp::Key& k);
  void onStatus(uint8_t i, const rp::Status& s);
  int8_t indexOf(const uint8_t mac[6]) const;
  void otaStep();
  void otaFail(OtaError why);

  Radio& r_;
  rp::Key key_, open_;  // la contraseña de los relés · la vacía (relés de fábrica)
  bool sameKeys_ = false;
  uint8_t openMask_ = 0;
  Found found_[MAX_FOUND];
  const char* const* hosts_ = nullptr;
  const char* const* names_ = nullptr;
  uint8_t n_ = 0;
  Peer peers_[MAX_RELAYS];
  uint32_t nextDiscoverMs_ = 0, invalid_ = 0, lastInvalidMs_ = 0;
  bool started_ = false;

  // Respuesta que espera exchange()
  bool waiting_ = false, got_ = false;
  rp::Type wantType_ = rp::Type::Status;
  uint32_t wantToken_ = 0;
  uint8_t wantMac_[6] = {};
  uint8_t reply_[MAX_RX];
  size_t replyLen_ = 0;

  struct OtaJob {
    Ota state = Ota::Idle;
    uint8_t relay = 0, phase = 0, fails = 0;
    uint32_t size = 0, offset = 0, session = 0, mnonce = 0, untilMs = 0, oldBoot = 0;
    uint8_t sha[32] = {};
    Reader read = nullptr;
    void* ctx = nullptr;
    OtaError error = OtaError::None;
    char oldFw[12] = "";
  } ota_;
};
