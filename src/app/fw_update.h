// Escritura de un firmware nuevo en la flash, por trozos, común a la web (/update) y a Telegram.
// Solo se acepta una imagen de ESP8266 que lleve la marca "LOADPILOT-FW:<placa>:": un .bin de otro proyecto o de
// otra placa se descarta y sigue el firmware actual.
#pragma once
#include <stddef.h>
#include <stdint.h>

// Rastro de una actualización en curso, en la memoria RTC (sobrevive a un reinicio por fallo): si el maestro se
// reinicia a mitad, al arrancar se dice en qué fase y por qué byte iba. Para diagnosticar sin cable.
namespace fwtrace {
enum Stage : uint8_t { None, Download, WebUpload, FlashFromFile, Verify, Restart };
void mark(Stage s, uint32_t bytes, uint32_t total = 0);
bool active();
// Tras arrancar: "" o "La actualización anterior se cortó …". Borra el rastro.
const char* takeReport();
}  // namespace fwtrace

class FwWriter {
 public:
  explicit FwWriter(uint32_t size = 0) : size_(size) {}  // size 0 = desconocido (subida desde la web)
  bool write(const uint8_t* d, size_t n);  // false: error() dice por qué
  // complete = llegaron todos los bytes. Verifica la marca y la imagen; si algo falla, la descarta.
  bool finish(bool complete);
  const char* error() const { return error_; }  // en flash: leerlo con FPSTR()
  uint32_t written() const { return written_; }

 private:
  bool findMarker(const uint8_t* d, size_t n);
  uint32_t size_, written_ = 0;
  bool started_ = false, marker_ = false;
  char tail_[40] = "";  // final del trozo anterior, para encontrar la marca aunque quede partida
  const char* error_ = nullptr;
};
