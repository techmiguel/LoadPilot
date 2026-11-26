// Cliente mínimo de la API de bots de Telegram para el ESP8266 (ADR 0011).
//  - TLS validando el certificado con la raíz de TelegramCa.h (necesita la hora: se espera a NTP).
//  - Conexión persistente (keep-alive): el saludo TLS cuesta ~1,8 s y ~15 KB de RAM; no se repite en cada consulta.
//  - Consulta de mensajes cada 15 s (sin espera larga: el ESP8266 tiene un solo hilo).
//  - Solo atiende a los chats autorizados; los demás se registran (para poder autorizarlos) y se ignoran.
//  - Avisos en cola (máx. 8) que se envían a todos los chats autorizados cuando hay conexión.
#pragma once
#include <Arduino.h>
#include <WiFiClientSecure.h>

class TelegramBot {
 public:
  // Respuesta a un mensaje de un chat autorizado ("" = no responder).
  using Handler = String (*)(const String& text);
  static constexpr uint8_t MAX_CHATS = 4, QUEUE = 8;

  TelegramBot(const char* token, const char* allowedChatsCsv);
  bool enabled() const { return token_[0] && nChats_; }
  void loop(Handler handler);           // llamar en cada vuelta de loop()
  void notify(const String& text);      // aviso a todos los chats autorizados
  const String& lastError() const { return lastError_; }

 private:
  bool ensureConnected();
  int request(const char* method, const String& path, const String& body, String& resp);
  bool sendTo(long long chat, const String& text);
  void poll(Handler handler);

  const char* token_;
  long long chats_[MAX_CHATS] = {};
  uint8_t nChats_ = 0;
  BearSSL::WiFiClientSecure* tls_ = nullptr;
  BearSSL::X509List* ca_ = nullptr;
  long long offset_ = 0;
  uint32_t nextPollMs_ = 0, nextConnectMs_ = 0, backoffS_ = 0;
  String queue_[QUEUE];
  uint8_t qHead_ = 0, qCount_ = 0;
  String lastError_;
};
