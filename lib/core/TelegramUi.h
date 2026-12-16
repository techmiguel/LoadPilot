// Panel y menús del bot de Telegram (ADR 0021). C++ puro, probado en PC (test_telegram).
//
// Panel fijo (donde va el teclado): [📊 Estado] y un botón con el nombre de cada relé.
//   Estado       red, batería, consumo y relés + [Últimas 24 h] (horas con y sin luz, consumo, relés) [Actualizar]
//   <Relé>       cómo está + [Estado] [Manual] [Automático] [Actualizar]
//     Estado       qué hace, por qué, qué viene, enlace y versión
//     Manual       [Encender] [Apagar] (si un tiempo mínimo lo retiene, dice cuánto falta)
//     Automático   activar / desactivar las reglas de racionamiento
//   Firmware     al enviar un .bin: para qué es y dónde instalarlo (maestro o relés)
// Los botones de un menú editan ese mismo mensaje. Cada chat autorizado tiene un rol:
//   ver      estado y avisos          control  + manual y automático          admin  + firmware y reiniciar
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
  None, Status, Summary, Csv, Relay, RelayInfo, Manual, AutoMenu, Force, Release, SetAuto,
  FwMaster, FwRelay, FwAll, FwCancel, RestartAsk, Restart
};
struct TgCallback {
  TgAct act = TgAct::None;
  int8_t relay = -1;
  bool on = false;        // Force: encender · SetAuto: activar
  uint16_t minutes = 0;
  uint8_t days = 0;       // Csv: 1 = muestras de 24 h, 7 = de 7 días, 0 = eventos
};
// Datos de un botón: "s" estado, "g" 24 h, "c1"/"c7"/"ce" CSV, "r1" relé, "i1" su estado, "m1" manual,
// "o1" automático, "F1,1,1440" forzar, "a1" volver a las reglas, "A1,0|1" automático, "um" "ur1" "ua" "ux"
// firmware, "x" ¿reiniciar? "xy" reiniciar. act = None si no se entiende (botón de una versión anterior).
TgCallback parseCallback(const char* data, uint8_t nRelays);
bool tgAllowed(TgRole role, TgAct act);

constexpr uint16_t TG_UNTIL_GRID_MIN = 24 * 60;  // "hasta que cambie la red": el forzado caduca al cambiar la red

// Panel fijo (teclado de respuesta persistente) y qué botón suyo es un texto recibido.
extern const char TG_STATUS_BUTTON[];  // "📊 Estado"
size_t tgPanel(const char* const* names, uint8_t n, char* buf, size_t size);
constexpr int8_t TG_PICK_NONE = -1, TG_PICK_STATUS = -2;
int8_t tgPanelPick(const char* text, const char* const* names, uint8_t n);  // índice del relé, o TG_PICK_*

// role admin: añade [Reiniciar LoadPilot], que pregunta antes (tgRestartAsk).
size_t tgStatus(const StatusView& v, char* text, size_t size, TgKeyboard& kb, TgRole role = TgRole::View);
size_t tgRestartAsk(char* text, size_t size, TgKeyboard& kb);
size_t tgRelayMenu(const StatusView& v, uint8_t i, TgRole role, char* text, size_t size, TgKeyboard& kb);
size_t tgRelayInfo(const StatusView& v, uint8_t i, char* text, size_t size, TgKeyboard& kb);
size_t tgManual(const StatusView& v, uint8_t i, char* text, size_t size, TgKeyboard& kb);
size_t tgAutoMenu(const StatusView& v, uint8_t i, char* text, size_t size, TgKeyboard& kb);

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
