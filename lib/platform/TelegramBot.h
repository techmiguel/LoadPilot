// Cliente mínimo de la API de bots de Telegram para el ESP8266 (ADR 0011, 0021).
//  - TLS validando el certificado con la raíz de TelegramCa.h (necesita la hora: se espera a NTP).
//  - Conexión persistente con reanudación de sesión; búfer de recepción de 2 KB (MFLN) para que quepa en el D1 Mini.
//  - Consulta cada 5 s durante 2 min tras la última interacción (los botones responden rápido) y cada 30 s el resto
//    del tiempo (pocos datos: internet es caro).
//  - Mensajes de texto, botones (callback_query) y ficheros adjuntos; editar un mensaje y responder a un botón.
//  - Solo atiende a los chats autorizados, cada uno con su rol (TelegramUi); los demás se registran y se ignoran.
//  - Avisos en cola (máx. 8) que se envían a todos los chats autorizados cuando hay conexión.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFiClientSecure.h>

#include "TelegramUi.h"

struct TgUpdate {
  long long chat = 0;
  TgRole role = TgRole::View;
  String text;            // mensaje de texto
  String cbId, cbData;    // botón pulsado: id para responderle y sus datos
  int32_t msgId = 0;      // mensaje que tenía el botón (para editarlo)
  int32_t userMsgId = 0;  // mensaje de texto del usuario (para borrarlo y dejar el chat limpio)
  String docId, docName;  // fichero adjunto
  uint32_t docSize = 0;
};

class TelegramBot {
 public:
  using Handler = void (*)(const TgUpdate& u);
  // Recibe los datos de una descarga por trozos; false = abortar.
  using Sink = bool (*)(const uint8_t* data, size_t n, void* ctx);
  // Escribe el contenido de un fichero en `out` (se llama dos veces: para medirlo y para enviarlo).
  using Producer = void (*)(Print& out, void* ctx);
  static constexpr uint8_t MAX_CHATS = TG_MAX_CHATS, QUEUE = 8;

  TelegramBot(const char* token, const char* allowedChatsCsv);  // token: se guarda el puntero, no una copia
  void setChats(const char* allowedChatsCsv);
  bool enabled() const { return token_[0] && nChats_; }
  void loop(Handler handler);  // llamar en cada vuelta de loop()
  // Descarga un fichero recibido por el bot (máx. 20 MB según Telegram) hacia `sink`. 200 = completo.
  int download(const String& fileId, Sink sink, void* ctx);
  // Mensaje a un chat, con teclado opcional (JSON de TgKeyboard). msgId: el id del mensaje enviado.
  bool sendTo(long long chat, const String& text, const char* keyboard = "", int32_t* msgId = nullptr, bool html = false);
  bool edit(long long chat, int32_t msgId, const String& text, const char* keyboard = "", bool html = false);
  bool deleteMessage(long long chat, int32_t msgId);
  // Fichero (CSV) generado al vuelo: nunca entero en memoria.
  bool sendDocument(long long chat, const char* fileName, const String& caption, Producer produce, void* ctx);
  void setPanel(const String& keyboardJson) { panel_ = keyboardJson; }  // teclado fijo (TelegramUi::tgPanel)
  const String& panel() const { return panel_; }
  bool answer(const String& callbackId, const String& toast = "");  // quita el "cargando" del botón
  bool send(const String& text, const char* keyboard = "");  // mensaje inmediato a todos los chats autorizados
  void notify(const String& text, bool withPanel = false);   // aviso a todos (en cola); con el panel fijo
  void active() { fastUntilMs_ = millis() + FAST_FOR_MS; }  // hay alguien usando el bot: consultar más a menudo
  const String& lastError() const { return lastError_; }
  uint32_t lowMemory() const { return lowMemory_; }  // veces que no se conectó por falta de memoria
  uint32_t connectLow() const { return connectLow_; }  // memoria libre mínima al abrir la última conexión TLS
  bool isOpen() const { return tls_ != nullptr; }  // conexión TLS reservada (diagnóstico de memoria)
  void disconnect() { release(); }
  // Confirma a Telegram lo ya atendido (si no, tras reiniciar volvería a entregarlo: p. ej. el botón Reiniciar).
  bool confirmUpdates();  // libera la memoria TLS ya; se reconecta sola en el siguiente loop()

 private:
  static constexpr uint32_t FAST_FOR_MS = 120000;
  static constexpr uint32_t DOCUMENT_MS = 90000;  // plazo máximo para subir un fichero (CSV)
  // Memoria libre necesaria para abrir la conexión TLS: el saludo gasta hasta ~21 KB, también al reconectar
  // (medido en placa, docs/field/casa/medidas.md), y se dejan ~3 KB de margen.
  static constexpr uint32_t CONNECT_HEAP = 24000, MIN_BLOCK = 6500;
  bool ensureConnected();
  struct Response {
    size_t length = 0;
    bool chunked = false, close = false;
  };
  int begin(const char* method, const String& fullPath, const String& body, Response& r);
  bool writeHead(const char* method, const String& fullPath, const char* type, size_t length);
  int readHead(Response& r);
  size_t readExact(uint8_t* buf, size_t n);
  bool readBody(const Response& r, Sink sink, void* ctx);
  int request(const char* method, const String& path, const String& body, String& resp);
  int requestJson(const String& path, JsonDocument& doc, JsonDocument& filter);
  bool poll(TgUpdate& up);  // true: hay algo que atender en up
  void release();  // destruye el cliente TLS y libera su memoria

  const char* token_;
  TgChat chats_[MAX_CHATS];
  uint8_t nChats_ = 0;
#if defined(ARDUINO_ARCH_ESP8266)
  BearSSL::WiFiClientSecure* tls_ = nullptr;
  BearSSL::X509List* ca_ = nullptr;
  BearSSL::Session session_;  // se conserva entre conexiones (reanudación TLS)
#else
  WiFiClientSecure* tls_ = nullptr;  // mbedTLS: con la RAM del ESP32 no hacen falta los ajustes del D1 Mini
#endif
  uint16_t rxBuffer_ = 2048;
  long long offset_ = 0;
  uint32_t nextPollMs_ = 0, nextConnectMs_ = 0, backoffS_ = 0, fastUntilMs_ = 0, lowMemory_ = 0, connectLow_ = 0;
  uint8_t badReads_ = 0;
  String queue_[QUEUE];
  bool qPanel_[QUEUE] = {};
  String panel_;
  uint8_t qHead_ = 0, qCount_ = 0;
  String lastError_;
};
