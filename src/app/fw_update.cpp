#include "fw_update.h"

#include <Arduino.h>
#include <Updater.h>
#include <string.h>

namespace fwtrace {
namespace {
constexpr uint32_t SLOT = 60, MAGIC = 0x4C504654;  // "LPFT"; held usa 44-56
struct Rec {
  uint32_t magic, stage, bytes, total, heap;
};
char report[160] = "";
}  // namespace

void mark(Stage s, uint32_t bytes, uint32_t total) {
  Rec r{s == None ? 0 : MAGIC, s, bytes, total, ESP.getFreeHeap()};
  ESP.rtcUserMemoryWrite(SLOT, reinterpret_cast<uint32_t*>(&r), sizeof r);
}

bool active() {
  Rec r{};
  ESP.rtcUserMemoryRead(SLOT, reinterpret_cast<uint32_t*>(&r), sizeof r);
  return r.magic == MAGIC;
}

const char* takeReport() {
  Rec r{};
  ESP.rtcUserMemoryRead(SLOT, reinterpret_cast<uint32_t*>(&r), sizeof r);
  if (r.magic != MAGIC) return report;
  mark(None, 0);
  static const char* const what[] = {"", "descargando de Telegram", "recibiendo por la web",
                                     "escribiendo la flash", "comprobando la imagen", "reiniciando para instalar"};
  const char* w = r.stage < sizeof what / sizeof *what ? what[r.stage] : "?";
  if (r.stage == Restart)  // llegó al reinicio: si sigue la versión de antes, el arranque no copió la imagen nueva
    snprintf(report, sizeof report, "Actualización: se instaló y se reinició para aplicarla (%u KB).", unsigned(r.bytes / 1024));
  else
    snprintf(report, sizeof report, "La actualización anterior se cortó %s: iba por %u KB%s%.0u%s (memoria %u B).", w,
             unsigned(r.bytes / 1024), r.total ? " de " : "", unsigned(r.total / 1024), r.total ? " KB" : "",
             unsigned(r.heap));
  return report;
}
}  // namespace fwtrace

bool FwWriter::findMarker(const uint8_t* d, size_t n) {
  static const char prefix[] = "LOADPILOT-FW:" LOADPILOT_BOARD ":";
  const size_t m = sizeof prefix - 1;
  char win[sizeof tail_ + 256];
  size_t t = strlen(tail_), take = n < 256 ? n : 256;
  // Se busca en (cola anterior + inicio de este trozo) y en el resto del trozo.
  memcpy(win, tail_, t);
  memcpy(win + t, d, take);
  for (size_t i = 0; i + m <= t + take; i++)
    if (!memcmp(win + i, prefix, m)) return true;
  for (size_t i = 0; i + m <= n; i++)
    if (!memcmp(d + i, prefix, m)) return true;
  size_t keep = n < m - 1 ? n : m - 1;  // cola para el siguiente trozo
  memcpy(tail_, d + n - keep, keep);
  tail_[keep] = 0;
  return false;
}

bool FwWriter::write(const uint8_t* d, size_t n) {
  if (error_) return false;
  if (!n) return true;
  if (!started_) {
    if (d[0] != 0xE9) return error_ = "no es un firmware de ESP8266", false;
    uint32_t room = (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000;
    if (size_ > room || !Update.begin(size_ ? size_ : room)) return error_ = "no cabe o no se pudo preparar la flash", false;
    started_ = true;
  }
  if (!marker_) marker_ = findMarker(d, n);
  if (Update.write(const_cast<uint8_t*>(d), n) != n) return error_ = "fallo al escribir la flash", false;
  written_ += n;
  yield();  // la web entrega la subida sin pausa: sin ceder, el watchdog corta la escritura
  return true;
}

bool FwWriter::finish(bool complete) {
  fwtrace::mark(fwtrace::Verify, written_, size_);
  bool ok = !error_ && started_ && marker_ && complete && (!size_ || written_ == size_);
  if (!ok) {
    if (!error_) error_ = !started_ ? "fichero vacío" : !marker_ ? "no es un firmware de LoadPilot para esta placa" : "subida incompleta";
    if (started_) {
      // El Updater no tiene "abortar": una suma de control imposible hace que end() rechace la imagen y la descarte.
      Update.setMD5("00000000000000000000000000000000");
      Update.end();
    }
    fwtrace::mark(fwtrace::None, 0);
    return false;
  }
  if (!Update.end(size_ == 0)) {  // sin tamaño: hasta donde llegó
    fwtrace::mark(fwtrace::None, 0);
    return error_ = "imagen rechazada al verificarla", false;
  }
  fwtrace::mark(fwtrace::Restart, written_, written_);
  return true;
}
