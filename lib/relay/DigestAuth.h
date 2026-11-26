// Autenticación HTTP Digest (RFC 2617, qop=auth) para el cliente del ESP8266, que no la trae (ADR 0007).
// Compatible con ESP8266WebServer::authenticate(), que usa SmartRele.
#pragma once
#include <Arduino.h>

class DigestAuth {
 public:
  // Lee la cabecera WWW-Authenticate de un 401. false si no es Digest.
  bool parse(const String& wwwAuthenticate);
  bool valid() const { return valid_; }
  // Cabecera Authorization para una petición. cnonce vacío = aleatorio.
  String header(const char* user, const char* pass, const char* method, const char* uri, String cnonce = "");
  // Comprueba el cálculo con el ejemplo del RFC 2617.
  static bool selfTest();

 private:
  String realm_, nonce_, opaque_;
  bool qop_ = false, valid_ = false;
  uint32_t nc_ = 0;
};
