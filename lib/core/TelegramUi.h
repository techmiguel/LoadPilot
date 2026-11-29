// Menús con botones del bot de Telegram (ADR 0021). C++ puro, probado en PC (test_telegram).
//
//   Inicio      estado del sistema + un botón por relé + [Actualizar]
//   Relé        qué hace, por qué, qué viene, enlace y versión + [Encender] [Apagar] [Automático] [Volver]
//   Duración    ¿cuánto tiempo? 30 min … 8 h, o "hasta que cambie la red" (máx. 24 h, ADR 0018)
//   Firmware    al enviar un .bin: para qué es y dónde instalarlo (maestro o relés)
// Siempre se edita el mismo mensaje: el chat no se llena. Cada chat autorizado tiene un rol:
//   ver      estado y avisos          control  + encender/apagar/automático          admin  + firmware
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "FwInfo.h"
#include "WebApi.h"

enum class TgRole : uint8_t { View = 0, Control = 1, Admin = 2 };
const char* toString(TgRole r);  // "ver", "control", "admin"

struct TgChat {
  long long id = 0;
  TgRole role = TgRole::Admin;
};
constexpr uint8_t TG_MAX_CHATS = 4;
// "123, -100456:ver, 789:control": ids separados por comas, cada uno con su rol opcional (sin rol = admin, como
// antes de los roles). Devuelve cuántos hay; con error (número mal escrito, rol desconocido, más de 4), *err dice
// por qué y devuelve 0.
uint8_t parseChats(const char* csv, TgChat* out, uint8_t max, const char** err = nullptr);

// Teclado en línea de Telegram: {"inline_keyboard":[[{"text":…,"callback_data":…},…],…]}
class TgKeyboard {
 public:
  TgKeyboard() { clear(); }
  void clear();
  void button(const char* text, const char* data);  // en la fila actual (texto en RAM)
  void buttonF(const char* textTxt, const char* data);  // texto fijo TXT("…") (Text.h)
  void row();                                       // empieza otra fila
  const char* json();                               // "" si no hay botones
  bool empty() const { return buttons_ == 0; }
  bool overflow() const { return overflow_; }

 private:
  void put(const char* s);
  char buf_[720];
  size_t n_ = 0;
  uint8_t buttons_ = 0, inRow_ = 0;
  bool overflow_ = false, closed_ = false;
};

enum class TgAct : uint8_t {
  None, Home, Relay, AskOn, AskOff, Force, Auto, FwMaster, FwRelay, FwAll, FwCancel
};
struct TgCallback {
  TgAct act = TgAct::None;
  int8_t relay = -1;
  bool on = false;
  uint16_t minutes = 0;
  bool fromHome = false;  // botón del Inicio: se vuelve a mostrar el Inicio (si no, el relé)
};
// Datos de un botón ("h", "r1", "n1", "f1", "F1,1,120", "a1", "um", "ur1", "ua", "ux"). act = None si no se entiende.
TgCallback parseCallback(const char* data, uint8_t nRelays);
bool tgAllowed(TgRole role, TgAct act);

constexpr uint16_t TG_UNTIL_GRID_MIN = 24 * 60;  // "hasta que cambie la red": el forzado caduca al cambiar la red

// role: con `ver` solo hay botones para mirar; con control/admin, Encender/Apagar de un toque por relé.
size_t tgHome(const StatusView& v, TgRole role, char* text, size_t size, TgKeyboard& kb);
size_t tgRelay(const StatusView& v, uint8_t i, TgRole role, char* text, size_t size, TgKeyboard& kb);
size_t tgAskDuration(const StatusView& v, uint8_t i, bool on, char* text, size_t size, TgKeyboard& kb);

// Firmware recibido: qué es y dónde se puede instalar.
struct TgRelayFw {
  const char* name = "";
  const char* fw = "";   // versión si habla ESP-NOW ("" = no: solo se actualiza por su web)
  bool espnow = false;
};
// myBoard/myVersion: los del maestro. Devuelve el texto; kb con [Instalar en LoadPilot] o un botón por relé.
// ok = hay algo que instalar.
size_t tgFwOffer(const FwInfo& info, uint32_t size, const char* myBoard, const char* myVersion, const TgRelayFw* relays,
                 uint8_t n, char* text, size_t textSize, TgKeyboard& kb, bool& ok);

// "1 h 20 min", "22 min", "40 s"
size_t tgDuration(uint32_t s, char* buf, size_t size);
