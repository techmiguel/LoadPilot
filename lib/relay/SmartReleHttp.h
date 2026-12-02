// RelayLink sobre la API REST de SmartRele v1.3 (ADR 0007). El relé ejecuta la intención por sí mismo
// (ADR 0006):
//   Apagar / Encender      -> POST /api/relay {"action":"off|on"} (detiene la rutina) + DELETE /api/timer
//   Rutina on/off          -> POST /api/cycle {"on":s,"off":s} (cancela el temporizador)
//   Encender durante T     -> POST /api/relay on + POST /api/timer {"seconds":T,"action":"off"}
// Estado: GET /api/status -> rutina activa / temporizador de apagado / relé encendido o apagado, y su uptime
// (si baja, el relé se reinició: no es un cambio manual, ADR 0019).
#pragma once
#include <Arduino.h>
#include <IPAddress.h>

#include "DigestAuth.h"
#include "RelayLink.h"

class SmartReleHttp : public RelayLink {
 public:
  // hosts: IP o nombre de cada relé (índice = número de relé). pass vacío = relé sin contraseña.
  SmartReleHttp(const char* const* hosts, uint8_t n, const char* pass, const char* user = "admin")
      : hosts_(hosts), n_(n), user_(user), pass_(pass) {}

  bool apply(uint8_t relay, const Action& action) override;
  bool status(uint8_t relay, RelayStatus& out) override;
  int lastHttpCode() const { return lastCode_; }  // diagnóstico: 401 = contraseña, <0 = sin conexión

 private:
  int request(uint8_t relay, const char* method, const char* path, const String& body, String* resp = nullptr);
  String address(uint8_t relay);  // IP a usar; los nombres .local se resuelven por mDNS ("" = no encontrado)
  bool post(uint8_t relay, const char* path, const String& body) { return request(relay, "POST", path, body) == 200; }

  const char* const* hosts_;
  uint8_t n_;
  const char* user_;
  const char* pass_;
  DigestAuth auth_[MAX_RELAYS];
  IPAddress ip_[MAX_RELAYS];          // caché de nombres .local
  uint32_t resolvedMs_[MAX_RELAYS] = {};
  uint32_t uptime_[MAX_RELAYS] = {};  // último uptime del relé: si baja, se reinició (RelayStatus::rebooted)
  int lastCode_ = 0;
};
