// Cliente mínimo de la API de bots de Telegram para el ESP8266 (ADR 0011).
//  - TLS validando el certificado con la raíz de TelegramCa.h (necesita la hora: se espera a NTP).
//  - Conexión persistente con reanudación de sesión; búfer de recepción de 2 KB (MFLN) para que quepa en el D1 Mini.
//  - Consulta de mensajes cada 20 s (sin espera larga: el ESP8266 tiene un solo hilo).
//  - Solo atiende a los chats autorizados; los demás se registran (para poder autorizarlos) y se ignoran.
//  - Avisos en cola (máx. 8) que se envían a todos los chats autorizados cuando hay conexión.
#pragma once
#include <Arduino.h>
#include <WiFiClientSecure.h>

class TelegramBot {
 public:
  // Respuesta a un mensaje de un chat autorizado ("" = no responder).
  using Handler = String (*)(const String& text);
  // Mensaje con fichero adjunto (p. ej. un firmware .bin). Devuelve la respuesta ("" = no responder).
  using DocHandler = String (*)(const String& fileId, const String& fileName, uint32_t size);
  // Recibe los datos de una descarga por trozos; false = abortar.
  using Sink = bool (*)(const uint8_t* data, size_t n, void* ctx);
  static constexpr uint8_t MAX_CHATS = 4, QUEUE = 8;

  TelegramBot(const char* token, const char* allowedChatsCsv);  // token: se guarda el puntero, no una copia
  void setChats(const char* allowedChatsCsv);
  bool enabled() const { return token_[0] && nChats_; }
  void loop(Handler handler, DocHandler docHandler = nullptr);  // llamar en cada vuelta de loop()
  // Descarga un fichero recibido por el bot (máx. 20 MB según Telegram) hacia `sink`. 200 = completo.
  int download(const String& fileId, Sink sink, void* ctx);
  bool send(const String& text);        // mensaje inmediato a todos los chats autorizados
  void notify(const String& text);      // aviso a todos los chats autorizados
  const String& lastError() const { return lastError_; }
  bool isOpen() const { return tls_ != nullptr; }  // conexión TLS reservada (diagnóstico de memoria)
  void disconnect() { release(); }  // libera la memoria TLS ya; se reconecta sola en el siguiente loop()

 private:
  bool ensureConnected();
  struct Response {
    size_t length = 0;
    bool chunked = false, close = false;
  };
  int begin(const char* method, const String& fullPath, const String& body, Response& r);
  size_t readExact(uint8_t* buf, size_t n);
  bool readBody(const Response& r, Sink sink, void* ctx);
  int request(const char* method, const String& path, const String& body, String& resp);
  bool sendTo(long long chat, const String& text);
  void poll(Handler handler, DocHandler docHandler);
  void close();    // cierra la conexión si no hubo actividad reciente
  void release();  // destruye el cliente TLS y libera su memoria

  const char* token_;
  long long chats_[MAX_CHATS] = {};
  uint8_t nChats_ = 0;
  BearSSL::WiFiClientSecure* tls_ = nullptr;
  BearSSL::X509List* ca_ = nullptr;
  BearSSL::Session session_;  // se conserva entre conexiones (reanudación TLS)
  uint16_t rxBuffer_ = 2048;
  long long offset_ = 0;
  uint32_t nextPollMs_ = 0, nextConnectMs_ = 0, backoffS_ = 0, lastActivityMs_ = 0;
  String queue_[QUEUE];
  uint8_t qHead_ = 0, qCount_ = 0;
  String lastError_;
};
