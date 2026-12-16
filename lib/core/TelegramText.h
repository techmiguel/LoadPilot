// Textos y órdenes del bot de Telegram (plan §6, ADR 0011). C++ puro para probarlo en PC; el cliente TLS está
// en lib/platform/TelegramBot.
//   /estado                         resumen del sistema
//   /forzar <relé> on|off [tiempo]  fuerza un relé (tiempo: 30m, 2h, 90 = minutos; por defecto 2 h; máx. 24 h)
//   /liberar <relé>                 devuelve el relé a sus reglas
//   /actualizar                     instala el firmware .bin enviado antes al bot (OTA, ADR 0016)
//   /ayuda                          lista de órdenes
// <relé> es su número (1, 2…) o el principio de su nombre, sin distinguir mayúsculas.
#pragma once
#include <stddef.h>

#include "History.h"
#include "WebApi.h"

enum class TgCmd : uint8_t { Help, Status, Force, Release, Update, Unknown };

struct TgRequest {
  TgCmd cmd = TgCmd::Unknown;
  int8_t relay = -1;
  Action action;
  uint32_t durationS = 0;
  const char* error = nullptr;  // mensaje para el usuario si la orden está mal escrita
};

constexpr uint32_t TG_DEFAULT_FORCE_S = 2 * 3600UL;
constexpr uint32_t TG_UNTIL_GRID_S = 24 * 3600UL;  // "hasta que cambie la red": el forzado caduca al cambiar (ADR 0018)

TgRequest parseTelegram(const char* text, const char* const* relayNames, uint8_t nRelays);

const char* telegramHelp();
size_t formatStatusText(const StatusView& v, char* buf, size_t size);

// Eventos que merecen aviso por Telegram, y su texto ("" si no se avisa).
bool isAlert(EventType t);
size_t formatEventText(const Event& e, const char* relayName, char* buf, size_t size);
